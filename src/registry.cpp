// Plugin lifecycle dispatcher and static-LUT / dynamic-linker symbol resolver.
#include "host_internal.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <pthread.h>
#include <string>
#include <string_view>
#if defined(YATSU_WRAP_DLFCN)
#include <dlfcn.h>
#if defined(__GLIBC__)
#include <gnu/lib-names.h>
#endif
#endif
#if !defined(YATSU_HORIZ_MIRROR)
#include <switch.h>
#endif
#include <vector>

extern "C" {

// Emitted into ${target}_manifest.cpp by yatsu_add_nro().
extern const yatsu_plugin_desc_t* const* const g_yatsu_plugins;
extern const size_t g_yatsu_plugin_count;

// Generated BCL native symbol tables (tools/gen_symtab.py).
YATSU_DECLARE_SYMTAB(system_native);
YATSU_DECLARE_SYMTAB(compression_native);

#if defined(YATSU_WRAP_DLFCN)
// Underlying OS dynamic linker (libdl on Linux mirror or libounce.so on
// dynamically linked Switch 2 builds), bound via -Wl,--wrap=dl*.
extern void* __real_dlopen(const char* filename, int flags);
extern void* __real_dlsym(void* handle, const char* symbol);
extern int __real_dlclose(void* handle);
extern char* __real_dlerror(void);
#endif

extern int32_t SystemNative_Socket(
    int32_t addressFamily, int32_t socketType, int32_t protocolType,
    intptr_t* createdSocket
);

int32_t yatsu_SystemNative_Socket_hook(
    int32_t addressFamily, int32_t socketType, int32_t protocolType,
    intptr_t* createdSocket
);

} // extern "C"

namespace {

// --- Lazy one-time BSD socket initialization for System.Native ---------------

pthread_once_t g_socket_once = PTHREAD_ONCE_INIT;

void init_bsd_sockets()
{
#if !defined(YATSU_HORIZ_MIRROR)
    Result rc = socketInitializeDefault();
    if (R_FAILED(rc)) yatsu_logf("yatsu: socketInitializeDefault failed: 0x%x\n", rc);
#endif
}

// --- Built-in host symbol tables ---------------------------------------------

// Strictly sorted lexicographically by name for std::lower_bound.
const yatsu_sym_entry_t k_libc_syms[] = {
    { "free", reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&::free)) },
    { "malloc", reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(&::malloc)) },
    { "memcpy", reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(
                    static_cast<void* (*)(void*, const void*, size_t)>(&::memcpy)
                )) },
};

const yatsu_sym_table_t k_libc_table = {
    k_libc_syms,
    sizeof(k_libc_syms) / sizeof(k_libc_syms[0]),
};

// --- Normalized library registry ---------------------------------------------

struct RegisteredLib {
    std::string name;
    const yatsu_sym_table_t* table;
#if defined(YATSU_WRAP_DLFCN)
    const char* fallback_soname = nullptr;
    mutable void* dyn_handle    = nullptr;
    mutable bool dyn_tried      = false;
#endif
};

#if defined(YATSU_WRAP_DLFCN)
#if defined(LIBC_SO)
constexpr const char* k_system_libc_soname = LIBC_SO;
#else
constexpr const char* k_system_libc_soname = "libc.so";
#endif
pthread_mutex_t g_dyn_fallback_mutex = PTHREAD_MUTEX_INITIALIZER;
#endif

std::vector<RegisteredLib> g_libs;
pthread_once_t g_registry_once = PTHREAD_ONCE_INIT;
pthread_once_t g_handoff_once  = PTHREAD_ONCE_INIT;
std::atomic<bool> g_exit_done { false };
std::atomic<bool> g_shutdown_done { false };
char g_global_handle = 0;

void run_display_handoff() noexcept
{
    for (size_t i = 0; i < g_yatsu_plugin_count; ++i) {
        const yatsu_plugin_desc_t* p = g_yatsu_plugins[i];
        if (p && p->on_display_handoff) p->on_display_handoff();
    }
}

bool is_version_suffix(std::string_view s) noexcept
{
    if (s.empty()) return false;
    for (char c : s) {
        if (!((c >= '0' && c <= '9') || c == '.')) return false;
    }
    return true;
}

// Canonicalize DllImport names (e.g. "libSDL3.so.0", "SDL3.dll") to a bare
// lowercase stem; Mono's "__Internal" maps to "" (search all libraries).
std::string normalize_lib_name(std::string_view raw)
{
    const size_t slash = raw.find_last_of("/\\");
    if (slash != std::string_view::npos) raw.remove_prefix(slash + 1);

    if (raw.empty()) return {};

    std::string out;
    out.reserve(raw.size());
    for (char c : raw) out.push_back(yatsu::ascii_lower(c));

    if (out == "__internal") return {};

    const size_t so_ver = out.rfind(".so.");
    if (so_ver != std::string::npos &&
        is_version_suffix(std::string_view(out).substr(so_ver + 4))) {
        out.resize(so_ver);
    } else if (out.ends_with(".so")) {
        out.resize(out.size() - 3);
    } else if (out.ends_with(".dll")) {
        out.resize(out.size() - 4);
    } else if (out.ends_with(".dylib")) {
        out.resize(out.size() - 6);
    } else if (out.ends_with(".a")) {
        out.resize(out.size() - 2);
    }

    if (out.size() > 3 && out.starts_with("lib")) out.erase(0, 3);

    return out;
}

void build_library_table()
{
    g_libs.clear();
    g_libs.reserve(16);

    g_libs.push_back(RegisteredLib { "system.native", &yatsu_symtab_system_native });
    g_libs.push_back(
        RegisteredLib { "system.io.compression.native", &yatsu_symtab_compression_native }
    );
#if defined(YATSU_WRAP_DLFCN)
    g_libs.push_back(RegisteredLib { "c", &k_libc_table, k_system_libc_soname });
    g_libs.push_back(RegisteredLib { "msvcrt", &k_libc_table, k_system_libc_soname });
#else
    g_libs.push_back(RegisteredLib { "c", &k_libc_table });
    g_libs.push_back(RegisteredLib { "msvcrt", &k_libc_table });
#endif

    for (size_t i = 0; i < g_yatsu_plugin_count; ++i) {
        const yatsu_plugin_desc_t* p = g_yatsu_plugins[i];
        if (!p || !p->libs || p->lib_count == 0) continue;
        for (size_t j = 0; j < p->lib_count; ++j) {
            const yatsu_sym_lib_t& lib = p->libs[j];
            if (!lib.name || !lib.name[0] || !lib.table || !lib.table->syms ||
                lib.table->count == 0)
                continue;
            std::string key = normalize_lib_name(lib.name);
            if (!key.empty())
                g_libs.push_back(RegisteredLib { std::move(key), lib.table });
        }
    }
}

void ensure_registry_ready() noexcept
{
    pthread_once(&g_registry_once, build_library_table);
}

bool is_static_lib_handle(const void* handle) noexcept
{
    if (g_libs.empty()) return false;
    const auto p     = reinterpret_cast<uintptr_t>(handle);
    const auto begin = reinterpret_cast<uintptr_t>(g_libs.data());
    const auto end   = reinterpret_cast<uintptr_t>(g_libs.data() + g_libs.size());
    return p >= begin && p < end;
}

void* lookup_in_lib(const RegisteredLib& lib, const char* symbol) noexcept
{
    if (!lib.table || !lib.table->syms || lib.table->count == 0) return nullptr;
    const yatsu_sym_entry_t* begin = lib.table->syms;
    const yatsu_sym_entry_t* end   = begin + lib.table->count;
    const yatsu_sym_entry_t* it    = std::lower_bound(
        begin, end, symbol, [](const yatsu_sym_entry_t& entry, const char* key) {
            return std::strcmp(entry.name, key) < 0;
        }
    );
    return (it != end && std::strcmp(it->name, symbol) == 0) ? it->addr : nullptr;
}

#if defined(YATSU_WRAP_DLFCN)
void* lookup_dynamic_fallback(const RegisteredLib& first, const char* symbol) noexcept
{
    if (!first.fallback_soname || !first.fallback_soname[0]) return nullptr;

    pthread_mutex_lock(&g_dyn_fallback_mutex);
    if (first.dyn_tried) {
        void* h = first.dyn_handle;
        pthread_mutex_unlock(&g_dyn_fallback_mutex);
        return h ? __real_dlsym(h, symbol) : nullptr;
    }
    pthread_mutex_unlock(&g_dyn_fallback_mutex);

    void* opened = __real_dlopen(first.fallback_soname, RTLD_LAZY | RTLD_LOCAL);

    pthread_mutex_lock(&g_dyn_fallback_mutex);
    if (!first.dyn_tried) {
        first.dyn_handle = opened;
        first.dyn_tried  = true;
        opened           = nullptr;
    }
    void* h = first.dyn_handle;
    pthread_mutex_unlock(&g_dyn_fallback_mutex);

    if (opened) __real_dlclose(opened);
    return h ? __real_dlsym(h, symbol) : nullptr;
}
#endif

__thread const char* g_dl_error = nullptr;

void* resolve_dlopen(const char* name, int flags)
{
    ensure_registry_ready();
    if (!name || !name[0]) {
        g_dl_error = nullptr;
        return &g_global_handle;
    }

    const std::string key = normalize_lib_name(name);
    if (key.empty()) {
        g_dl_error = nullptr;
        return &g_global_handle;
    }

    for (auto& lib : g_libs) {
        if (key == lib.name) {
            g_dl_error = nullptr;
            return &lib;
        }
    }
#if defined(YATSU_WRAP_DLFCN)
    g_dl_error = nullptr;
    return __real_dlopen(name, flags);
#else
    (void)flags;
    g_dl_error = "library not found";
    return nullptr;
#endif
}

void* resolve_dlsym(void* handle, const char* symbol)
{
    ensure_registry_ready();
    if (!symbol || !symbol[0]) {
        g_dl_error = "invalid symbol name";
        return nullptr;
    }

    // RTLD_DEFAULT is NULL on both Linux glibc and libounce.
    if (!handle || handle == &g_global_handle) {
        for (const auto& lib : g_libs) {
            if (void* p = lookup_in_lib(lib, symbol)) {
                g_dl_error = nullptr;
                return p;
            }
        }
#if defined(YATSU_WRAP_DLFCN)
        g_dl_error = nullptr;
        return __real_dlsym(nullptr, symbol);
#else
        g_dl_error = "symbol not found";
        return nullptr;
#endif
    }

    if (is_static_lib_handle(handle)) {
        const auto* first = static_cast<const RegisteredLib*>(handle);
        if (void* p = lookup_in_lib(*first, symbol)) {
            g_dl_error = nullptr;
            return p;
        }
        const auto* end = g_libs.data() + g_libs.size();
        for (const auto* it = first + 1; it < end; ++it) {
            if (it->name == first->name) {
                if (void* p = lookup_in_lib(*it, symbol)) {
                    g_dl_error = nullptr;
                    return p;
                }
            }
        }
#if defined(YATSU_WRAP_DLFCN)
        if (void* p = lookup_dynamic_fallback(*first, symbol)) {
            g_dl_error = nullptr;
            return p;
        }
#endif
        g_dl_error = "symbol not found";
        return nullptr;
    }

#if defined(YATSU_WRAP_DLFCN)
    g_dl_error = nullptr;
    return __real_dlsym(handle, symbol);
#else
    g_dl_error = "invalid library handle";
    return nullptr;
#endif
}

int resolve_dlclose(void* handle)
{
    ensure_registry_ready();
    if (!handle || handle == &g_global_handle || is_static_lib_handle(handle)) {
        g_dl_error = nullptr;
        return 0;
    }
#if defined(YATSU_WRAP_DLFCN)
    g_dl_error = nullptr;
    return __real_dlclose(handle);
#else
    g_dl_error = "invalid library handle";
    return -1;
#endif
}

char* resolve_dlerror()
{
    if (g_dl_error) {
        const char* err = g_dl_error;
        g_dl_error      = nullptr;
        return const_cast<char*>(err);
    }
#if defined(YATSU_WRAP_DLFCN)
    return __real_dlerror();
#else
    return nullptr;
#endif
}

} // namespace

extern "C" {

int32_t yatsu_SystemNative_Socket_hook(
    int32_t addressFamily, int32_t socketType, int32_t protocolType,
    intptr_t* createdSocket
)
{
    pthread_once(&g_socket_once, init_bsd_sockets);
    return SystemNative_Socket(addressFamily, socketType, protocolType, createdSocket);
}

#if defined(YATSU_WRAP_DLFCN)
__attribute__((used)) void* __wrap_dlopen(const char* filename, int flags)
{
    return resolve_dlopen(filename, flags);
}

__attribute__((used)) void* __wrap_dlsym(void* handle, const char* symbol)
{
    return resolve_dlsym(handle, symbol);
}

__attribute__((used)) int __wrap_dlclose(void* handle) { return resolve_dlclose(handle); }

__attribute__((used)) char* __wrap_dlerror(void) { return resolve_dlerror(); }
#else
struct HorizDlInfo {
    const char* dli_fname;
    void* dli_fbase;
    const char* dli_sname;
    void* dli_saddr;
};

extern int __system_argc;
extern char** __system_argv;

void* dlopen(const char* filename, int flags) { return resolve_dlopen(filename, flags); }

void* dlsym(void* handle, const char* symbol) { return resolve_dlsym(handle, symbol); }

int dlclose(void* handle) { return resolve_dlclose(handle); }

char* dlerror(void) { return resolve_dlerror(); }

int dladdr(const void* addr, HorizDlInfo* info)
{
    (void)addr;
    if (!info) return 0;
    info->dli_fname =
        (__system_argc > 0 && __system_argv && __system_argv[0] && __system_argv[0][0])
            ? __system_argv[0]
            : "/application.nro";
    info->dli_fbase = nullptr;
    info->dli_sname = nullptr;
    info->dli_saddr = nullptr;
    return 1;
}
#endif

void yatsu_notify_display_handoff(void) { yatsu::registry::notify_display_handoff(); }

} // extern "C"

namespace yatsu::registry {

void init() { ensure_registry_ready(); }

void dispatch_init(const char* framework_dir, const char* app_dir)
{
    ensure_registry_ready();
    for (size_t i = 0; i < g_yatsu_plugin_count; ++i) {
        const yatsu_plugin_desc_t* p = g_yatsu_plugins[i];
        if (p && p->on_init) {
            yatsu_logf("yatsu: init plugin '%s'\n", p->name ? p->name : "(unnamed)");
            p->on_init(framework_dir, app_dir);
        }
    }
}

void notify_display_handoff() noexcept
{
    pthread_once(&g_handoff_once, run_display_handoff);
}

void dispatch_log_write(const char* data, size_t len) noexcept
{
    for (size_t i = 0; i < g_yatsu_plugin_count; ++i) {
        const yatsu_plugin_desc_t* p = g_yatsu_plugins[i];
        if (p && p->on_log_write) p->on_log_write(data, len);
    }
}

void dispatch_exit(int exit_code) noexcept
{
    bool expected = false;
    if (!g_exit_done.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return;

    for (size_t i = g_yatsu_plugin_count; i > 0; --i) {
        const yatsu_plugin_desc_t* p = g_yatsu_plugins[i - 1];
        if (p && p->on_exit) p->on_exit(exit_code);
    }
}

void dispatch_shutdown() noexcept
{
    bool expected = false;
    if (!g_shutdown_done.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel
        ))
        return;

    for (size_t i = g_yatsu_plugin_count; i > 0; --i) {
        const yatsu_plugin_desc_t* p = g_yatsu_plugins[i - 1];
        if (p && p->on_shutdown) {
            yatsu_logf("yatsu: shutdown plugin '%s'\n", p->name ? p->name : "(unnamed)");
            p->on_shutdown();
        }
    }
}

} // namespace yatsu::registry
