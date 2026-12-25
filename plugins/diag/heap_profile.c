// Live-allocation attribution profiler (reported by nx_stats.c on the configured
// `[diag] heap_interval` / `interval` timer and once on shutdown).
//
// libnx/libounce's mimalloc wrapper defines both public malloc/calloc/realloc/
// memalign/aligned_alloc/posix_memalign/free and reentrant _*_r entry points
// calling mi_* directly, so both families are wrapped and guarded by a
// per-thread depth counter (t_depth). Blocks of at least NX_HEAP_BIG bytes are
// kept in a fixed table with their caller and the caller's caller.
#include "diag_internal.h"

#include <malloc.h>
#include <reent.h>
#include <stdatomic.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <switch.h>

extern void __real_free(void* p);
extern void* __real_malloc(size_t n);
extern void* __real_realloc(void* p, size_t n);
extern void* __real_calloc(size_t n, size_t sz);
extern void* __real_memalign(size_t align, size_t n);
extern void* __real_aligned_alloc(size_t align, size_t n);
extern int __real_posix_memalign(void** out, size_t align, size_t n);

#define NX_HEAP_BIG     (16u * 1024u)
#define NX_HEAP_SLOTS   32768u // power of two; 1 MiB of BSS
#define NX_HEAP_CALLERS 1024u  // aggregation map, report time only

extern void* __real__malloc_r(struct _reent* r, size_t n);
extern void* __real__calloc_r(struct _reent* r, size_t n, size_t sz);
extern void* __real__realloc_r(struct _reent* r, void* p, size_t n);
extern void* __real__memalign_r(struct _reent* r, size_t align, size_t n);
extern void __real__free_r(struct _reent* r, void* p);
extern void _start(void);

typedef struct {
    uintptr_t ptr; // 0 = empty
    size_t size;   // usable size
    uintptr_t ra0, ra1;
} nx_heap_slot_t;

static nx_heap_slot_t g_slots[NX_HEAP_SLOTS];
static Mutex g_slots_lock; // libnx Mutex: kernel arbitration, no spinning
static size_t g_big_live, g_big_count, g_untracked_bytes;
static _Atomic int64_t g_small_live;
static atomic_int g_enabled;
static __thread int t_depth;

static inline uint32_t nx_heap_hash(uintptr_t p)
{
    return (uint32_t)(((p >> 4) * 0x9E3779B97F4A7C15ull) >> 49) & (NX_HEAP_SLOTS - 1);
}

// Walk up to 3 frame records within the current libnx Thread stack bounds and
// return the first return address above `ra0`.
static inline __attribute__((always_inline)) uintptr_t
nx_heap_caller_caller(uintptr_t ra0)
{
    uintptr_t fp = (uintptr_t)__builtin_frame_address(0);
    Thread* self = threadGetSelf();
    if (!self || !self->stack_sz) return 0;
    uintptr_t low =
        (uintptr_t)(self->stack_mirror ? self->stack_mirror : self->stack_mem);
    uintptr_t high = low + self->stack_sz;
    for (int hop = 0; hop < 3; ++hop) {
        if (fp < low || (fp & 7) || fp + 16 > high) return 0;
        uintptr_t ra = *(uintptr_t*)(fp + 8);
        if (ra && ra != ra0) return ra;
        uintptr_t next = *(uintptr_t*)fp;
        if (next <= fp) return 0;
        fp = next;
    }
    return 0;
}

static void nx_heap_note_alloc(void* p, uintptr_t ra0, uintptr_t ra1)
{
    if (!p) return;
    size_t size = malloc_usable_size(p);
    if (size < NX_HEAP_BIG) {
        atomic_fetch_add_explicit(&g_small_live, (int64_t)size, memory_order_relaxed);
        return;
    }
    mutexLock(&g_slots_lock);
    if (g_big_count >= NX_HEAP_SLOTS * 3 / 4) {
        g_untracked_bytes += size; // table full: counted, not attributed
        mutexUnlock(&g_slots_lock);
        return;
    }
    uint32_t i = nx_heap_hash((uintptr_t)p);
    while (g_slots[i].ptr) i = (i + 1) & (NX_HEAP_SLOTS - 1);
    g_slots[i]  = (nx_heap_slot_t) { (uintptr_t)p, size, ra0, ra1 };
    g_big_live += size;
    g_big_count++;
    mutexUnlock(&g_slots_lock);
}

// Before the block is released (its header is still valid).
static void nx_heap_note_free(void* p)
{
    if (!p) return;
    size_t size = malloc_usable_size(p);
    if (size < NX_HEAP_BIG) {
        atomic_fetch_sub_explicit(&g_small_live, (int64_t)size, memory_order_relaxed);
        return;
    }
    mutexLock(&g_slots_lock);
    uint32_t i = nx_heap_hash((uintptr_t)p);
    while (g_slots[i].ptr && g_slots[i].ptr != (uintptr_t)p)
        i = (i + 1) & (NX_HEAP_SLOTS - 1);
    if (!g_slots[i].ptr) {
        // Allocated while the table was full, or before tracking started
        // (then it is part of the small baseline taken at enable time).
        if (g_untracked_bytes >= size) g_untracked_bytes -= size;
        else
            atomic_fetch_sub_explicit(&g_small_live, (int64_t)size, memory_order_relaxed);
        mutexUnlock(&g_slots_lock);
        return;
    }
    g_big_live -= g_slots[i].size;
    g_big_count--;
    g_slots[i].ptr = 0;
    // Backward-shift deletion keeps linear probing tombstone-free.
    uint32_t hole = i;
    for (uint32_t j = (i + 1) & (NX_HEAP_SLOTS - 1); g_slots[j].ptr;
         j          = (j + 1) & (NX_HEAP_SLOTS - 1)) {
        uint32_t home = nx_heap_hash(g_slots[j].ptr);
        if (((j - home) & (NX_HEAP_SLOTS - 1)) >= ((j - hole) & (NX_HEAP_SLOTS - 1))) {
            g_slots[hole]  = g_slots[j];
            g_slots[j].ptr = 0;
            hole           = j;
        }
    }
    mutexUnlock(&g_slots_lock);
}

#define NX_HEAP_HOOK_ENABLED() \
    __builtin_expect(atomic_load_explicit(&g_enabled, memory_order_relaxed) != 0, 0)

#define DEFINE_ALLOC_WRAP(fn, params, args)                                           \
    static __attribute__((noinline)) void* nx_wrap_##fn##_slow(params, uintptr_t ra0) \
    {                                                                                 \
        if (t_depth != 0) return __real_##fn(args);                                   \
        t_depth++;                                                                    \
        void* p = __real_##fn(args);                                                  \
        t_depth--;                                                                    \
        nx_heap_note_alloc(p, ra0, nx_heap_caller_caller(ra0));                       \
        return p;                                                                     \
    }                                                                                 \
    void* __wrap_##fn(params)                                                         \
    {                                                                                 \
        if (!NX_HEAP_HOOK_ENABLED()) return __real_##fn(args);                        \
        return nx_wrap_##fn##_slow(args, (uintptr_t)__builtin_return_address(0));     \
    }

#define DEFINE_REALLOC_WRAP(fn, params, args)                                         \
    static __attribute__((noinline)) void* nx_wrap_##fn##_slow(params, uintptr_t ra0) \
    {                                                                                 \
        if (t_depth != 0) return __real_##fn(args);                                   \
        uintptr_t ra1 = nx_heap_caller_caller(ra0);                                   \
        if (old) nx_heap_note_free(old);                                              \
        t_depth++;                                                                    \
        void* p = __real_##fn(args);                                                  \
        t_depth--;                                                                    \
        if (p) nx_heap_note_alloc(p, ra0, ra1);                                       \
        else if (old && n) nx_heap_note_alloc(old, ra0, ra1);                         \
        return p;                                                                     \
    }                                                                                 \
    void* __wrap_##fn(params)                                                         \
    {                                                                                 \
        if (!NX_HEAP_HOOK_ENABLED()) return __real_##fn(args);                        \
        return nx_wrap_##fn##_slow(args, (uintptr_t)__builtin_return_address(0));     \
    }

#define DEFINE_FREE_WRAP(fn, params, args)                            \
    static __attribute__((noinline)) void nx_wrap_##fn##_slow(params) \
    {                                                                 \
        if (t_depth == 0) nx_heap_note_free(p);                       \
        t_depth++;                                                    \
        __real_##fn(args);                                            \
        t_depth--;                                                    \
    }                                                                 \
    void __wrap_##fn(params)                                          \
    {                                                                 \
        if (!p) return;                                               \
        if (!NX_HEAP_HOOK_ENABLED()) {                                \
            __real_##fn(args);                                        \
            return;                                                   \
        }                                                             \
        nx_wrap_##fn##_slow(args);                                    \
    }

#define COMMA ,

DEFINE_ALLOC_WRAP(malloc, size_t n, n)
DEFINE_ALLOC_WRAP(calloc, size_t n COMMA size_t sz, n COMMA sz)
DEFINE_ALLOC_WRAP(memalign, size_t align COMMA size_t n, align COMMA n)
DEFINE_ALLOC_WRAP(aligned_alloc, size_t align COMMA size_t n, align COMMA n)
DEFINE_REALLOC_WRAP(realloc, void* old COMMA size_t n, old COMMA n)
DEFINE_FREE_WRAP(free, void* p, p)

DEFINE_ALLOC_WRAP(_malloc_r, struct _reent* r COMMA size_t n, r COMMA n)
DEFINE_ALLOC_WRAP(
    _calloc_r, struct _reent* r COMMA size_t n COMMA size_t sz, r COMMA n COMMA sz
)
DEFINE_ALLOC_WRAP(
    _memalign_r, struct _reent* r COMMA size_t align COMMA size_t n, r COMMA align COMMA n
)
DEFINE_REALLOC_WRAP(
    _realloc_r, struct _reent* r COMMA void* old COMMA size_t n, r COMMA old COMMA n
)
DEFINE_FREE_WRAP(_free_r, struct _reent* r COMMA void* p, r COMMA p)

#undef COMMA
#undef DEFINE_ALLOC_WRAP
#undef DEFINE_REALLOC_WRAP
#undef DEFINE_FREE_WRAP

static __attribute__((noinline)) int
nx_wrap_posix_memalign_slow(void** out, size_t align, size_t n, uintptr_t ra0)
{
    if (t_depth != 0) return __real_posix_memalign(out, align, n);
    t_depth++;
    int rc = __real_posix_memalign(out, align, n);
    t_depth--;
    if (rc == 0 && out && *out) nx_heap_note_alloc(*out, ra0, nx_heap_caller_caller(ra0));
    return rc;
}

int __wrap_posix_memalign(void** out, size_t align, size_t n)
{
    if (!NX_HEAP_HOOK_ENABLED()) return __real_posix_memalign(out, align, n);
    return nx_wrap_posix_memalign_slow(
        out, align, n, (uintptr_t)__builtin_return_address(0)
    );
}

// Called from diag_on_init(): existing live allocations form the small baseline.
void nx_heap_profile_enable(void)
{
    size_t total   = heapGetTotalSize();
    size_t free_sz = heapGetFreeSize();
    size_t live    = total > free_sz ? total - free_sz : 0;
    atomic_store(&g_small_live, (int64_t)live);
    atomic_store(&g_enabled, 1);
}

typedef struct {
    uintptr_t ra0, ra1;
    size_t live;
    uint32_t count;
} nx_heap_caller_t;

static nx_heap_caller_t g_callers[NX_HEAP_CALLERS];

static void nx_heap_format_ra(char* out, size_t len, uintptr_t ra)
{
    uintptr_t base = (uintptr_t)&_start;
    if (ra >= base && ra - base < 0x4000000) // inside the NRO image
        snprintf(out, len, "0x%lx", (unsigned long)(ra - base));
    else snprintf(out, len, "abs:0x%lx", (unsigned long)ra);
}

// Caller holds diag_lock().
void nx_heap_profile_report(double wall)
{
    if (!atomic_load(&g_enabled)) return;
    size_t callers = 0, overflow = 0, big_live, big_count, untracked;
    mutexLock(&g_slots_lock);
    for (uint32_t c = 0; c < NX_HEAP_CALLERS; ++c) g_callers[c].count = 0;
    for (uint32_t i = 0; i < NX_HEAP_SLOTS; ++i) {
        nx_heap_slot_t* s = &g_slots[i];
        if (!s->ptr) continue;
        uint32_t c =
            (uint32_t)(((s->ra0 ^ (s->ra1 * 31)) * 0x9E3779B97F4A7C15ull) >> 54) &
            (NX_HEAP_CALLERS - 1);
        uint32_t probes = 0;
        while (g_callers[c].count &&
               (g_callers[c].ra0 != s->ra0 || g_callers[c].ra1 != s->ra1) &&
               probes < NX_HEAP_CALLERS) {
            c = (c + 1) & (NX_HEAP_CALLERS - 1);
            probes++;
        }
        if (probes == NX_HEAP_CALLERS) {
            overflow += s->size;
            continue;
        }
        if (!g_callers[c].count) {
            g_callers[c] = (nx_heap_caller_t) { s->ra0, s->ra1, 0, 0 };
            callers++;
        }
        g_callers[c].live += s->size;
        g_callers[c].count++;
    }
    big_live  = g_big_live;
    big_count = g_big_count;
    untracked = g_untracked_bytes;
    mutexUnlock(&g_slots_lock);

    // Top 16 by live bytes (selection; the map is small).
    diag_printf_locked(
        false,
        "nxheap t=%.0fs: big_live=%.1fMB big_count=%zu "
        "small_live=%.1fMB untracked=%.1fMB callers=%zu"
        " unattributed=%.1fMB threshold=%uKB\n",
        wall, big_live / 1048576.0, big_count,
        (double)atomic_load(&g_small_live) / 1048576.0, untracked / 1048576.0, callers,
        overflow / 1048576.0, NX_HEAP_BIG / 1024u
    );
    for (int rank = 0; rank < 16; ++rank) {
        int best = -1;
        for (uint32_t c = 0; c < NX_HEAP_CALLERS; ++c)
            if (g_callers[c].count &&
                (best < 0 || g_callers[c].live > g_callers[best].live))
                best = (int)c;
        if (best < 0) break;
        char ra0[32], ra1[32];
        nx_heap_format_ra(ra0, sizeof(ra0), g_callers[best].ra0);
        nx_heap_format_ra(ra1, sizeof(ra1), g_callers[best].ra1);
        diag_printf_locked(
            false, "nxheap ra=%s ra1=%s live=%.1fMB count=%u\n", ra0, ra1,
            g_callers[best].live / 1048576.0, g_callers[best].count
        );
        g_callers[best].count = 0; // consumed
    }
}
