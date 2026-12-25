// Internal interfaces shared across yatsu::plugin::diag translation units.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void diag_lock(void);
void diag_unlock(void);
void diag_printf_locked(bool debug_echo, const char* fmt, ...)
    __attribute__((format(printf, 2, 3)));
void diag_flush_locked(void);
void diag_logf(bool debug_echo, const char* fmt, ...)
    __attribute__((format(printf, 2, 3)));
void diag_log_crash(const char* line, size_t len);

void nx_heap_profile_enable(void);
void nx_heap_profile_report(double wall);

void nxstat_start_monitor(
    bool emit_stats, bool emit_heap, int stats_interval_sec, int heap_interval_sec
);
void nxstat_stop_monitor(void);
