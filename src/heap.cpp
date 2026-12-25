// Hand Horizon's full heap to libnx/libounce's mimalloc allocator during crt0.
// If available heap is below the minimum managed + native headroom budget
// (e.g. Applet Mode), main() displays a Title Takeover notice and exits cleanly.
#include "host_internal.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <switch.h>

#if __has_include(<switch/memory/heap.h>) || __has_include(<switch2/memory/heap.h>)
#define YATSU_HAVE_HEAP_STATS 1
#else
#define YATSU_HAVE_HEAP_STATS 0
#endif

#ifndef MIN_MANAGED_MB
#define MIN_MANAGED_MB 256
#endif

#ifndef HEADROOM_MB
#define HEADROOM_MB 128
#endif

namespace {

constexpr size_t kMinManagedBytes   = static_cast<size_t>(MIN_MANAGED_MB) << 20;
constexpr size_t kMinHeadroomBytes  = static_cast<size_t>(HEADROOM_MB) << 20;
constexpr size_t kRequiredHeapBytes = kMinManagedBytes + kMinHeadroomBytes;

uintptr_t g_libnx_heap_start = 0;
uintptr_t g_libnx_heap_end   = 0;
size_t g_detected_heap_bytes = 0;

} // namespace

extern "C" {

void __libnx_initheap(void)
{
    void* addr  = nullptr;
    size_t size = 0;
    extern size_t __nx_heap_size;

    if (envHasHeapOverride()) {
        addr = envGetHeapOverrideAddr();
        size = envGetHeapOverrideSize();
    } else {
        if (__nx_heap_size == 0) {
            u64 mem_available = 0;
            u64 mem_used      = 0;
            svcGetInfo(&mem_available, InfoType_TotalMemorySize, CUR_PROCESS_HANDLE, 0);
            svcGetInfo(&mem_used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
            if (mem_available > mem_used + 0x200000)
                size = static_cast<size_t>(
                    (mem_available - mem_used - 0x200000) & ~u64(0x1FFFFF)
                );
            if (size == 0) size = 0x2000000u * 16u;
        } else {
            size = __nx_heap_size;
        }

        Result rc = svcSetHeapSize(&addr, size);
        if (R_FAILED(rc))
            diagAbortWithResult(MAKERESULT(Module_Libnx, LibnxError_HeapAllocFailed));
    }

    g_detected_heap_bytes = size;
    g_libnx_heap_start    = reinterpret_cast<uintptr_t>(addr);
    g_libnx_heap_end      = g_libnx_heap_start + size;

    extern char* fake_heap_start;
    extern char* fake_heap_end;
    fake_heap_start = reinterpret_cast<char*>(g_libnx_heap_start);
    fake_heap_end   = reinterpret_cast<char*>(g_libnx_heap_end);
}

} // extern "C"

namespace yatsu::heap {

bool check_budget() noexcept { return g_detected_heap_bytes >= kRequiredHeapBytes; }

size_t detected_bytes() noexcept { return g_detected_heap_bytes; }

size_t required_bytes() noexcept { return kRequiredHeapBytes; }

void dump() noexcept
{
    const size_t heap_mib =
        static_cast<size_t>(g_libnx_heap_end - g_libnx_heap_start) / (1024 * 1024);
#if YATSU_HAVE_HEAP_STATS
    const size_t total   = heapGetTotalSize();
    const size_t free_sz = heapGetFreeSize();
    const size_t live    = total > free_sz ? total - free_sz : 0;

    yatsu_logf(
        "yatsu: heap mimalloc=%p-%p (%zu MiB, live=%.1f MiB free=%.1f MiB)\n",
        reinterpret_cast<void*>(g_libnx_heap_start),
        reinterpret_cast<void*>(g_libnx_heap_end),
        heap_mib,
        static_cast<double>(live) / 1048576.0,
        static_cast<double>(free_sz) / 1048576.0
    );
#else
    yatsu_logf(
        "yatsu: heap=%p-%p (%zu MiB)\n",
        reinterpret_cast<void*>(g_libnx_heap_start),
        reinterpret_cast<void*>(g_libnx_heap_end),
        heap_mib
    );
#endif
}

void show_title_takeover_notice() noexcept
{
    yatsu_notify_display_handoff();

    consoleInit(nullptr);
    std::printf("\n");
    std::printf("  ==============================================================\n");
    std::printf("                  YATSU — INSUFFICIENT MEMORY\n");
    std::printf("  ==============================================================\n\n");
    std::printf("  Available heap : %zu MiB\n", g_detected_heap_bytes / (1024 * 1024));
    std::printf(
        "  Required heap  : %zu MiB (%u MiB managed + %u MiB headroom)\n\n",
        kRequiredHeapBytes / (1024 * 1024),
        static_cast<unsigned>(MIN_MANAGED_MB),
        static_cast<unsigned>(HEADROOM_MB)
    );
    std::printf("  Applet Mode does not provide enough memory to run .NET 10.\n\n");
    std::printf("  Please launch Homebrew Menu using Title Takeover:\n");
    std::printf("    Hold [R] while opening any installed game on the HOME Menu,\n");
    std::printf("    then launch Yatsu again.\n\n");
    std::printf("  Press [+] or [B] to exit (auto-exit in 15 seconds)...\n");
    consoleUpdate(nullptr);

    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    PadState pad;
    padInitializeDefault(&pad);

    constexpr int kMaxFrames = 15 * 60;
    for (int frame = 0; frame < kMaxFrames && appletMainLoop(); ++frame) {
        padUpdate(&pad);
        const u64 kdown = padGetButtonsDown(&pad);
        if (kdown & (HidNpadButton_Plus | HidNpadButton_B)) break;
        consoleUpdate(nullptr);
    }

    consoleExit(nullptr);
}

} // namespace yatsu::heap
