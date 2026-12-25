// C++ exception, exit/abort, and I-cache invalidation trace wrappers.
#include "diag_internal.h"

#include <stdint.h>
#include <stdio.h>

extern void __real_armICacheInvalidate(void* address, size_t size);
extern void __real_exit(int code) __attribute__((noreturn));
extern void __real__exit(int code) __attribute__((noreturn));
extern void __real_abort(void) __attribute__((noreturn));
extern void __real___cxa_throw(void* object, void* type, void (*destructor)(void*))
    __attribute__((noreturn));

void __wrap___cxa_throw(void* object, void* type, void (*destructor)(void*))
{
    char message[512];
    int length =
        snprintf(message, sizeof(message) - 1, "cxa_throw type=%p frames:", type);
    if (length < 0) length = 0;
    else if (length > (int)sizeof(message) - 2) length = (int)sizeof(message) - 2;

    uintptr_t* frame = (uintptr_t*)__builtin_frame_address(0);
    for (int depth = 0; depth < 24 && frame && ((uintptr_t)frame & 0xf) == 0; ++depth) {
        uintptr_t* next = (uintptr_t*)frame[0];
        uintptr_t lr    = frame[1];
        if (length < (int)sizeof(message) - 2) {
            int added = snprintf(
                message + length, sizeof(message) - 1 - (size_t)length, " %lx",
                (unsigned long)lr
            );
            if (added > 0) {
                length += added;
                if (length > (int)sizeof(message) - 2) length = (int)sizeof(message) - 2;
            }
        }
        if (next <= frame) break;
        frame = next;
    }
    message[length++] = '\n';
    message[length]   = '\0';
    diag_log_crash(message, (size_t)length);
    __real___cxa_throw(object, type, destructor);
}

void __wrap_abort(void)
{
    char message[128];
    int n = snprintf(
        message, sizeof(message), "abort caller=%p\n", __builtin_return_address(0)
    );
    if (n > 0)
        diag_log_crash(
            message, (size_t)n < sizeof(message) ? (size_t)n : sizeof(message) - 1
        );
    __real_abort();
}

void __wrap__exit(int code)
{
    char message[128];
    int n = snprintf(
        message, sizeof(message), "libc _exit code=%d caller=%p\n", code,
        __builtin_return_address(0)
    );
    if (n > 0)
        diag_log_crash(
            message, (size_t)n < sizeof(message) ? (size_t)n : sizeof(message) - 1
        );
    __real__exit(code);
}

void __wrap_exit(int code)
{
    char message[128];
    int n = snprintf(
        message, sizeof(message), "libc exit code=%d caller=%p\n", code,
        __builtin_return_address(0)
    );
    if (n > 0)
        diag_log_crash(
            message, (size_t)n < sizeof(message) ? (size_t)n : sizeof(message) - 1
        );
    __real_exit(code);
}

void __wrap_armICacheInvalidate(void* address, size_t size)
{
    if (!address)
        diag_logf(
            true, "null ICacheInvalidate caller=%p size=%zu", __builtin_return_address(0),
            size
        );
    __real_armICacheInvalidate(address, size);
}
