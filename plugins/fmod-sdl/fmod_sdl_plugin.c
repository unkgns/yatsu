// FMOD_SDL audio output plugin: exposes FMOD_SDL_Register() under "fmod_sdl".
#include "yatsu/plugin.h"

#include <stdint.h>

extern void FMOD_SDL_Register(void* system);

static const yatsu_sym_entry_t k_fmod_sdl_syms[] = {
    { "FMOD_SDL_Register", (void*)(uintptr_t)&FMOD_SDL_Register },
};

static const yatsu_sym_table_t k_fmod_sdl_table = {
    .syms  = k_fmod_sdl_syms,
    .count = sizeof(k_fmod_sdl_syms) / sizeof(k_fmod_sdl_syms[0]),
};

static const yatsu_sym_lib_t k_fmod_sdl_lib = {
    .name  = "fmod_sdl",
    .table = &k_fmod_sdl_table,
};

const yatsu_plugin_desc_t yatsu_plugin_fmod_sdl_desc = {
    .name      = "fmod-sdl",
    .libs      = &k_fmod_sdl_lib,
    .lib_count = 1,
};
