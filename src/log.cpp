// Host stdio redirection via devoptab, stdout/stderr log files, and startup log rotation.
#include "host_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <pthread.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vector>
#if !defined(YATSU_HORIZ_MIRROR)
#include <reent.h>
#include <switch.h>
#include <sys/iosupport.h>
#endif

namespace {

FILE* g_stdout_file = nullptr;
FILE* g_stderr_file = nullptr;
int g_log_keep      = 3;
std::atomic<bool> g_stdio_ready { false };
pthread_mutex_t g_log_mutex     = PTHREAD_MUTEX_INITIALIZER;
thread_local bool t_in_log_hook = false;

bool is_ascii_digits(std::string_view sv) noexcept
{
    if (sv.empty()) return false;
    for (char c : sv) {
        if (c < '0' || c > '9') return false;
    }
    return true;
}

// Parse `<stem>_YYYYMMDD_HHMMSS[_<index>]<ext>`.
bool try_parse_rotated(
    std::string_view fname, std::string_view stem, std::string_view ext,
    std::string& ts_out, uint64_t& idx_out
)
{
    if (fname.size() < stem.size() + 1 + 15 + ext.size()) return false;
    if (!fname.starts_with(stem) || fname[stem.size()] != '_') return false;
    if (!ext.empty() && !fname.ends_with(ext)) return false;

    const std::string_view mid =
        fname.substr(stem.size() + 1, fname.size() - stem.size() - 1 - ext.size());
    if (mid.size() < 15) return false;

    const std::string_view ts = mid.substr(0, 15);
    if (!is_ascii_digits(ts.substr(0, 8)) || ts[8] != '_' ||
        !is_ascii_digits(ts.substr(9, 6)))
        return false;

    if (mid.size() == 15) {
        idx_out = 0;
    } else if (mid.size() > 16 && mid[15] == '_') {
        const std::string_view idx_sv = mid.substr(16);
        if (!is_ascii_digits(idx_sv) || idx_sv.size() >= 24) return false;
        char buf[24];
        std::memcpy(buf, idx_sv.data(), idx_sv.size());
        buf[idx_sv.size()]   = '\0';
        errno                = 0;
        char* end            = nullptr;
        unsigned long long v = std::strtoull(buf, &end, 10);
        if (errno != 0 || !end || *end != '\0') return false;
        idx_out = static_cast<uint64_t>(v);
    } else {
        return false;
    }

    ts_out.assign(ts);
    return true;
}

void format_timestamp(time_t t, char out[16]) noexcept
{
    if (t <= 0) t = time(nullptr);
    struct tm tm_buf {};
    if ((localtime_r(&t, &tm_buf) == nullptr && gmtime_r(&t, &tm_buf) == nullptr) ||
        strftime(out, 16, "%Y%m%d_%H%M%S", &tm_buf) != 15) {
        std::memcpy(out, "00000000_000000", 16);
    }
}

void emit_stream(bool is_stderr, const char* ptr, size_t len) noexcept
{
    if (!ptr || len == 0) return;

#if defined(YATSU_HORIZ_MIRROR)
    std::fwrite(ptr, 1, len, stderr);
#else
    svcOutputDebugString(ptr, len);
#endif

    if (g_stdio_ready.load(std::memory_order_acquire)) {
        pthread_mutex_lock(&g_log_mutex);
        FILE* target = is_stderr ? g_stderr_file : g_stdout_file;
        if (target) {
            std::fwrite(ptr, 1, len, target);
            if (is_stderr || len >= 256 || std::memchr(ptr, '\n', len) != nullptr)
                std::fflush(target);
        }
        pthread_mutex_unlock(&g_log_mutex);

        if (!t_in_log_hook) {
            t_in_log_hook = true;
            yatsu::registry::dispatch_log_write(ptr, len);
            t_in_log_hook = false;
        }
    }
}

void emit_vprintf(bool is_stderr, const char* fmt, va_list ap) noexcept
{
    char buf[1024];
    const int n = std::vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    if (n <= 0) return;

    size_t len = static_cast<size_t>(n);
    if (len >= sizeof(buf) - 1) len = sizeof(buf) - 2;
    if (buf[len - 1] != '\n') {
        buf[len++] = '\n';
        buf[len]   = '\0';
    }
    emit_stream(is_stderr, buf, len);
}

#if !defined(YATSU_HORIZ_MIRROR)
ssize_t devoptab_stdout_write(struct _reent*, void*, const char* ptr, size_t len)
{
    emit_stream(false, ptr, len);
    return static_cast<ssize_t>(len);
}

ssize_t devoptab_stderr_write(struct _reent*, void*, const char* ptr, size_t len)
{
    emit_stream(true, ptr, len);
    return static_cast<ssize_t>(len);
}

void install_devoptab()
{
    static devoptab_t s_out_tab {};
    static devoptab_t s_err_tab {};
    s_out_tab.name         = "yatsu_out";
    s_out_tab.write_r      = devoptab_stdout_write;
    s_err_tab.name         = "yatsu_err";
    s_err_tab.write_r      = devoptab_stderr_write;
    devoptab_list[STD_OUT] = &s_out_tab;
    devoptab_list[STD_ERR] = &s_err_tab;
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
}
#endif

} // namespace

namespace yatsu::log {

void rotate_file(const char* path, int keep) noexcept
{
    if (!path || !path[0]) return;

    const std::string_view p(path);
    const size_t slash = p.rfind('/');
    const std::string parent_dir =
        (slash == std::string_view::npos)
            ? std::string(".")
            : (slash == 0 ? std::string("/") : std::string(p.substr(0, slash)));
    const std::string_view filename =
        (slash == std::string_view::npos) ? p : p.substr(slash + 1);
    if (filename.empty()) return;

    const size_t dot = filename.rfind('.');
    const std::string_view stem =
        (dot != std::string_view::npos && dot > 0) ? filename.substr(0, dot) : filename;
    const std::string_view ext = (dot != std::string_view::npos && dot > 0)
                                   ? filename.substr(dot)
                                   : std::string_view {};

    const std::string logs_dir =
        (parent_dir == "/") ? std::string("/logs") : (parent_dir + "/logs");
    const int keep_clamped = (keep < 0) ? 0 : keep;

    struct stat st {};
    if (stat(path, &st) == 0 && S_ISREG(st.st_mode)) {
        if (st.st_size <= 0 || keep_clamped == 0) {
            unlink(path);
        } else {
            mkdir(logs_dir.c_str(), 0777);
            char ts[16];
            format_timestamp(st.st_mtime, ts);

            bool has_same_ts = false;
            uint64_t max_idx = 0;
            if (DIR* d = opendir(logs_dir.c_str())) {
                std::string parsed_ts;
                while (struct dirent* ent = readdir(d)) {
                    uint64_t idx = 0;
                    if (try_parse_rotated(ent->d_name, stem, ext, parsed_ts, idx) &&
                        parsed_ts == ts) {
                        if (!has_same_ts || idx > max_idx) max_idx = idx;
                        has_same_ts = true;
                    }
                }
                closedir(d);
            }

            std::string dest = logs_dir;
            dest.push_back('/');
            dest.append(stem);
            dest.push_back('_');
            dest.append(ts);
            if (has_same_ts) {
                char suffix[32];
                std::snprintf(
                    suffix, sizeof(suffix), "_%llu",
                    static_cast<unsigned long long>(max_idx + 1)
                );
                dest.append(suffix);
            }
            dest.append(ext);
            std::rename(path, dest.c_str());
        }
    }

    if (DIR* d = opendir(logs_dir.c_str())) {
        struct RotatedEntry {
            std::string ts;
            uint64_t idx;
            std::string name;
        };
        std::vector<RotatedEntry> entries;
        std::string parsed_ts;
        while (struct dirent* ent = readdir(d)) {
            uint64_t idx = 0;
            if (try_parse_rotated(ent->d_name, stem, ext, parsed_ts, idx))
                entries.push_back(RotatedEntry { parsed_ts, idx, ent->d_name });
        }
        closedir(d);

        if (entries.size() > static_cast<size_t>(keep_clamped)) {
            std::sort(
                entries.begin(), entries.end(),
                [](const RotatedEntry& a, const RotatedEntry& b) {
                    if (a.ts != b.ts) return a.ts < b.ts;
                    return a.idx < b.idx;
                }
            );
            const size_t to_delete = entries.size() - static_cast<size_t>(keep_clamped);
            for (size_t i = 0; i < to_delete; ++i) {
                std::string full = logs_dir;
                full.push_back('/');
                full.append(entries[i].name);
                unlink(full.c_str());
            }
        }
    }
}

void init(const char* stdout_path, const char* stderr_path, int keep)
{
    g_log_keep = (keep < 0) ? 0 : keep;

    const bool has_out = (stdout_path && stdout_path[0]);
    const bool has_err = (stderr_path && stderr_path[0]);
    const bool shared_path =
        has_out && has_err && std::strcmp(stdout_path, stderr_path) == 0;

    if (has_out) rotate_file(stdout_path, g_log_keep);
    if (has_err && !shared_path) rotate_file(stderr_path, g_log_keep);

    pthread_mutex_lock(&g_log_mutex);
    if (has_out) g_stdout_file = std::fopen(stdout_path, "w");
    if (shared_path) g_stderr_file = g_stdout_file;
    else if (has_err) g_stderr_file = std::fopen(stderr_path, "w");
    pthread_mutex_unlock(&g_log_mutex);

#if !defined(YATSU_HORIZ_MIRROR)
    install_devoptab();
#endif
    g_stdio_ready.store(true, std::memory_order_release);
}

void flush() noexcept
{
    pthread_mutex_lock(&g_log_mutex);
    if (g_stdout_file) {
        std::fflush(g_stdout_file);
        fsync(fileno(g_stdout_file));
    }
    if (g_stderr_file && g_stderr_file != g_stdout_file) {
        std::fflush(g_stderr_file);
        fsync(fileno(g_stderr_file));
    }
    pthread_mutex_unlock(&g_log_mutex);
}

} // namespace yatsu::log

extern "C" {

void yatsu_logf(const char* fmt, ...)
{
    if (!fmt) return;
    va_list ap;
    va_start(ap, fmt);
    emit_vprintf(false, fmt, ap);
    va_end(ap);
}

void yatsu_errf(const char* fmt, ...)
{
    if (!fmt) return;
    va_list ap;
    va_start(ap, fmt);
    emit_vprintf(true, fmt, ap);
    va_end(ap);
}

void yatsu_log_rotate(const char* path) { yatsu::log::rotate_file(path, g_log_keep); }

} // extern "C"
