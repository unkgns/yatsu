// FNA3D (SDL_GPU) plugin: selects Vulkan driver and defers the early
// FNA3D_PrepareWindowAttributes() GPU probe until display handoff inside
// FNA3D_CreateDevice().
//
// FNA calls FNA3D_PrepareWindowAttributes() during Game..ctor() (before mods
// load) and FNA3D_CreateDevice() only when graphics initialization begins.
// On Horizon OS, SDLGPUDriver (SDL_GPU over Vulkan) is the sole compiled FNA3D
// backend and sets zero SDL_WindowFlags, while on Switch 2 (ounce) the startup
// splash Framebuffer holds the process's exclusive GSV root / nvservices
// session until yatsu_notify_display_handoff() closes it. Deferring the probe
// keeps the splash alive across mod loading and runs PrepareWindowAttributes
// once the display and GSV root are released.
#include "yatsu/plugin.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

extern uint32_t FNA3D_PrepareWindowAttributes(void);
extern void* FNA3D_CreateDevice(void* presentationParameters, uint8_t debugMode);
YATSU_DECLARE_SYMTAB(fna3d);

static atomic_bool g_handed_off;
static atomic_bool g_prepare_deferred;

uint32_t yatsu_FNA3D_PrepareWindowAttributes_hook(void)
{
    if (!atomic_load_explicit(&g_handed_off, memory_order_acquire)) {
        atomic_store_explicit(&g_prepare_deferred, true, memory_order_release);
        return 0;
    }
    atomic_store_explicit(&g_prepare_deferred, false, memory_order_release);
    return FNA3D_PrepareWindowAttributes();
}

void* yatsu_FNA3D_CreateDevice_hook(void* presentationParameters, uint8_t debugMode)
{
    yatsu_notify_display_handoff();
    atomic_store_explicit(&g_handed_off, true, memory_order_release);
    if (atomic_exchange_explicit(&g_prepare_deferred, false, memory_order_acq_rel))
        (void)FNA3D_PrepareWindowAttributes();
    return FNA3D_CreateDevice(presentationParameters, debugMode);
}

static void fna3d_on_init(const char* framework_dir, const char* app_dir)
{
    (void)framework_dir;
    (void)app_dir;
    setenv("FNA3D_FORCE_DRIVER", "Vulkan", 0);
}

static const yatsu_sym_lib_t k_fna3d_lib = YATSU_SYM_LIB("fna3d", fna3d);

const yatsu_plugin_desc_t yatsu_plugin_fna3d_desc = {
    .name      = "fna3d",
    .on_init   = fna3d_on_init,
    .libs      = &k_fna3d_lib,
    .lib_count = 1,
};
