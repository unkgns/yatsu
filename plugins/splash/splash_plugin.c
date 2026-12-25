// Native startup splash plugin: acquires NWindow before CoreCLR boots, feeds
// host stdout/stderr via startup_splash_log(), exports startup_splash_message()
// under "yatsu", and hands off the display on yatsu_notify_display_handoff().
#include "startup_splash.h"
#include "yatsu/plugin.h"

#include <pthread.h>
#include <stdint.h>

static pthread_mutex_t g_line_mutex = PTHREAD_MUTEX_INITIALIZER;
static char g_line_buf[512];
static size_t g_line_len;

static void splash_on_init(const char* framework_dir, const char* app_dir)
{
    (void)framework_dir;
    (void)app_dir;
    if (yatsu_config_get_bool("app", "splash", true))
        startup_splash_begin(yatsu_config_get_str("app", "title", "Yatsu"));
}

static void splash_on_display_handoff(void) { startup_splash_end(); }

static void splash_on_log_write(const char* data, size_t len)
{
    if (!startup_splash_active()) return;

    pthread_mutex_lock(&g_line_mutex);
    for (size_t i = 0; i < len; i++) {
        if (data[i] == '\n' || g_line_len == sizeof(g_line_buf) - 1) {
            g_line_buf[g_line_len] = '\0';
            startup_splash_log(g_line_buf);
            g_line_len = 0;
        }
        if (data[i] != '\n' && data[i] != '\r') g_line_buf[g_line_len++] = data[i];
    }
    pthread_mutex_unlock(&g_line_mutex);
}

static void splash_on_exit(int exit_code)
{
    if (!startup_splash_active()) return;

    pthread_mutex_lock(&g_line_mutex);
    if (g_line_len > 0) {
        g_line_buf[g_line_len] = '\0';
        startup_splash_log(g_line_buf);
        g_line_len = 0;
    }
    pthread_mutex_unlock(&g_line_mutex);

    startup_splash_present_exit(exit_code);
}

static void splash_on_shutdown(void) { startup_splash_end(); }

static const yatsu_sym_entry_t k_splash_yatsu_syms[] = {
    { "startup_splash_message", (void*)(uintptr_t)&startup_splash_message },
};

static const yatsu_sym_table_t k_splash_yatsu_table = {
    .syms  = k_splash_yatsu_syms,
    .count = sizeof(k_splash_yatsu_syms) / sizeof(k_splash_yatsu_syms[0]),
};

static const yatsu_sym_lib_t k_splash_yatsu_lib = {
    .name  = "yatsu",
    .table = &k_splash_yatsu_table,
};

const yatsu_plugin_desc_t yatsu_plugin_splash_desc = {
    .name               = "splash",
    .on_init            = splash_on_init,
    .on_display_handoff = splash_on_display_handoff,
    .on_log_write       = splash_on_log_write,
    .on_exit            = splash_on_exit,
    .on_shutdown        = splash_on_shutdown,
    .libs               = &k_splash_yatsu_lib,
    .lib_count          = 1,
};
