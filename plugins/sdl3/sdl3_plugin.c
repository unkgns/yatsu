// SDL3 plugin: configures default GPU/logging environment and exports the "sdl3" symbol table.
#include "yatsu/plugin.h"

#include <SDL3/SDL.h>
#include <stdlib.h>

YATSU_DECLARE_SYMTAB(sdl3);

static void
sdl3_log_cb(void* userdata, int category, SDL_LogPriority priority, const char* message)
{
    (void)userdata;
    yatsu_logf("SDL3[%d/%d]: %s\n", category, (int)priority, message ? message : "");
}

static void sdl3_on_init(const char* framework_dir, const char* app_dir)
{
    (void)framework_dir;
    (void)app_dir;
    setenv("SDL_GPU_DRIVER", "vulkan", 0);
    setenv("SDL_LOGGING", "gpu=info,video=warn,system=warn", 0);
    if (yatsu_config_verbose()) {
        setenv("SDL_GPU_MEMORY_STATS", "1", 0);
    }
    SDL_SetLogOutputFunction(sdl3_log_cb, NULL);
}

static const yatsu_sym_lib_t k_sdl3_lib = YATSU_SYM_LIB("sdl3", sdl3);

const yatsu_plugin_desc_t yatsu_plugin_sdl3_desc = {
    .name      = "sdl3",
    .on_init   = sdl3_on_init,
    .libs      = &k_sdl3_lib,
    .lib_count = 1,
};
