// fauxmod audio plugin: registers FMOD Core/Studio symbol tables and
// shuts down WAMR during host exit.
#include "yatsu/plugin.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

extern void fauxmod_stop(void);

YATSU_DECLARE_SYMTAB(fmod);
YATSU_DECLARE_SYMTAB(fmodstudio);

#ifndef YATSU_FAUXMOD_DEFAULT_MODULE
#define YATSU_FAUXMOD_DEFAULT_MODULE "fmod203st.faux.aot"
#endif

static void fauxmod_on_init(const char* framework_dir, const char* app_dir)
{
    (void)app_dir;
    const char* base_dir = yatsu_base_dir();
    const char* cur      = getenv("FAUXMOD_MODULE");
    char path[512];

    if (cur && cur[0]) {
        if (cur[0] != '/' && strstr(cur, ":/") == NULL && base_dir && base_dir[0]) {
            snprintf(path, sizeof(path), "%s/%s", base_dir, cur);
            setenv("FAUXMOD_MODULE", path, 1);
        }
        return;
    }

    if (base_dir && base_dir[0]) {
        snprintf(path, sizeof(path), "%s/%s", base_dir, YATSU_FAUXMOD_DEFAULT_MODULE);
        if (access(path, R_OK) == 0) {
            setenv("FAUXMOD_MODULE", path, 0);
            return;
        }
    }
    if (framework_dir && framework_dir[0]) {
        snprintf(
            path, sizeof(path), "%s/%s", framework_dir, YATSU_FAUXMOD_DEFAULT_MODULE
        );
        setenv("FAUXMOD_MODULE", path, 0);
    }
}

static void fauxmod_on_shutdown(void) { fauxmod_stop(); }

static const yatsu_sym_lib_t k_fauxmod_libs[] = {
    YATSU_SYM_LIB("fmod", fmod),
    YATSU_SYM_LIB("fmodstudio", fmodstudio),
};

const yatsu_plugin_desc_t yatsu_plugin_fauxmod_desc = {
    .name        = "fauxmod",
    .on_init     = fauxmod_on_init,
    .on_shutdown = fauxmod_on_shutdown,
    .libs        = k_fauxmod_libs,
    .lib_count   = sizeof(k_fauxmod_libs) / sizeof(k_fauxmod_libs[0]),
};
