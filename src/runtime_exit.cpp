// Process shutdown and applet exit handling for Horizon OS.
#include "horiz_host.h"
#include "host_internal.hpp"

#include <atomic>
#include <cstdio>
#include <switch.h>

extern "C" {
extern u32 __nx_applet_exit_mode;
extern u32 __nx_applet_type;
}

namespace {

const char* g_title = "Yatsu";
std::atomic<bool> g_terminating { false };

void send_applet_exit_request() noexcept
{
    if (static_cast<int>(__nx_applet_type) == AppletType_None) return;

    if (static_cast<int>(__nx_applet_type) == AppletType_LibraryApplet) {
        Service* s = appletGetServiceSession_LibraryAppletSelfAccessor();
        if (s && serviceIsActive(s)) {
            const Result rc = serviceDispatch(s, 10);
            yatsu_logf("yatsu: exit LibraryAppletSelfAccessor cmd 10 rc=0x%x\n", rc);
        }
        return;
    }

    Service* s = appletGetServiceSession_SelfController();
    if (s && serviceIsActive(s)) {
        const Result rc = serviceDispatch(s, 0);
        yatsu_logf(
            "yatsu: exit SelfController cmd 0 (applet_type=%d) rc=0x%x\n",
            static_cast<int>(__nx_applet_type), rc
        );
    }
}

} // namespace

namespace yatsu::exit_handler {

void init(const char* title) noexcept
{
    if (title && title[0]) g_title = title;

    yatsu_logf(
        "yatsu: exit init title=%s nso=%d applet_type=%d exit_mode=%u "
        "loader_ret=%p\n",
        g_title, static_cast<int>(envIsNso()), static_cast<int>(__nx_applet_type),
        __nx_applet_exit_mode,
        reinterpret_cast<const void*>(reinterpret_cast<uintptr_t>(envGetExitFuncPtr()))
    );
}

[[noreturn]] void terminate(ExitReason reason, int code) noexcept
{
    bool expected = false;
    if (!g_terminating.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel
        )) {
        for (;;) svcSleepThread(static_cast<u64>(-1));
    }

    static constexpr const char* kReasons[] = { "MainReturn", "EnvironmentExit",
                                                "LoadFailure" };
    const auto idx                          = static_cast<unsigned>(reason);
    const char* rname                       = (idx < 3) ? kReasons[idx] : "?";

    yatsu_logf(
        "yatsu: exit terminate reason=%s code=%d title=%s caller=%p\n", rname, code,
        g_title, __builtin_return_address(0)
    );

    const int effective_code =
        (reason == ExitReason::LoadFailure && code == 0) ? 1 : code;
    std::fflush(nullptr);
    yatsu::log::flush();
    yatsu::registry::dispatch_exit(effective_code);
    yatsu::registry::notify_display_handoff();
    yatsu::registry::dispatch_shutdown();
    send_applet_exit_request();

    yatsu::log::flush();
    yatsu::romfs::shutdown();
    std::fflush(nullptr);
    svcExitProcess();
    for (;;) svcSleepThread(static_cast<u64>(-1));
}

} // namespace yatsu::exit_handler

extern "C" {

// CoreCLR PAL termination hook (declared in horiz_host.h).
void runtime_exit_pal_terminate(int code)
{
    yatsu::exit_handler::terminate(yatsu::ExitReason::EnvironmentExit, code);
}

// Strong override of libnx/libounce's weak __libnx_exit(): avoids __appExit()
// closing IPC sessions while CLR worker threads are parked in kernel waits.
NX_NORETURN void __libnx_exit(int rc)
{
    yatsu::exit_handler::terminate(yatsu::ExitReason::EnvironmentExit, rc);
}

} // extern "C"
