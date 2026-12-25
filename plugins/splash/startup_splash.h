// Native startup splash for Yatsu (Horizon OS).
//
// Displays loader artwork, log tail, and progress bar from host startup until
// a graphics plugin claims the default NWindow via yatsu_notify_display_handoff().
//
// Display ownership: nwindowGetDefault() allows one producer queue at a time.
// startup_splash_end() blocks until the splash thread completes
// framebufferClose(), before SDL_GPU/Vulkan creates its swapchain on the same
// NWindow. startup_splash_end() is idempotent and safe from any thread.
//
// Control protocol (exported under the "yatsu" P/Invoke library):
//   "#progress<done>;<total>;<label>"
//   "#finish<total>;<status>"
//   "#status<status>"
//   any other string -> appended via startup_splash_log()
//
// Artwork headers (startup_splash_bg.h / startup_splash_font.h) are generated
// by plugins/splash/tools/gen_splash_assets.py. Set [app] splash = false in yatsu.ini
// to disable the splash. All functions are no-ops while inactive.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Acquire the display and start rendering. flavor sets the default title/status
// ("Starting <flavor>..." / "Initializing <flavor>"); NULL defaults to "Yatsu".
bool startup_splash_begin(const char* flavor);

// Release the display, blocking until the splash thread closes its framebuffer.
void startup_splash_end(void);

// True between a successful startup_splash_begin() and startup_splash_end().
bool startup_splash_active(void);

// Append a plain stdout/stderr log line to the scrolling panel (thread-safe).
void startup_splash_log(const char* line);

// Handle a structured splash control message (#progress/#finish/#status) (thread-safe).
void startup_splash_message(const char* message);

// If the splash still owns the display at process exit, switch the background
// watermark to a circle check mark (exit_code == 0) or triangle exclamation
// mark (exit_code != 0), show an exit prompt in the status bar, and wait for button press
// (returns immediately when inactive or YATSU_SPLASH_NO_WAIT=1).
void startup_splash_present_exit(int exit_code);

#ifdef __cplusplus
}
#endif
