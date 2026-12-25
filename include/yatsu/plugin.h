// Public build-time plugin descriptor and host service ABI for Yatsu.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct yatsu_sym_entry {
    const char* name;
    void* addr;
} yatsu_sym_entry_t;

typedef struct yatsu_sym_table {
    const yatsu_sym_entry_t* syms; // sorted symbol table
    size_t count;
} yatsu_sym_table_t;

typedef struct yatsu_sym_lib {
    const char* name;
    const yatsu_sym_table_t* table;
} yatsu_sym_lib_t;

#define YATSU_DECLARE_SYMTAB(id) extern const yatsu_sym_table_t yatsu_symtab_##id

#define YATSU_SYM_LIB(lib_name, id) { .name = (lib_name), .table = &yatsu_symtab_##id }

#define YATSU_DEFINE_SYMTAB_PLUGIN(desc_sym, plg_name, lib_name, id)           \
    YATSU_DECLARE_SYMTAB(id);                                                  \
    static const yatsu_sym_lib_t k_##id##_lib = YATSU_SYM_LIB((lib_name), id); \
    const yatsu_plugin_desc_t desc_sym        = {                              \
               .name      = (plg_name),                                        \
               .libs      = &k_##id##_lib,                                     \
               .lib_count = 1,                                                 \
    }

typedef struct yatsu_plugin_desc {
    const char* name;
    // Called in main() after yatsu.ini, logging, and env overrides are applied,
    // right before ICU/CoreCLR initialize. Invoked in ascending priority order.
    void (*on_init)(const char* framework_dir, const char* app_dir);
    // Called right before a graphics plugin claims the Horizon NWindow,
    // and idempotently during process shutdown.
    void (*on_display_handoff)(void);
    // Called when stdout/stderr/yatsu_log* emits text (outside host log mutex).
    void (*on_log_write)(const char* data, size_t len);
    // Called once on process termination with the exit code before display
    // handoff and plugin shutdown.
    void (*on_exit)(int exit_code);
    // Called once during process shutdown in reverse priority order.
    void (*on_shutdown)(void);
    const yatsu_sym_lib_t* libs;
    size_t lib_count;
} yatsu_plugin_desc_t;

// Fires plugin on_display_handoff hooks once before claiming the display.
void yatsu_notify_display_handoff(void);

// Stdout/host logging helpers (always mirror to svcOutputDebugString, plus
// stdout log file and plugin log hooks once logging is initialized).
void yatsu_logf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Stderr logging helpers (always mirror to svcOutputDebugString, plus
// stderr log file and plugin log hooks once logging is initialized).
void yatsu_errf(const char* fmt, ...) __attribute__((format(printf, 1, 2)));

// Rotate an existing log file at `path` into `<dirname(path)>/logs/`
// using `<stem>_YYYYMMDD_HHMMSS[_N]<ext>` naming, removing 0-byte leftovers
// and pruning rotated history beyond `[log] keep`.
void yatsu_log_rotate(const char* path);

// Layered yatsu.ini configuration query API for plugins (valid in on_init and later).
// Pointers returned by yatsu_config_get_str remain valid for the process lifetime.
const char*
yatsu_config_get_str(const char* section, const char* key, const char* fallback);
bool yatsu_config_get_bool(const char* section, const char* key, bool fallback);
int yatsu_config_get_int(const char* section, const char* key, int fallback);
bool yatsu_config_verbose(void);
const char* yatsu_base_dir(void);

#ifdef __cplusplus
}
#endif
