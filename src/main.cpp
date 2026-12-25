// CoreCLR host entry point for Horizon OS and the Linux mirror.
#include "coreclrhost.h"
#include "host_internal.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <pthread.h>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <unordered_set>
#include <vector>

extern "C" {
extern const char* const g_yatsu_default_title;
#if !defined(YATSU_HORIZ_MIRROR)
extern int __system_argc;
extern char** __system_argv;
#endif
}

namespace {

struct ClrThreadContext {
    const yatsu::HostConfig* cfg = nullptr;
    std::string host_exe_path;
    std::string tpa;
    std::string app_paths;
    std::string app_base_dir;
    std::string resource_roots;
    std::string native_dirs;
    int exit_code = 0;
};

bool is_existing_dir(const std::string& path) noexcept
{
    if (path.empty()) return false;
    struct stat st {};
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string join_colon(const std::vector<std::string>& items)
{
    std::string out;
    for (const auto& s : items) {
        if (s.empty()) continue;
        if (!out.empty()) out.push_back(':');
        out.append(s);
    }
    return out;
}

void coreclr_error_writer(const char* message)
{
    yatsu_errf("coreclr: %s", message ? message : "");
}

bool iends_with_sv(std::string_view s, std::string_view suffix) noexcept
{
    if (s.size() < suffix.size()) return false;
    return yatsu::iequals(s.substr(s.size() - suffix.size()), suffix);
}

bool iends_with_dll(std::string_view name) noexcept { return iends_with_sv(name, ".dll"); }

bool is_satellite_resource_dll(std::string_view name) noexcept
{
    return iends_with_sv(name, ".resources.dll");
}

void push_unique_str(std::vector<std::string>& vec, std::string_view s)
{
    if (s.empty()) return;
    for (const auto& existing : vec) {
        if (existing == s) return;
    }
    vec.emplace_back(s);
}

std::string dirname_of(std::string_view p)
{
    const size_t slash = p.rfind('/');
    if (slash == std::string_view::npos) return {};
    if (slash == 0) return "/";
    return std::string(p.substr(0, slash));
}

std::string lower_stem(std::string_view filename)
{
    const size_t stem_len = filename.size() >= 4 ? filename.size() - 4 : filename.size();
    std::string stem;
    stem.reserve(stem_len);
    for (size_t i = 0; i < stem_len; ++i) stem.push_back(yatsu::ascii_lower(filename[i]));
    return stem;
}

bool append_tpa_dir(
    const std::string& dir, std::unordered_set<std::string>& seen_stems,
    std::string& tpa_out, bool deduplicate_warn
)
{
    DIR* d = opendir(dir.c_str());
    if (!d) return false;

    std::vector<std::string> dll_names;
    while (struct dirent* ent = readdir(d)) {
        const std::string_view name(ent->d_name);
        if (iends_with_dll(name)) dll_names.emplace_back(name);
    }
    closedir(d);

    std::sort(dll_names.begin(), dll_names.end());

    for (const auto& name : dll_names) {
        if (!deduplicate_warn && is_satellite_resource_dll(name)) continue;
        if (!seen_stems.insert(lower_stem(name)).second) {
            if (deduplicate_warn && yatsu_config_verbose())
                yatsu_logf(
                    "yatsu: tpa skipping duplicate %s/%s\n", dir.c_str(), name.c_str()
                );
            continue;
        }
        if (!tpa_out.empty()) tpa_out.push_back(':');
        tpa_out.append(dir);
        tpa_out.push_back('/');
        tpa_out.append(name);
    }
    return true;
}

void collect_dlls_recursive(const std::string& dir, std::vector<std::string>& paths_out)
{
    DIR* d = opendir(dir.c_str());
    if (!d) return;

    std::vector<std::string> subdirs;
    while (struct dirent* ent = readdir(d)) {
        const std::string_view name(ent->d_name);
        if (name == "." || name == "..") continue;

        bool is_dir = false;
        bool is_reg = false;
#ifdef DT_DIR
        if (ent->d_type == DT_DIR) {
            is_dir = true;
        } else if (ent->d_type == DT_REG) {
            is_reg = true;
        } else if (ent->d_type != DT_UNKNOWN && ent->d_type != DT_LNK) {
            continue;
        }
#endif
        if (!is_dir && !is_reg) {
            std::string full = dir;
            full.push_back('/');
            full.append(name);
            struct stat st {};
            if (stat(full.c_str(), &st) != 0) continue;
            if (S_ISDIR(st.st_mode)) subdirs.emplace_back(std::move(full));
            else if (S_ISREG(st.st_mode) && iends_with_dll(name))
                paths_out.emplace_back(std::move(full));
            continue;
        }

        if (is_dir) {
            std::string full = dir;
            full.push_back('/');
            full.append(name);
            subdirs.emplace_back(std::move(full));
        } else if (iends_with_dll(name)) {
            std::string full = dir;
            full.push_back('/');
            full.append(name);
            paths_out.emplace_back(std::move(full));
        }
    }
    closedir(d);

    for (const auto& sub : subdirs) collect_dlls_recursive(sub, paths_out);
}

// HACK: Stand-in for hostfxr .deps.json probing until yatsu parses .deps.json
// directly: keep satellite *.resources.dll out of TPA and register their parent
// directories in PLATFORM_RESOURCE_ROOTS so coreclr resolves cultures natively.
bool append_tpa_dir_recursive(
    const std::string& root_dir,
    std::unordered_set<std::string>& seen_stems,
    std::string& tpa_out,
    std::vector<std::string>& resource_roots_out
)
{
    std::vector<std::string> dll_paths;
    collect_dlls_recursive(root_dir, dll_paths);
    if (dll_paths.empty()) return false;

    std::sort(dll_paths.begin(), dll_paths.end());

    for (const auto& full : dll_paths) {
        const size_t slash          = full.rfind('/');
        const std::string_view base = (slash == std::string::npos)
                                        ? std::string_view(full)
                                        : std::string_view(full).substr(slash + 1);
        if (is_satellite_resource_dll(base)) {
            const std::string culture_dir = dirname_of(full);
            const std::string res_root    = dirname_of(culture_dir);
            if (!res_root.empty() && res_root != "/")
                push_unique_str(resource_roots_out, res_root);
            continue;
        }
        if (!seen_stems.insert(lower_stem(base)).second) {
            if (yatsu_config_verbose())
                yatsu_logf("yatsu: tpa skipping duplicate %s\n", full.c_str());
            continue;
        }
        if (!tpa_out.empty()) tpa_out.push_back(':');
        tpa_out.append(full);
    }
    return true;
}

std::string derive_app_dir(const std::string& entry, const std::string& fallback_dir)
{
    const size_t slash = entry.rfind('/');
    if (slash != std::string::npos && slash > 0) return entry.substr(0, slash);
    return fallback_dir;
}

void* clr_thread_main(void* arg)
{
    auto* ctx                    = static_cast<ClrThreadContext*>(arg);
    const yatsu::HostConfig& cfg = *ctx->cfg;

    const char* keys[] = {
        "TRUSTED_PLATFORM_ASSEMBLIES",
        "APP_PATHS",
        "APP_CONTEXT_BASE_DIRECTORY",
        "PLATFORM_RESOURCE_ROOTS",
        "NATIVE_DLL_SEARCH_DIRECTORIES",
    };
    const char* vals[] = {
        ctx->tpa.c_str(),
        ctx->app_paths.c_str(),
        ctx->app_base_dir.c_str(),
        ctx->resource_roots.c_str(),
        ctx->native_dirs.c_str(),
    };

    void* host_handle      = nullptr;
    unsigned int domain_id = 0;
    int rc                 = coreclr_initialize(
        ctx->host_exe_path.c_str(),
        "yatsu",
        static_cast<int>(sizeof(keys) / sizeof(keys[0])),
        keys,
        vals,
        &host_handle,
        &domain_id
    );

    if (rc != 0) {
        yatsu_errf("yatsu: coreclr_initialize failed: 0x%x\n", rc);
        ctx->exit_code = rc;
        return nullptr;
    }
    yatsu_logf("yatsu: CoreCLR initialized\n");

    std::vector<const char*> argv_ptrs;
    argv_ptrs.reserve(cfg.managed_args.size());
    for (const auto& a : cfg.managed_args) argv_ptrs.push_back(a.c_str());

    unsigned int managed_exit_code = 0;
    rc                             = coreclr_execute_assembly(
        host_handle,
        domain_id,
        static_cast<int>(argv_ptrs.size()),
        argv_ptrs.empty() ? nullptr : argv_ptrs.data(),
        cfg.entry.c_str(),
        &managed_exit_code
    );
    yatsu_logf("yatsu: assembly exited rc=0x%x exit=%u\n", rc, managed_exit_code);

    coreclr_shutdown(host_handle, domain_id);
    ctx->exit_code = (rc != 0) ? rc : static_cast<int>(managed_exit_code);
    return nullptr;
}

} // namespace

int main(int argc, char* argv[])
{
    const bool has_nro_romfs = yatsu::romfs::mount_nro();

    const yatsu::HostConfig& cfg = yatsu::config::load(argc, argv, g_yatsu_default_title);

    yatsu::log::init(
        cfg.stdout_file.empty() ? nullptr : cfg.stdout_file.c_str(),
        cfg.stderr_file.empty() ? nullptr : cfg.stderr_file.c_str(),
        cfg.log_keep
    );

    if (!g_yatsu_allow_runtime_override && !has_nro_romfs) {
        yatsu_errf(
            "yatsu: failed to mount embedded RomFS (required when runtime_override is disabled)\n"
        );
        yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
    }

    std::string host_exe_path;
#if defined(YATSU_HORIZ_MIRROR)
    char exe_buf[PATH_MAX];
    const ssize_t exe_len = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (exe_len > 0) {
        exe_buf[exe_len] = '\0';
        host_exe_path.assign(exe_buf);
    } else {
        host_exe_path = cfg.base_dir + "/yatsu";
    }
#else
    if (__system_argc > 0 && __system_argv && __system_argv[0] &&
        __system_argv[0][0] == '/')
        host_exe_path = __system_argv[0];
    else
        host_exe_path = cfg.base_dir + "/yatsu.nro";
#endif
    const std::string host_exe_dir = dirname_of(host_exe_path);

    // Build layered runtime (BCL + ICU) search order (highest priority first):
    //   1. Explicit framework_dir directory from yatsu.ini
    //   2. <host_exe_dir> (host executable / NRO directory)
    //   3. <base_dir>/runtime (directory / per-file dev override)
    //   4. /romfs (NRO-embedded runtime, when YATSU_EMBED_RUNTIME is enabled)
    const bool has_embedded_rt       = (YATSU_EMBED_RUNTIME != 0) && has_nro_romfs;
    const bool allow_ext_rt =
        g_yatsu_allow_runtime_override && (cfg.runtime_override || !has_embedded_rt);
    const std::string default_rt_dir = cfg.base_dir + "/runtime";

    std::vector<std::string> fw_layers;
    std::string primary_fw_dir;
    if (allow_ext_rt) {
        if (!cfg.framework_dir.empty()) {
            if (is_existing_dir(cfg.framework_dir)) {
                push_unique_str(fw_layers, cfg.framework_dir);
                primary_fw_dir = cfg.framework_dir;
            } else {
                yatsu_errf(
                    "yatsu: configured framework_dir '%s' does not exist\n",
                    cfg.framework_dir.c_str()
                );
                yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
            }
        }
        if (!host_exe_dir.empty() && is_existing_dir(host_exe_dir))
            push_unique_str(fw_layers, host_exe_dir);
        // Ignore the repo's runtime/ submodule checkout when running from the source tree.
        if (is_existing_dir(default_rt_dir) &&
            access((default_rt_dir + "/.git").c_str(), F_OK) != 0) {
            push_unique_str(fw_layers, default_rt_dir);
            if (primary_fw_dir.empty()) primary_fw_dir = default_rt_dir;
        }
    }
    if (has_embedded_rt) {
        push_unique_str(fw_layers, "/romfs");
        if (primary_fw_dir.empty()) primary_fw_dir = "/romfs";
    }
    if (primary_fw_dir.empty()) {
        primary_fw_dir =
            !fw_layers.empty()
                ? fw_layers.front()
                : (!cfg.framework_dir.empty() ? cfg.framework_dir : default_rt_dir);
    }

    yatsu_logf(
        "yatsu: starting (title=%s, base=%s, config=%s, romfs=%d)\n",
        cfg.title.c_str(), cfg.base_dir.c_str(), cfg.loaded_from.c_str(),
        has_nro_romfs ? 1 : 0
    );

    if (!yatsu::heap::check_budget()) {
        yatsu_errf(
            "yatsu: insufficient heap (%zu MiB available, %zu MiB required); "
            "showing Title Takeover notice\n",
            yatsu::heap::detected_bytes() / (1024 * 1024),
            yatsu::heap::required_bytes() / (1024 * 1024)
        );
        yatsu::heap::show_title_takeover_notice();
        yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
    }

    yatsu::thread_pin::configure(cfg.host_core_mask);
    yatsu::exit_handler::init(cfg.title.c_str());
    yatsu::registry::init();
    yatsu::heap::dump();

    const std::string app_dir = derive_app_dir(cfg.entry, cfg.base_dir);

    coreclr_set_error_writer(coreclr_error_writer);

    setenv("DOTNET_LogEnable", cfg.verbose ? "1" : "0", 1);
    setenv("DOTNET_LogLevel", "6", 1);
    setenv("DOTNET_LogToConsole", "1", 1);

    setenv("DOTNET_PerfMapEnabled", cfg.perfmap ? "1" : "0", 1);
    setenv("DOTNET_PerfMapJitDumpPath", cfg.base_dir.c_str(), 1);

    if (cfg.gc_segment_mb != 0) {
        const size_t seg = static_cast<size_t>(cfg.gc_segment_mb) << 20;
        char seg_hex[32];
        std::snprintf(seg_hex, sizeof(seg_hex), "0x%zx", seg);
        setenv("DOTNET_GCSegmentSize", seg_hex, 1);
    }
    setenv("DOTNET_EnableEventPipe", "0", 1);
    setenv("DOTNET_EnableDiagnostics", "0", 1);
    setenv("DOTNET_ReadyToRun", "0", 1);
    setenv("DOTNET_gcConcurrent", cfg.bgc ? "1" : "0", 1);
    setenv("DOTNET_gcConservative", cfg.gc_precise ? "0" : "1", 1);
    setenv("DOTNET_TieredCompilation", cfg.tc ? "1" : "0", 1);
    setenv("DOTNET_TieredPGO", (cfg.tc && cfg.pgo) ? "1" : "0", 1);

    mkdir("/tmp", 0777);
    setenv("TMPDIR", "/tmp", 1);
    setenv("HOME", app_dir.c_str(), 0);
    setenv("YATSU_HORIZ", "1", 1);
    setenv("YATSU_BASE_DIR", cfg.base_dir.c_str(), 1);

    yatsu::config::apply_env();
    yatsu::registry::dispatch_init(primary_fw_dir.c_str(), app_dir.c_str());

    struct stat entry_st {};
    if (stat(cfg.entry.c_str(), &entry_st) != 0 || !S_ISREG(entry_st.st_mode)) {
        yatsu_errf("yatsu: entry assembly '%s' not found\n", cfg.entry.c_str());
        yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
    }
    if (chdir(app_dir.c_str()) != 0) {
        yatsu_errf("yatsu: chdir('%s') failed (errno=%d)\n", app_dir.c_str(), errno);
        yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
    }

    std::string icu_path;
    if (!cfg.icu_data.empty() && access(cfg.icu_data.c_str(), R_OK) == 0) {
        icu_path = cfg.icu_data;
    } else {
        for (const auto& layer : fw_layers) {
            const std::string cand = layer + "/icudt77l.dat";
            if (access(cand.c_str(), R_OK) == 0) {
                icu_path = cand;
                break;
            }
        }
        if (icu_path.empty())
            icu_path =
                !cfg.icu_data.empty() ? cfg.icu_data : (primary_fw_dir + "/icudt77l.dat");
    }

    const std::string layers_joined = join_colon(fw_layers);
    yatsu_logf(
        "yatsu: runtime layers=[%s] icu=%s\n",
        layers_joined.empty() ? "(none)" : layers_joined.c_str(),
        icu_path.c_str()
    );

    if (!yatsu::icu::init(icu_path.c_str())) {
        yatsu_errf(
            "yatsu: ICU initialization failed (set "
            "DOTNET_SYSTEM_GLOBALIZATION_INVARIANT=1 to bypass)\n"
        );
        yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
    }

    yatsu_logf(
        "yatsu: launching %s (bgc=%d tc=%d pgo=%d gc_precise=%d args=%zu)\n",
        cfg.entry.c_str(), cfg.bgc ? 1 : 0, cfg.tc ? 1 : 0, cfg.pgo ? 1 : 0,
        cfg.gc_precise ? 1 : 0, cfg.managed_args.size()
    );

    // Build stem-deduplicated TPA list:
    // 1. First System.Private.CoreLib.dll found across fw_layers wins.
    // 2. Application assemblies in app_dir and probe_dirs take precedence over
    //    non-CoreLib runtime assemblies (e.g. app-bundled FNA.dll).
    // 3. Remaining BCL assemblies are filled from fw_layers in priority order
    //    (framework_dir > <host_exe_dir> > runtime/ > NRO /romfs).
    std::unordered_set<std::string> seen_stems;
    seen_stems.reserve(256);
    std::string tpa;
    tpa.reserve(32 * 1024);

    bool found_corelib = false;
    for (const auto& layer : fw_layers) {
        const std::string corelib = layer + "/System.Private.CoreLib.dll";
        if (access(corelib.c_str(), F_OK) == 0) {
            found_corelib = true;
            seen_stems.emplace("system.private.corelib");
            tpa.append(corelib);
            break;
        }
    }
    if (!found_corelib) {
        yatsu_errf(
            "yatsu: System.Private.CoreLib.dll not found in runtime layers [%s]\n",
            layers_joined.empty() ? "(none)" : layers_joined.c_str()
        );
        yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
    }

    std::vector<std::string> resource_roots_list;
    append_tpa_dir(app_dir, seen_stems, tpa, false);
    for (const auto& pdir : cfg.probe_dirs) {
        const std::string resolved =
            (!pdir.empty() && pdir[0] == '/') ? pdir : (app_dir + "/" + pdir);
        append_tpa_dir_recursive(resolved, seen_stems, tpa, resource_roots_list);
    }

    for (const auto& layer : fw_layers) {
        if (layer != app_dir) append_tpa_dir(layer, seen_stems, tpa, true);
    }

    std::vector<std::string> app_path_list;
    app_path_list.push_back(app_dir);
    for (const auto& layer : fw_layers) {
        if (layer != app_dir) app_path_list.push_back(layer);
    }

    std::string app_base_dir = app_dir;
    if (app_base_dir.empty() || app_base_dir.back() != '/') app_base_dir.push_back('/');

    ClrThreadContext clr_ctx;
    clr_ctx.cfg            = &cfg;
    clr_ctx.host_exe_path  = std::move(host_exe_path);
    clr_ctx.tpa            = std::move(tpa);
    clr_ctx.app_paths      = join_colon(app_path_list);
    clr_ctx.app_base_dir   = std::move(app_base_dir);
    clr_ctx.resource_roots = join_colon(resource_roots_list);
    clr_ctx.native_dirs    = layers_joined.empty() ? primary_fw_dir : layers_joined;

    // Run CoreCLR on an 8 MiB stack pthread (main thread stack is small and
    // conservative GC stack-bounds detection expects pthread bounds).
    pthread_t clr_thread {};
    pthread_attr_t attr {};
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, 8 * 1024 * 1024);
    if (pthread_create(&clr_thread, &attr, clr_thread_main, &clr_ctx) != 0) {
        yatsu_errf("yatsu: failed to create CLR thread\n");
        pthread_attr_destroy(&attr);
        yatsu::exit_handler::terminate(yatsu::ExitReason::LoadFailure, 1);
    }
    pthread_attr_destroy(&attr);
    pthread_join(clr_thread, nullptr);

    yatsu::exit_handler::terminate(yatsu::ExitReason::MainReturn, clr_ctx.exit_code);
}
