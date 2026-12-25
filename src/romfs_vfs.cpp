// Virtual POSIX mount adapter for Horizon RomFS devices.
// Exposes NRO-embedded RomFS at /romfs so CoreCLR PAL (which requires leading
// '/' rooted paths) and standard POSIX open/stat/lstat/access/opendir/realpath
// operate directly on the embedded RomFS image.
#include "host_internal.hpp"

#include <atomic>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstring>
#include <reent.h>
#include <string_view>
#include <switch.h>
#include <sys/iosupport.h>
#include <sys/stat.h>

extern "C" {
int __real_FindDevice(const char* name);
int __real_chdir(const char* path);
char* __real_realpath(const char* path, char* resolved);
}

namespace {

constexpr char kPrefix[]  = "/romfs";
constexpr size_t kPrefLen = sizeof(kPrefix) - 1;

int g_romfs_dev_id          = -1;
const devoptab_t* g_orig    = nullptr;
devoptab_t g_wrapped {};
std::atomic<bool> g_shutdown_done { false };
int g_root_dev_id = -1;

const char* normalize_device_prefix(const char* path, char* buf, size_t buf_size) noexcept
{
    if (!path) return nullptr;
    const size_t len = std::strlen(path);
    if (len >= 5 && yatsu::iequals(std::string_view(path, 5), "sdmc:")) {
        const char* rest = path + 5;
        if (*rest == '\0') return "/";
        if (*rest == '/') return rest;
    }
    if (len >= 6 && yatsu::iequals(std::string_view(path, 6), "romfs:")) {
        const char* rest = path + 6;
        if (*rest == '\0' || (rest[0] == '/' && rest[1] == '\0')) return kPrefix;
        if (*rest == '/') {
            const size_t rest_len = len - 6;
            if (kPrefLen + rest_len >= buf_size) {
                errno = ENAMETOOLONG;
                return nullptr;
            }
            std::memcpy(buf, kPrefix, kPrefLen);
            std::memcpy(buf + kPrefLen, rest, rest_len + 1);
            return buf;
        }
    }
    return path;
}

bool matches_prefix(const char* path) noexcept
{
    return path && std::strncmp(path, kPrefix, kPrefLen) == 0 &&
           (path[kPrefLen] == '/' || path[kPrefLen] == '\0');
}

const char* strip_mount_prefix(const char* path) noexcept
{
    if (!matches_prefix(path)) return path;
    const char* rest = path + kPrefLen;
    if (*rest == '\0') return "/";
    while (rest[0] == '/' && rest[1] == '/') ++rest;
    return rest;
}

int open_thunk(struct _reent* r, void* fileStruct, const char* path, int flags, int mode)
{
    return g_orig->open_r(r, fileStruct, strip_mount_prefix(path), flags, mode);
}

int stat_thunk(struct _reent* r, const char* file, struct stat* st)
{
    return g_orig->stat_r(r, strip_mount_prefix(file), st);
}

int lstat_thunk(struct _reent* r, const char* file, struct stat* st)
{
    return g_orig->lstat_r(r, strip_mount_prefix(file), st);
}

int chdir_thunk(struct _reent* r, const char* name)
{
    return g_orig->chdir_r(r, strip_mount_prefix(name));
}

DIR_ITER* diropen_thunk(struct _reent* r, DIR_ITER* dirState, const char* path)
{
    return g_orig->diropen_r(r, dirState, strip_mount_prefix(path));
}

bool install_wrapper() noexcept
{
    const int dev = __real_FindDevice("romfs:");
    if (dev < 3 || dev >= STD_MAX || !devoptab_list[dev]) return false;

    g_orig    = devoptab_list[dev];
    g_wrapped = *g_orig;
    if (g_orig->open_r) g_wrapped.open_r = &open_thunk;
    if (g_orig->stat_r) g_wrapped.stat_r = &stat_thunk;
    if (g_orig->lstat_r) g_wrapped.lstat_r = &lstat_thunk;
    if (g_orig->chdir_r) g_wrapped.chdir_r = &chdir_thunk;
    if (g_orig->diropen_r) g_wrapped.diropen_r = &diropen_thunk;

    devoptab_list[dev] = &g_wrapped;
    g_romfs_dev_id     = dev;
    return true;
}

bool normalize_virtual_path(const char* path, char* out, size_t out_size) noexcept
{
    if (kPrefLen + 1 >= out_size) {
        errno = ENAMETOOLONG;
        return false;
    }
    std::memcpy(out, kPrefix, kPrefLen);
    size_t len = kPrefLen;
    out[len]   = '\0';

    const char* p = path + kPrefLen;
    while (*p) {
        while (*p == '/') ++p;
        if (!*p) break;
        const char* seg = p;
        while (*p && *p != '/') ++p;
        const size_t seg_len = static_cast<size_t>(p - seg);
        if (seg_len == 1 && seg[0] == '.') continue;
        if (seg_len == 2 && seg[0] == '.' && seg[1] == '.') {
            if (len <= kPrefLen) {
                errno = ENOENT;
                return false;
            }
            while (len > kPrefLen && out[len - 1] != '/') --len;
            if (len > kPrefLen && out[len - 1] == '/') --len;
            out[len] = '\0';
            continue;
        }
        if (len + 1 + seg_len >= out_size) {
            errno = ENAMETOOLONG;
            return false;
        }
        out[len++] = '/';
        std::memcpy(out + len, seg, seg_len);
        len     += seg_len;
        out[len] = '\0';
    }
    return true;
}

} // namespace

namespace yatsu::romfs {

bool mount_nro() noexcept
{
    if (g_root_dev_id < 0) g_root_dev_id = __real_FindDevice("sdmc:");
    if (g_romfs_dev_id >= 0) return true;

    Result rc = romfsMountSelf("romfs");
    if (R_FAILED(rc) && !envIsNso()) rc = romfsMountFromCurrentProcess("romfs");
    if (R_FAILED(rc)) return false;

    if (!install_wrapper()) {
        romfsExit();
        return false;
    }
    return true;
}

bool has_nro() noexcept { return g_romfs_dev_id >= 0; }

void shutdown() noexcept
{
    bool expected = false;
    if (!g_shutdown_done.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel
        ))
        return;

    if (g_romfs_dev_id >= 0) {
        g_romfs_dev_id = -1;
        romfsExit();
    }
}

} // namespace yatsu::romfs

extern "C" {

__attribute__((used)) int __wrap_FindDevice(const char* name)
{
    if (name) {
        if (g_romfs_dev_id >= 0 && matches_prefix(name)) return g_romfs_dev_id;
        // Rooted paths outside /romfs stay on sdmc: even when chdir() into
        // /romfs changed libsysbase's default device.
        if (name[0] == '/' && g_root_dev_id >= 0) return g_root_dev_id;
    }
    return __real_FindDevice(name);
}

__attribute__((used)) int __wrap_chdir(const char* path)
{
    if (!path) {
        errno = EFAULT;
        return -1;
    }
    // Keep libsysbase's _current_working_directory '/'-rooted without a "sdmc:"
    // prefix (e.g. from __libnx_init_cwd), so chdir("/romfs/...") routes to
    // /romfs and getcwd()/realpath() always return POSIX paths.
    char dev_buf[PATH_MAX];
    const char* norm = normalize_device_prefix(path, dev_buf, sizeof(dev_buf));
    if (!norm) return -1;
    return __real_chdir(norm);
}

__attribute__((used)) char* __wrap_realpath(const char* path, char* resolved)
{
    char dev_buf[PATH_MAX];
    const char* norm_in = normalize_device_prefix(path, dev_buf, sizeof(dev_buf));
    if (path && !norm_in) return nullptr;
    if (norm_in && g_romfs_dev_id >= 0 && matches_prefix(norm_in)) {
        char norm[PATH_MAX];
        if (!normalize_virtual_path(norm_in, norm, sizeof(norm))) return nullptr;
        struct stat st {};
        if (_stat_r(_REENT, norm, &st) != 0) return nullptr;
        if (resolved) {
            std::strncpy(resolved, norm, PATH_MAX);
            resolved[PATH_MAX - 1] = '\0';
            return resolved;
        }
        return strdup(norm);
    }
    return __real_realpath(norm_in, resolved);
}

} // extern "C"
