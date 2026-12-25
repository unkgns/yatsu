// Linux mirror host backend for yatsu::host (YATSU_HORIZ_VARIANT=mirror).
// Provides host lifecycle/heap hooks and Horizon SSL stubs.
#include "../host_internal.hpp"
#include "horiz_host.h"

#include <atomic>
#include <cstdint>
#include <cstdlib>

namespace {
std::atomic<bool> g_exiting { false };
}

namespace yatsu::heap {

bool check_budget() noexcept { return true; }
size_t detected_bytes() noexcept { return 0; }
size_t required_bytes() noexcept { return 0; }
void dump() noexcept { yatsu_logf("yatsu: mirror heap (host libc allocator)\n"); }
void show_title_takeover_notice() noexcept {}

} // namespace yatsu::heap

namespace yatsu::exit_handler {

void init(const char* title) noexcept
{
    yatsu_logf("yatsu: mirror init (title=%s)\n", (title && title[0]) ? title : "Yatsu");
}

[[noreturn]] void terminate(ExitReason reason, int code) noexcept
{
    bool expected = false;
    if (g_exiting.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) {
        const int effective_code =
            (reason == ExitReason::LoadFailure && code == 0) ? 1 : code;
        yatsu::log::flush();
        yatsu::registry::dispatch_exit(effective_code);
        yatsu::registry::notify_display_handoff();
        yatsu::registry::dispatch_shutdown();
        yatsu::log::flush();
    }
    std::_Exit(code);
}

} // namespace yatsu::exit_handler

namespace yatsu::thread_pin {

void configure(uint64_t) noexcept {}

} // namespace yatsu::thread_pin

namespace yatsu::romfs {

bool mount_nro() noexcept { return false; }
bool has_nro() noexcept { return false; }
void shutdown() noexcept {}

} // namespace yatsu::romfs

extern "C" {

void runtime_exit_pal_terminate(int exit_code)
{
    yatsu::exit_handler::terminate(yatsu::ExitReason::EnvironmentExit, exit_code);
}

// Weak Horizon SSL service stubs (pal_ssl_horiz.c is device-only).
__attribute__((weak)) int32_t SystemNative_HorizSslCreate(
    int32_t socket, int32_t sslVersion, const char* hostName, const uint8_t* alpn,
    int32_t alpnLength, void** connection, uint32_t* result
)
{
    (void)socket;
    (void)sslVersion;
    (void)hostName;
    (void)alpn;
    (void)alpnLength;
    if (connection) *connection = nullptr;
    if (result) *result = 0xF201;
    return 2;
}

__attribute__((weak)) void SystemNative_HorizSslDestroy(void* connection)
{
    (void)connection;
}

__attribute__((weak)) int32_t
SystemNative_HorizSslHandshake(void* connection, uint32_t* result)
{
    (void)connection;
    if (result) *result = 0xF201;
    return 2;
}

__attribute__((weak)) int32_t SystemNative_HorizSslRead(
    void* connection, uint8_t* buffer, int32_t length, int32_t* read, uint32_t* result
)
{
    (void)connection;
    (void)buffer;
    (void)length;
    if (read) *read = 0;
    if (result) *result = 0xF201;
    return 2;
}

__attribute__((weak)) int32_t SystemNative_HorizSslWrite(
    void* connection,
    const uint8_t* buffer,
    int32_t length,
    int32_t* written,
    uint32_t* result
)
{
    (void)connection;
    (void)buffer;
    (void)length;
    if (written) *written = 0;
    if (result) *result = 0xF201;
    return 2;
}

__attribute__((weak)) int32_t SystemNative_HorizSslGetCipherInfo(
    void* connection, char* cipher, int32_t cipherLength, char* protocol,
    int32_t protocolLength
)
{
    (void)connection;
    (void)cipher;
    (void)cipherLength;
    (void)protocol;
    (void)protocolLength;
    return 0;
}

__attribute__((weak)) int32_t SystemNative_HorizSslGetAlpnProtocol(
    void* connection, uint8_t* buffer, int32_t bufferLength, int32_t* length
)
{
    (void)connection;
    (void)buffer;
    (void)bufferLength;
    if (length) *length = 0;
    return 0;
}

} // extern "C"
