// Internal C++20 interfaces shared across yatsu::host translation units.
#pragma once

#include "yatsu/plugin.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

extern "C" {
extern const bool g_yatsu_allow_runtime_override;
}

namespace yatsu {

constexpr char ascii_lower(char c) noexcept
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c;
}

constexpr bool iequals(std::string_view a, std::string_view b) noexcept
{
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (ascii_lower(a[i]) != ascii_lower(b[i])) return false;
    }
    return true;
}

struct HostConfig {
    std::string base_dir;
    std::string entry;
    std::string title;
    std::string framework_dir;
    std::string icu_data;
    bool runtime_override   = true;
    uint32_t gc_segment_mb  = 0; // 0 = use CoreCLR default (16 MiB on horiz)
    bool bgc                = true;
    bool tc                 = false;
    bool pgo                = false;
    bool gc_precise         = false;
    uint64_t host_core_mask = 0; // 0 = use full process InfoType_CoreMask
    std::string stdout_file;
    std::string stderr_file;
    int log_keep = 3;
    bool verbose = false;
    bool perfmap = false;
    std::string loaded_from;
    std::vector<std::string> probe_dirs;
    std::vector<std::string> managed_args;
};

enum class ExitReason : int {
    MainReturn      = 0,
    EnvironmentExit = 1,
    LoadFailure     = 2,
};

namespace heap {
bool check_budget() noexcept;
size_t detected_bytes() noexcept;
size_t required_bytes() noexcept;
void dump() noexcept;
void show_title_takeover_notice() noexcept;
} // namespace heap

namespace romfs {
bool mount_nro() noexcept;
bool has_nro() noexcept;
void shutdown() noexcept;
} // namespace romfs

namespace config {
const HostConfig& load(int argc, char** argv, const char* default_title);
void apply_env();
} // namespace config

namespace log {
void init(const char* stdout_path, const char* stderr_path, int keep);
void rotate_file(const char* path, int keep) noexcept;
void flush() noexcept;
} // namespace log

namespace icu {
bool init(const char* icudata_path);
} // namespace icu

namespace registry {
void init();
void dispatch_init(const char* framework_dir, const char* app_dir);
void notify_display_handoff() noexcept;
void dispatch_log_write(const char* data, size_t len) noexcept;
void dispatch_exit(int exit_code) noexcept;
void dispatch_shutdown() noexcept;
} // namespace registry

namespace thread_pin {
void configure(uint64_t mask) noexcept;
} // namespace thread_pin

namespace exit_handler {
void init(const char* title) noexcept;
[[noreturn]] void terminate(ExitReason reason, int code) noexcept;
} // namespace exit_handler

} // namespace yatsu
