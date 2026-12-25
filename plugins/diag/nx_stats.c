// Periodic runtime stats monitor (pread, heap, openfail, FDs, per-core CPU,
// and optional heap_profile attribution) writing to the dedicated diag log.
#include "diag_internal.h"

#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <switch.h>
#include <time.h>

volatile uint64_t nxstat_pread_count, nxstat_pread_ticks, nxstat_pread_bytes;

// Failed-open and file-descriptor counters (io_probe.c).
extern uint64_t nx_open_call_count(void);
extern uint64_t nx_open_fail_count(void);
extern uint64_t nx_fd_live(void);
extern uint64_t nx_fd_peak(void);
extern void nx_probe_report_base(void);

static uint64_t g_freq;

uint64_t nxstat_ticks(void)
{
    // Horizon exposes the physical counter (CNTPCT_EL0), not the virtual
    // counter (CNTVCT_EL0). Reading CNTVCT causes a Data Abort on hardware.
    return armGetSystemTick();
}

uint64_t nxstat_ticks_per_sec(void)
{
    if (!g_freq) g_freq = armGetSystemTickFreq();
    return g_freq;
}

extern bool
minipal_horiz_get_code_arena_info(size_t* reserved, size_t* backed, size_t* chunks)
    __attribute__((weak));
extern size_t minipal_horiz_get_code_arena_used(void) __attribute__((weak));

static pthread_t g_monitor_thread;
static atomic_int g_monitor_running;
static atomic_int g_monitor_stop;
static bool g_emit_stats;
static bool g_emit_heap;
static int g_stats_slices = 50; // 5 s at 100 ms per slice
static int g_heap_slices  = 50; // 5 s at 100 ms per slice

// Per-core load (up to 4 cores on Switch 1, 8 on Switch 2).
// svcGetInfo(InfoType_IdleTickCount) queries the calling core, so the monitor
// temporarily migrates onto each core permitted by InfoType_CoreMask and
// restores its original affinity afterward.
#define NXCPU_CORES 8
static uint64_t g_proc_core_mask;
static uint64_t g_idle_prev[NXCPU_CORES];
static uint64_t g_idle_tick_prev[NXCPU_CORES];

static int read_idle_on_core_(int core, uint64_t* idle)
{
    if (R_FAILED(svcSetThreadCoreMask(CUR_THREAD_HANDLE, core, 1ull << core))) return 0;
    return R_SUCCEEDED(
        svcGetInfo(idle, InfoType_IdleTickCount, INVALID_HANDLE, (u64)core)
    );
}

static void report_cpu_masks_locked_(void)
{
    u64 prio_mask = 0;
    s32 ideal     = 0;
    u64 affinity  = 0;
    svcGetInfo(&g_proc_core_mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0);
    svcGetInfo(&prio_mask, InfoType_PriorityMask, CUR_PROCESS_HANDLE, 0);
    svcGetThreadCoreMask(&ideal, &affinity, CUR_THREAD_HANDLE);
    diag_printf_locked(
        false,
        "nxcpu: process core_mask=0x%llx priority_mask=0x%016llx "
        "applet_type=%d hos=%u.%u.%u"
        " monitor_thread ideal=%d affinity=0x%llx\n",
        (unsigned long long)g_proc_core_mask, (unsigned long long)prio_mask,
        (int)appletGetAppletType(), HOSVER_MAJOR(hosversionGet()),
        HOSVER_MINOR(hosversionGet()), HOSVER_MICRO(hosversionGet()), (int)ideal,
        (unsigned long long)affinity
    );
}

static void report_cpu_load_locked_(double wall)
{
    s32 ideal    = 0;
    u64 affinity = 0;
    char line[256];
    int n;
    if (R_FAILED(svcGetThreadCoreMask(&ideal, &affinity, CUR_THREAD_HANDLE))) return;
    n = snprintf(line, sizeof(line), "nxcpu t=%.0fs:", wall);
    for (int core = 0; core < NXCPU_CORES; core++) {
        uint64_t idle = 0;
        uint64_t now;
        if ((size_t)n >= sizeof(line)) break;
        if (!(g_proc_core_mask & (1ull << core)) || !read_idle_on_core_(core, &idle)) {
            n += snprintf(line + n, sizeof(line) - (size_t)n, " core%d=n/a", core);
            continue;
        }
        now = nxstat_ticks();
        if (g_idle_tick_prev[core] && now > g_idle_tick_prev[core]) {
            double idle_share = (double)(idle - g_idle_prev[core]) /
                                (double)(now - g_idle_tick_prev[core]);
            n += snprintf(
                line + n, sizeof(line) - (size_t)n, " core%d=%.0f%%busy", core,
                100.0 * (1.0 - idle_share)
            );
        } else n += snprintf(line + n, sizeof(line) - (size_t)n, " core%d=?", core);
        g_idle_prev[core]      = idle;
        g_idle_tick_prev[core] = now;
    }
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, ideal, affinity);
    diag_printf_locked(false, "%s\n", line);
}

static void emit_stats_locked_(double wall)
{
    size_t heap_total    = heapGetTotalSize();
    size_t heap_free     = heapGetFreeSize();
    size_t heap_live     = heap_total > heap_free ? heap_total - heap_free : 0;
    size_t code_reserved = 0, code_backed = 0, code_chunks = 0, code_used = 0;
    if (minipal_horiz_get_code_arena_info)
        minipal_horiz_get_code_arena_info(&code_reserved, &code_backed, &code_chunks);
    if (minipal_horiz_get_code_arena_used)
        code_used = minipal_horiz_get_code_arena_used();
    diag_printf_locked(
        false,
        "nxstat t=%.0fs: pread=%lluc/%.1fs/%.1fMB"
        " openfail=%llu/%llu fds=%llu/%llu"
        " alloc=mimalloc live=%.1fMB free=%.1fMB total=%.1fMB"
        " code_used=%.1fMB code_arena=%.1f/%.1fMB code_chunks=%zu\n",
        wall,
        (unsigned long long)__atomic_load_n(&nxstat_pread_count, __ATOMIC_RELAXED),
        (double)__atomic_load_n(&nxstat_pread_ticks, __ATOMIC_RELAXED) /
            nxstat_ticks_per_sec(),
        (double)__atomic_load_n(&nxstat_pread_bytes, __ATOMIC_RELAXED) / 1048576.0,
        (unsigned long long)nx_open_fail_count(),
        (unsigned long long)nx_open_call_count(),
        (unsigned long long)nx_fd_live(),
        (unsigned long long)nx_fd_peak(),
        (double)heap_live / 1048576.0,
        (double)heap_free / 1048576.0,
        (double)heap_total / 1048576.0,
        (double)code_used / 1048576.0,
        (double)code_backed / 1048576.0,
        (double)code_reserved / 1048576.0,
        code_chunks
    );
    report_cpu_load_locked_(wall);
}

static void emit_heap_locked_(double wall) { nx_heap_profile_report(wall); }

static void* monitor_main(void* unused)
{
    (void)unused;
    uint64_t t_start = nxstat_ticks();

    // Wrapper addresses so openfail `ra=` values can be mapped to ELF offsets.
    nx_probe_report_base();

    diag_lock();
    report_cpu_masks_locked_();
    if (g_emit_stats) {
        diag_printf_locked(false, "nxstat t=0s: pread=0c/0.0s/0.0MB\n");
        report_cpu_load_locked_(0.0);
    }
    diag_flush_locked();
    diag_unlock();

    // Poll in 100 ms slices so shutdown can join promptly.
    int since_stats = 0;
    int since_heap  = 0;
    while (!atomic_load(&g_monitor_stop)) {
        struct timespec ts = { 0, 100 * 1000 * 1000 };
        nanosleep(&ts, NULL);
        if (atomic_load(&g_monitor_stop)) break;

        bool fire_stats = g_emit_stats && (++since_stats >= g_stats_slices);
        bool fire_heap  = g_emit_heap && (++since_heap >= g_heap_slices);
        if (!fire_stats && !fire_heap) continue;

        double wall = (double)(nxstat_ticks() - t_start) / nxstat_ticks_per_sec();
        diag_lock();
        if (fire_stats) {
            since_stats = 0;
            emit_stats_locked_(wall);
        }
        if (fire_heap) {
            since_heap = 0;
            emit_heap_locked_(wall);
        }
        diag_flush_locked();
        diag_unlock();
    }

    // Emit one final snapshot on shutdown so short runs still capture stats/heap profile.
    double wall = (double)(nxstat_ticks() - t_start) / nxstat_ticks_per_sec();
    diag_lock();
    if (g_emit_stats) emit_stats_locked_(wall);
    if (g_emit_heap) emit_heap_locked_(wall);
    diag_flush_locked();
    diag_unlock();
    return NULL;
}

void nxstat_start_monitor(
    bool emit_stats, bool emit_heap, int stats_interval_sec, int heap_interval_sec
)
{
    if (atomic_load(&g_monitor_running)) return;
    g_emit_stats   = emit_stats;
    g_emit_heap    = emit_heap;
    g_stats_slices = (stats_interval_sec > 0 ? stats_interval_sec : 5) * 10;
    g_heap_slices  = (heap_interval_sec > 0 ? heap_interval_sec : 5) * 10;
    atomic_store(&g_monitor_stop, 0);
    int rc = pthread_create(&g_monitor_thread, NULL, monitor_main, NULL);
    if (rc == 0) atomic_store(&g_monitor_running, 1);
    else diag_logf(true, "nxstat: pthread_create failed: %d\n", rc);
}

void nxstat_stop_monitor(void)
{
    if (!atomic_exchange(&g_monitor_running, 0)) return;
    atomic_store(&g_monitor_stop, 1);
    pthread_join(g_monitor_thread, NULL);
}
