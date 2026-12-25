// Optional host thread core placement via -Wl,--wrap=pthread_create.
#include "host_internal.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <pthread.h>
#include <switch.h>

extern "C" int __real_pthread_create(
    pthread_t* thread, const pthread_attr_t* attr, void* (*start)(void*), void* arg
);

namespace {

struct PinTrampolineArg {
    void* (*start)(void*);
    void* arg;
    u64 mask;
};

pthread_once_t g_proc_mask_once = PTHREAD_ONCE_INIT;
u64 g_proc_core_mask            = 0x7;
std::atomic<u64> g_effective_mask { 0 };
std::atomic<bool> g_restrict_active { false };
std::atomic<unsigned> g_pinned_count { 0 };

void query_proc_core_mask()
{
    u64 mask = 0;
    if (R_SUCCEEDED(svcGetInfo(&mask, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) &&
        mask != 0)
        g_proc_core_mask = mask;
    else g_proc_core_mask = 0x7;
}

u64 proc_core_mask() noexcept
{
    pthread_once(&g_proc_mask_once, query_proc_core_mask);
    return g_proc_core_mask;
}

void* pin_trampoline(void* p)
{
    auto* ctx              = static_cast<PinTrampolineArg*>(p);
    PinTrampolineArg local = *ctx;
    std::free(ctx);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, local.mask);
    return local.start(local.arg);
}

} // namespace

namespace yatsu::thread_pin {

void configure(uint64_t requested_mask) noexcept
{
    const u64 pmask = proc_core_mask();
    u64 effective   = pmask;
    if (requested_mask != 0) {
        const u64 masked = static_cast<u64>(requested_mask) & pmask;
        if (masked != 0) effective = masked;
    }

    g_effective_mask.store(effective, std::memory_order_release);
    const bool restrict_threads = (effective != pmask);
    g_restrict_active.store(restrict_threads, std::memory_order_release);

    if (restrict_threads) {
        svcSetThreadCoreMask(CUR_THREAD_HANDLE, -1, effective);
        yatsu_logf(
            "yatsu: restricting threads to core_mask=0x%llx (proc_mask=0x%llx)\n",
            static_cast<unsigned long long>(effective),
            static_cast<unsigned long long>(pmask)
        );
    }
}

} // namespace yatsu::thread_pin

extern "C" __attribute__((used)) int __wrap_pthread_create(
    pthread_t* thread, const pthread_attr_t* attr, void* (*start)(void*), void* arg
)
{
    if (!g_restrict_active.load(std::memory_order_acquire))
        return __real_pthread_create(thread, attr, start, arg);

    const u64 mask = g_effective_mask.load(std::memory_order_acquire);
    auto* ctx = static_cast<PinTrampolineArg*>(std::malloc(sizeof(PinTrampolineArg)));
    if (!ctx) return __real_pthread_create(thread, attr, start, arg);

    ctx->start = start;
    ctx->arg   = arg;
    ctx->mask  = mask;

    const int rc = __real_pthread_create(thread, attr, pin_trampoline, ctx);
    if (rc != 0) {
        std::free(ctx);
        return rc;
    }

    const unsigned n = g_pinned_count.fetch_add(1, std::memory_order_relaxed) + 1;
    if (n <= 4 || (n & (n - 1)) == 0) {
        yatsu_logf(
            "yatsu: thread #%u pinned mask=0x%llx (start=%p)\n", n,
            static_cast<unsigned long long>(mask),
            reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(start))
        );
    }
    return 0;
}
