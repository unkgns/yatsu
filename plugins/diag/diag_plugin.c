// Diagnostic probe plugin: rotated [diag] log stream and stats/heap monitor lifecycle.
#include "diag_internal.h"
#include "yatsu/plugin.h"

#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <unistd.h>

static FILE* g_diag_file            = NULL;
static pthread_mutex_t g_diag_mutex = PTHREAD_MUTEX_INITIALIZER;

static bool is_none_str(const char* s)
{
    if (!s || !s[0]) return true;
    const char* ref = "none";
    for (size_t i = 0; i < 4; ++i) {
        if (tolower((unsigned char)s[i]) != ref[i]) return false;
    }
    return s[4] == '\0';
}

static void diag_log_open(void)
{
    const char* cfg = yatsu_config_get_str("diag", "file", "diag.log");
    if (is_none_str(cfg)) return;

    char path[512];
    const char* base = yatsu_base_dir();
    if (cfg[0] != '/' && strstr(cfg, ":/") == NULL && base && base[0])
        snprintf(path, sizeof(path), "%s/%s", base, cfg);
    else snprintf(path, sizeof(path), "%s", cfg);

    yatsu_log_rotate(path);

    pthread_mutex_lock(&g_diag_mutex);
    g_diag_file = fopen(path, "w");
    pthread_mutex_unlock(&g_diag_mutex);
}

static void diag_log_close(void)
{
    pthread_mutex_lock(&g_diag_mutex);
    if (g_diag_file) {
        fflush(g_diag_file);
        fsync(fileno(g_diag_file));
        fclose(g_diag_file);
        g_diag_file = NULL;
    }
    pthread_mutex_unlock(&g_diag_mutex);
}

void diag_lock(void) { pthread_mutex_lock(&g_diag_mutex); }

void diag_unlock(void) { pthread_mutex_unlock(&g_diag_mutex); }

void diag_printf_locked(bool debug_echo, const char* fmt, ...)
{
    if (!fmt) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n <= 0) return;

    size_t len = (size_t)n;
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;

    if (debug_echo || !g_diag_file) svcOutputDebugString(buf, len);
    if (g_diag_file) fwrite(buf, 1, len, g_diag_file);
}

void diag_flush_locked(void)
{
    if (g_diag_file) fflush(g_diag_file);
}

void diag_logf(bool debug_echo, const char* fmt, ...)
{
    if (!fmt) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    if (n <= 0) return;

    size_t len = (size_t)n;
    if (len >= sizeof(buf) - 1) len = sizeof(buf) - 2;
    if (buf[len - 1] != '\n') {
        buf[len++] = '\n';
        buf[len]   = '\0';
    }

    pthread_mutex_lock(&g_diag_mutex);
    if (debug_echo || !g_diag_file) svcOutputDebugString(buf, len);
    if (g_diag_file) {
        fwrite(buf, 1, len, g_diag_file);
        fflush(g_diag_file);
    }
    pthread_mutex_unlock(&g_diag_mutex);
}

void diag_log_crash(const char* line, size_t len)
{
    if (!line || len == 0) return;
    svcOutputDebugString(line, len);
    if (pthread_mutex_trylock(&g_diag_mutex) == 0) {
        if (g_diag_file) {
            fwrite(line, 1, len, g_diag_file);
            fflush(g_diag_file);
        }
        pthread_mutex_unlock(&g_diag_mutex);
    }
}

static void diag_on_init(const char* framework_dir, const char* app_dir)
{
    (void)framework_dir;
    (void)app_dir;

    diag_log_open();

    bool stats        = yatsu_config_get_bool("diag", "stats", true);
    bool heap_profile = yatsu_config_get_bool("diag", "heap_profile", false);

    int interval = yatsu_config_get_int("diag", "interval", 5);
    if (interval < 1) interval = 1;
    int stats_interval = yatsu_config_get_int("diag", "stats_interval", interval);
    if (stats_interval < 1) stats_interval = 1;
    int heap_interval = yatsu_config_get_int("diag", "heap_interval", interval);
    if (heap_interval < 1) heap_interval = 1;

    if (heap_profile) nx_heap_profile_enable();
    if (stats || heap_profile)
        nxstat_start_monitor(stats, heap_profile, stats_interval, heap_interval);
}

static void diag_on_exit(int exit_code)
{
    (void)exit_code;
    nxstat_stop_monitor();
}

static void diag_on_shutdown(void)
{
    nxstat_stop_monitor();
    diag_log_close();
}

const yatsu_plugin_desc_t yatsu_plugin_diag_desc = {
    .name        = "diag",
    .on_init     = diag_on_init,
    .on_exit     = diag_on_exit,
    .on_shutdown = diag_on_shutdown,
};
