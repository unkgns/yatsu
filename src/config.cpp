// Layered INI configuration loader and plugin key/value query service.
// Search order: built-in defaults -> /romfs/yatsu.ini ->
// <nro_dir>/<config_name> -> CLI .ini -> CLI .dll / managed args.
#include "host_internal.hpp"

#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>
#include <unistd.h>
#include <utility>
#include <vector>

extern "C" {
extern const char* const g_yatsu_config_name;
#if !defined(YATSU_HORIZ_MIRROR)
extern int __system_argc;
extern char** __system_argv;
#endif
}

namespace {

using yatsu::ascii_lower;
using yatsu::iequals;

struct SectionKeyVal {
    std::string section;
    std::string key;
    std::string val;
};

yatsu::HostConfig g_cfg;
std::vector<SectionKeyVal> g_kv_store;
std::vector<std::pair<std::string, std::string>> g_env_store;
#if !defined(YATSU_HORIZ_MIRROR)
std::string g_norm_argv0;
#endif

std::string to_lower_ascii(std::string_view sv)
{
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) out.push_back(ascii_lower(c));
    return out;
}

bool iends_with(std::string_view s, std::string_view suffix) noexcept
{
    if (s.size() < suffix.size()) return false;
    return iequals(s.substr(s.size() - suffix.size()), suffix);
}

std::string_view trim_ws(std::string_view sv) noexcept
{
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.front())))
        sv.remove_prefix(1);
    while (!sv.empty() && std::isspace(static_cast<unsigned char>(sv.back())))
        sv.remove_suffix(1);
    return sv;
}

std::string normalize_sdmc_path(std::string_view path)
{
    if (path.size() >= 6 && iequals(path.substr(0, 6), "sdmc:/")) path.remove_prefix(5);
    return std::string(path);
}

std::string_view unquote_scalar(std::string_view val) noexcept
{
    if (val.size() >= 2 && (val.front() == '"' || val.front() == '\'') &&
        val.back() == val.front() && val.find(val.front(), 1) == val.size() - 1) {
        val.remove_prefix(1);
        val.remove_suffix(1);
    }
    return val;
}

std::string lexically_clean_abs(std::string_view abs_path)
{
    std::vector<std::string_view> parts;
    size_t pos = 0;
    while (pos < abs_path.size()) {
        while (pos < abs_path.size() && abs_path[pos] == '/') ++pos;
        if (pos >= abs_path.size()) break;
        size_t end = abs_path.find('/', pos);
        if (end == std::string_view::npos) end = abs_path.size();
        const std::string_view seg = abs_path.substr(pos, end - pos);
        if (seg == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (seg != ".") {
            parts.push_back(seg);
        }
        pos = end;
    }
    if (parts.empty()) return "/";
    std::string out;
    out.reserve(abs_path.size());
    for (const auto& seg : parts) {
        out.push_back('/');
        out.append(seg);
    }
    return out;
}

std::string resolve_path(std::string_view base_abs, std::string_view raw)
{
    std::string p = normalize_sdmc_path(raw);
    if (p.empty()) return p;
    if (p[0] == '/') return lexically_clean_abs(p);
    if (p.find(":/") != std::string::npos) return p;
    if (base_abs.empty()) return p;
    std::string joined(base_abs);
    if (joined.back() != '/') joined.push_back('/');
    joined.append(p);
    return (joined[0] == '/') ? lexically_clean_abs(joined) : joined;
}

bool parse_bool_sv(std::string_view v, bool fallback) noexcept
{
    if (v.empty()) return fallback;
    if (iequals(v, "1") || iequals(v, "true") || iequals(v, "yes") || iequals(v, "on"))
        return true;
    if (iequals(v, "0") || iequals(v, "false") || iequals(v, "no") || iequals(v, "off"))
        return false;
    return fallback;
}

void kv_upsert(std::string_view section, std::string_view key, std::string_view val)
{
    for (auto& entry : g_kv_store) {
        if (iequals(entry.section, section) && iequals(entry.key, key)) {
            entry.val.assign(val);
            return;
        }
    }
    g_kv_store.push_back(
        SectionKeyVal { to_lower_ascii(section), to_lower_ascii(key), std::string(val) }
    );
}

const std::string* kv_find(std::string_view section, std::string_view key) noexcept
{
    for (const auto& entry : g_kv_store) {
        if (iequals(entry.section, section) && iequals(entry.key, key)) return &entry.val;
    }
    return nullptr;
}

void kv_erase(std::string_view section, std::string_view key)
{
    for (size_t i = 0; i < g_kv_store.size();) {
        if (iequals(g_kv_store[i].section, section) && iequals(g_kv_store[i].key, key))
            g_kv_store.erase(g_kv_store.begin() + static_cast<ptrdiff_t>(i));
        else ++i;
    }
}

void env_upsert(std::string key, std::string val)
{
    for (auto& entry : g_env_store) {
        if (entry.first == key) {
            entry.second = std::move(val);
            return;
        }
    }
    g_env_store.emplace_back(std::move(key), std::move(val));
}

bool parse_u64_sv(std::string_view sv, uint64_t& out) noexcept
{
    if (sv.empty() || sv.size() >= 64 || sv.front() == '-') return false;
    char buf[64];
    std::memcpy(buf, sv.data(), sv.size());
    buf[sv.size()]       = '\0';
    char* end            = nullptr;
    unsigned long long v = std::strtoull(buf, &end, 0);
    if (!end || end == buf || *end != '\0') return false;
    out = static_cast<uint64_t>(v);
    return true;
}

void parse_probe_dirs(std::string_view val, std::vector<std::string>& out)
{
    out.clear();
    size_t pos = 0;
    while (pos <= val.size()) {
        size_t sep = val.find_first_of(",:", pos);
        if (sep == std::string_view::npos) sep = val.size();
        const std::string_view seg = trim_ws(val.substr(pos, sep - pos));
        if (!seg.empty()) out.emplace_back(normalize_sdmc_path(seg));
        if (sep == val.size()) break;
        pos = sep + 1;
    }
}

void parse_args_string(std::string_view val, std::vector<std::string>& out)
{
    out.clear();
    size_t i = 0;
    while (i < val.size()) {
        while (i < val.size() && std::isspace(static_cast<unsigned char>(val[i]))) ++i;
        if (i >= val.size()) break;
        std::string tok;
        char quote = '\0';
        while (i < val.size()) {
            const char c = val[i];
            if (quote != '\0') {
                if (c == quote) {
                    quote = '\0';
                    ++i;
                } else {
                    tok.push_back(c);
                    ++i;
                }
            } else if (c == '\'' || c == '"') {
                quote = c;
                ++i;
            } else if (std::isspace(static_cast<unsigned char>(c))) {
                break;
            } else {
                tok.push_back(c);
                ++i;
            }
        }
        out.emplace_back(std::move(tok));
    }
}

void apply_kv(std::string_view section, std::string_view key, std::string_view raw_val)
{
    if (section.empty() || key.empty()) return;

    if (iequals(section, "app") && iequals(key, "args")) {
        kv_upsert(section, key, raw_val);
        parse_args_string(raw_val, g_cfg.managed_args);
        return;
    }

    const std::string_view val = unquote_scalar(raw_val);

    if (iequals(section, "env")) {
        env_upsert(std::string(key), std::string(val));
        return;
    }

    if (iequals(section, "runtime") && iequals(key, "runtime_override")) {
        if (g_yatsu_allow_runtime_override)
            g_cfg.runtime_override = parse_bool_sv(val, g_cfg.runtime_override);
        kv_upsert("runtime", "runtime_override", g_cfg.runtime_override ? "true" : "false");
        return;
    }

    kv_upsert(section, key, val);

    if (iequals(section, "app")) {
        if (iequals(key, "base_dir")) {
            g_cfg.base_dir = resolve_path(g_cfg.base_dir, val);
        } else if (iequals(key, "entry")) {
            g_cfg.entry = normalize_sdmc_path(val);
        } else if (iequals(key, "title")) {
            g_cfg.title = std::string(val);
        } else if (iequals(key, "probe_dirs")) {
            parse_probe_dirs(val, g_cfg.probe_dirs);
        }
    } else if (iequals(section, "runtime")) {
        if (iequals(key, "framework_dir")) {
            g_cfg.framework_dir = normalize_sdmc_path(val);
        } else if (iequals(key, "icu_data")) {
            g_cfg.icu_data = normalize_sdmc_path(val);
        } else if (iequals(key, "gc_segment_mb")) {
            uint64_t mb = 0;
            if (parse_u64_sv(val, mb) && (mb == 0 || (mb >= 4 && mb <= 4096)))
                g_cfg.gc_segment_mb = static_cast<uint32_t>(mb);
        } else if (iequals(key, "bgc")) {
            g_cfg.bgc = parse_bool_sv(val, g_cfg.bgc);
        } else if (iequals(key, "tc")) {
            g_cfg.tc = parse_bool_sv(val, g_cfg.tc);
        } else if (iequals(key, "pgo")) {
            g_cfg.pgo = parse_bool_sv(val, g_cfg.pgo);
        } else if (iequals(key, "gc_precise")) {
            g_cfg.gc_precise = parse_bool_sv(val, g_cfg.gc_precise);
        } else if (iequals(key, "host_core_mask")) {
            uint64_t mask = 0;
            if (parse_u64_sv(val, mask)) g_cfg.host_core_mask = mask;
        }
    } else if (iequals(section, "log")) {
        if (iequals(key, "stdout")) {
            if (iequals(val, "none") || val.empty()) g_cfg.stdout_file.clear();
            else g_cfg.stdout_file = normalize_sdmc_path(val);
        } else if (iequals(key, "stderr")) {
            if (iequals(val, "none") || val.empty()) g_cfg.stderr_file.clear();
            else g_cfg.stderr_file = normalize_sdmc_path(val);
        } else if (iequals(key, "keep")) {
            uint64_t keep = 0;
            if (parse_u64_sv(val, keep))
                g_cfg.log_keep = (keep > 1000) ? 1000 : static_cast<int>(keep);
        } else if (iequals(key, "verbose")) {
            g_cfg.verbose = parse_bool_sv(val, g_cfg.verbose);
        } else if (iequals(key, "perfmap")) {
            g_cfg.perfmap = parse_bool_sv(val, g_cfg.perfmap);
        }
    }
}

bool parse_ini_file(const char* path)
{
    FILE* f = std::fopen(path, "r");
    if (!f) return false;

    std::string section;
    std::string line_str;
    char line_buf[1024];
    for (;;) {
        line_str.clear();
        bool got_data = false;
        while (std::fgets(line_buf, sizeof(line_buf), f)) {
            got_data = true;
            line_str.append(line_buf);
            if (!line_str.empty() && line_str.back() == '\n') break;
        }
        if (!got_data) break;

        std::string_view line = trim_ws(line_str);
        if (line.empty() || line.front() == '#' || line.front() == ';') continue;

        if (line.front() == '[') {
            const size_t close = line.find(']');
            if (close != std::string_view::npos)
                section = to_lower_ascii(trim_ws(line.substr(1, close - 1)));
            continue;
        }

        const size_t eq = line.find('=');
        if (eq == std::string_view::npos) continue;

        const std::string_view key     = trim_ws(line.substr(0, eq));
        const std::string_view raw_val = trim_ws(line.substr(eq + 1));
        apply_kv(section, key, raw_val);
    }

    std::fclose(f);
    if (g_cfg.loaded_from == "defaults") {
        g_cfg.loaded_from = path;
    } else {
        g_cfg.loaded_from.push_back('+');
        g_cfg.loaded_from.append(path);
    }
    return true;
}

std::string dirname_of(std::string_view p)
{
    const size_t slash = p.rfind('/');
    if (slash == std::string_view::npos) return {};
    if (slash == 0) return "/";
    return std::string(p.substr(0, slash));
}

} // namespace

namespace yatsu::config {

const HostConfig& load(int argc, char** argv, const char* default_title)
{
    g_kv_store.clear();
    g_env_store.clear();
    g_cfg                  = HostConfig {};
    g_cfg.runtime_override = g_yatsu_allow_runtime_override;
    kv_upsert("runtime", "runtime_override", g_cfg.runtime_override ? "true" : "false");
    g_cfg.entry            = "app/HelloWorld.dll";
    g_cfg.title       = (default_title && default_title[0]) ? default_title : "Yatsu";
    g_cfg.stdout_file = "stdout.log";
    g_cfg.stderr_file = "stderr.log";
    g_cfg.loaded_from = "defaults";

    char cwd_buf[PATH_MAX];
    const std::string startup_cwd =
        (getcwd(cwd_buf, sizeof(cwd_buf)) && cwd_buf[0] == '/')
            ? lexically_clean_abs(cwd_buf)
#if defined(YATSU_HORIZ_MIRROR)
            : "/";
#else
            : "/switch/yatsu";
#endif

    std::string nro_dir;
#if defined(YATSU_HORIZ_MIRROR)
    char exe_buf[PATH_MAX];
    const ssize_t exe_len = readlink("/proc/self/exe", exe_buf, sizeof(exe_buf) - 1);
    if (exe_len > 0) {
        exe_buf[exe_len] = '\0';
        nro_dir          = dirname_of(lexically_clean_abs(exe_buf));
    }
#endif
    if (nro_dir.empty() && argc > 0 && argv && argv[0] && argv[0][0]) {
        const std::string norm0 = normalize_sdmc_path(argv[0]);
        if (norm0.find('/') != std::string::npos)
            nro_dir = dirname_of(resolve_path(startup_cwd, norm0));
    }

    std::string cli_ini;
    std::string cli_entry;
    int first_managed = 1;
    if (argc > 1 && argv && argv[1] && argv[1][0]) {
        const std::string arg1 = resolve_path(startup_cwd, argv[1]);
        if (iends_with(arg1, ".ini")) {
            cli_ini       = arg1;
            first_managed = 2;
        } else if (iends_with(arg1, ".dll")) {
            cli_entry     = arg1;
            first_managed = 2;
        }
    }

    if (!cli_ini.empty() && !dirname_of(cli_ini).empty()) {
        g_cfg.base_dir = dirname_of(cli_ini);
    } else if (!nro_dir.empty()) {
        g_cfg.base_dir = nro_dir;
    } else if (!cli_entry.empty() && !dirname_of(cli_entry).empty()) {
        g_cfg.base_dir = dirname_of(cli_entry);
    } else {
        g_cfg.base_dir = startup_cwd;
    }

    if (yatsu::romfs::has_nro()) parse_ini_file("/romfs/yatsu.ini");

    std::string nro_ini;
    if (!nro_dir.empty() && g_yatsu_config_name && g_yatsu_config_name[0]) {
        nro_ini = nro_dir + "/" + g_yatsu_config_name;
        parse_ini_file(nro_ini.c_str());
    }

    if (!cli_ini.empty() && cli_ini != nro_ini) parse_ini_file(cli_ini.c_str());

    if (!cli_entry.empty()) g_cfg.entry = cli_entry;
    for (int i = first_managed; i < argc; ++i) {
        if (argv[i]) g_cfg.managed_args.emplace_back(argv[i]);
    }

    if (!g_yatsu_allow_runtime_override ||
        (!g_cfg.runtime_override && (YATSU_EMBED_RUNTIME != 0) && yatsu::romfs::has_nro())) {
        g_cfg.framework_dir.clear();
        g_cfg.icu_data.clear();
        kv_erase("runtime", "framework_dir");
        kv_erase("runtime", "icu_data");
    }

    g_cfg.entry = resolve_path(g_cfg.base_dir, g_cfg.entry);
    if (!g_cfg.framework_dir.empty())
        g_cfg.framework_dir = resolve_path(g_cfg.base_dir, g_cfg.framework_dir);
    if (!g_cfg.icu_data.empty())
        g_cfg.icu_data = resolve_path(g_cfg.base_dir, g_cfg.icu_data);
    if (!g_cfg.stdout_file.empty())
        g_cfg.stdout_file = resolve_path(g_cfg.base_dir, g_cfg.stdout_file);
    if (!g_cfg.stderr_file.empty())
        g_cfg.stderr_file = resolve_path(g_cfg.base_dir, g_cfg.stderr_file);

#if !defined(YATSU_HORIZ_MIRROR)
    // CoreCLR PAL's minipal_getexepath() reads __system_argv[0] and requires a
    // '/'-rooted POSIX path (Eden passes "homebrew" under --program; hbmenu
    // passes "sdmc:/switch/..."). Normalize after NRO RomFS has been mounted.
    if (__system_argc >= 1 && __system_argv && __system_argv[0]) {
        std::string norm0 = normalize_sdmc_path(__system_argv[0]);
        if (norm0.empty() || norm0[0] != '/') norm0 = g_cfg.base_dir + "/yatsu.nro";
        g_norm_argv0     = std::move(norm0);
        __system_argv[0] = g_norm_argv0.data();
    }
#endif

    return g_cfg;
}

void apply_env()
{
    for (const auto& kv : g_env_store) setenv(kv.first.c_str(), kv.second.c_str(), 1);
}

} // namespace yatsu::config

extern "C" {

const char*
yatsu_config_get_str(const char* section, const char* key, const char* fallback)
{
    if (!section || !key) return fallback;
    if (iequals(section, "app") && iequals(key, "title")) return g_cfg.title.c_str();
    if (const std::string* val = kv_find(section, key)) return val->c_str();
    return fallback;
}

bool yatsu_config_get_bool(const char* section, const char* key, bool fallback)
{
    if (!section || !key) return fallback;
    if (iequals(section, "runtime") && iequals(key, "runtime_override"))
        return g_cfg.runtime_override;
    if (const std::string* val = kv_find(section, key))
        return parse_bool_sv(*val, fallback);
    return fallback;
}

int yatsu_config_get_int(const char* section, const char* key, int fallback)
{
    if (!section || !key) return fallback;
    if (const std::string* val = kv_find(section, key)) {
        char* end   = nullptr;
        long parsed = std::strtol(val->c_str(), &end, 0);
        if (end && end != val->c_str() && *end == '\0') return static_cast<int>(parsed);
    }
    return fallback;
}

bool yatsu_config_verbose(void) { return g_cfg.verbose; }

const char* yatsu_base_dir(void) { return g_cfg.base_dir.c_str(); }

} // extern "C"
