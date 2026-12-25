// File-descriptor and rate-limited open/pread probes.
//
// Open failures are rate-limited per path shape (directory + extension) so a
// single noisy path cannot exhaust the log budget. Each shape logs its first
// OPEN_FAIL_PER_SHAPE failures with errno, flags, live/peak FD counts, and
// caller address (subtract the wrapper base from `probe:` for addr2line).
#include <errno.h>
#include <pthread.h>
#include <reent.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/types.h>

#include "diag_internal.h"

int __real__open_r(struct _reent* ptr, const char* file, int flags, int mode);
int __real__close_r(struct _reent* ptr, int fd);
ssize_t __real__pread_r(struct _reent* ptr, int fd, void* buf, size_t n, off_t off);

extern volatile uint64_t nxstat_pread_count;
extern volatile uint64_t nxstat_pread_ticks;
extern volatile uint64_t nxstat_pread_bytes;
extern uint64_t nxstat_ticks(void);

#define OPEN_FAIL_PER_SHAPE 4
#define OPEN_FAIL_SHAPES    64
#define OPEN_FAIL_KEY       96

static uint64_t g_open_calls;
static uint64_t g_open_fails;
static uint64_t g_fd_live;
static uint64_t g_fd_peak;

struct fail_shape {
    char key[OPEN_FAIL_KEY];
    uint64_t count;
};
static pthread_mutex_t g_shapes_lock = PTHREAD_MUTEX_INITIALIZER;
static struct fail_shape g_shapes[OPEN_FAIL_SHAPES];
static unsigned g_shape_count;

static void update_peak_u64(uint64_t* peak, uint64_t val)
{
    uint64_t cur = __atomic_load_n(peak, __ATOMIC_RELAXED);
    while (val > cur && !__atomic_compare_exchange_n(
                            peak, &cur, val, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED
                        )) {}
}

// Group paths by directory and extension without retaining caller buffers.
static void shape_key(const char* path, char* out, size_t out_size)
{
    const char* slash = strrchr(path, '/');
    const char* ext   = strrchr(path, '.');
    if (slash == NULL) slash = path;
    if (ext == NULL || ext < slash) ext = path + strlen(path);
    size_t dir_len = (size_t)(slash - path);
    if (dir_len > out_size - 16) dir_len = out_size - 16;
    int n = snprintf(out, out_size, "%.*s/*%.32s", (int)dir_len, path, ext);
    if (n < 0 || (size_t)n >= out_size) out[out_size - 1] = '\0';
}

static struct fail_shape* shape_for_locked(const char* path)
{
    char key[OPEN_FAIL_KEY];
    shape_key(path, key, sizeof(key));
    for (unsigned i = 0; i < g_shape_count; i++)
        if (strcmp(g_shapes[i].key, key) == 0) return &g_shapes[i];
    if (g_shape_count >= OPEN_FAIL_SHAPES) return NULL;
    struct fail_shape* s = &g_shapes[g_shape_count++];
    snprintf(s->key, sizeof(s->key), "%s", key);
    return s;
}

int __wrap__open_r(struct _reent* ptr, const char* file, int flags, int mode)
{
    int fd          = __real__open_r(ptr, file, flags, mode);
    int saved_errno = errno;

    if (fd >= 0) {
        uint64_t live = __atomic_add_fetch(&g_fd_live, 1, __ATOMIC_RELAXED);
        update_peak_u64(&g_fd_peak, live);
    }

    __atomic_fetch_add(&g_open_calls, 1, __ATOMIC_RELAXED);
    if (fd < 0 && file != NULL) {
        uint64_t fail = __atomic_add_fetch(&g_open_fails, 1, __ATOMIC_RELAXED);
        char key_copy[OPEN_FAIL_KEY];
        uint64_t shape_count = 0;
        int should_log       = 0;

        pthread_mutex_lock(&g_shapes_lock);
        struct fail_shape* shape = shape_for_locked(file);
        if (shape != NULL) {
            shape_count = ++shape->count;
            if (shape_count <= OPEN_FAIL_PER_SHAPE) {
                snprintf(key_copy, sizeof(key_copy), "%s", shape->key);
                should_log = 1;
            }
        }
        pthread_mutex_unlock(&g_shapes_lock);

        if (should_log) {
            uintptr_t ra0 = (uintptr_t)__builtin_return_address(0);
            errno         = saved_errno;
            diag_logf(
                true,
                "openfail #%llu [%s x%llu] errno=%d flags=0x%x fds=%llu/%llu ra=%p "
                "path=%s",
                (unsigned long long)fail, key_copy, (unsigned long long)shape_count,
                saved_errno, (unsigned)flags,
                (unsigned long long)__atomic_load_n(&g_fd_live, __ATOMIC_RELAXED),
                (unsigned long long)__atomic_load_n(&g_fd_peak, __ATOMIC_RELAXED),
                (void*)ra0, file
            );
        }
    }

    errno = saved_errno;
    return fd;
}

int __wrap__close_r(struct _reent* ptr, int fd)
{
    int rc          = __real__close_r(ptr, fd);
    int saved_errno = errno;

    if (rc == 0) {
        uint64_t cur = __atomic_load_n(&g_fd_live, __ATOMIC_RELAXED);
        while (cur > 0 &&
               !__atomic_compare_exchange_n(
                   &g_fd_live, &cur, cur - 1, 1, __ATOMIC_RELAXED, __ATOMIC_RELAXED
               )) {}
    }

    errno = saved_errno;
    return rc;
}

ssize_t __wrap__pread_r(struct _reent* ptr, int fd, void* buf, size_t n, off_t off)
{
    uint64_t t0 = nxstat_ticks();
    ssize_t rd  = __real__pread_r(ptr, fd, buf, n, off);
    uint64_t dt = nxstat_ticks() - t0;
    __atomic_fetch_add(&nxstat_pread_count, 1, __ATOMIC_RELAXED);
    __atomic_fetch_add(&nxstat_pread_ticks, dt, __ATOMIC_RELAXED);
    if (rd > 0) __atomic_fetch_add(&nxstat_pread_bytes, (uint64_t)rd, __ATOMIC_RELAXED);
    return rd;
}

void nx_probe_report_base(void)
{
    diag_logf(
        false, "probe: open_r=%p pread_r=%p\n", (void*)&__wrap__open_r,
        (void*)&__wrap__pread_r
    );
}

uint64_t nx_open_call_count(void)
{
    return __atomic_load_n(&g_open_calls, __ATOMIC_RELAXED);
}

uint64_t nx_open_fail_count(void)
{
    return __atomic_load_n(&g_open_fails, __ATOMIC_RELAXED);
}

uint64_t nx_fd_live(void) { return __atomic_load_n(&g_fd_live, __ATOMIC_RELAXED); }

uint64_t nx_fd_peak(void) { return __atomic_load_n(&g_fd_peak, __ATOMIC_RELAXED); }
