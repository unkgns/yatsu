// MonoMod "mmhoriz" native service implementation for Horizon OS and its Linux mirror.
#include <errno.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(__SWITCH__)
#include <switch.h>
#else
#include <stdio.h>
#include <unistd.h>
#endif

#include "yatsu/plugin.h"

extern void* getJit(void);
extern bool minipal_horiz_get_write_alias(void*, void**, size_t*);
extern bool minipal_horiz_flush_instruction_cache(void*, size_t);
extern void* minipal_horiz_reserve_code(size_t, void**);
extern bool minipal_horiz_release_code(void*, size_t);
extern void* eh_get_exception_ptr(void);
extern void eh_managed_to_native(void);
extern void eh_native_to_managed(void);

static size_t mmhoriz_align_up(size_t value, size_t align)
{
    return (value + align - 1) & ~(align - 1);
}

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static void* jit_vtable[6]; /* two Itanium ABI prefix entries, four virtual slots */
static bool jit_cloned;

void* mmhoriz_jit_get_object(void)
{
    void** object = getJit();
    if (!object) return NULL;
    pthread_mutex_lock(&lock);
    if (!jit_cloned) {
        void** original = (void**)*object;
        memcpy(jit_vtable, original - 2, sizeof(jit_vtable));
        __atomic_store_n(object, &jit_vtable[2], __ATOMIC_RELEASE);
        jit_cloned = true;
    }
    pthread_mutex_unlock(&lock);
    return object;
}

size_t mmhoriz_page_size(void)
{
#if defined(__SWITCH__)
    return 4096;
#else
    long sz = sysconf(_SC_PAGESIZE);
    return sz > 0 ? (size_t)sz : 4096;
#endif
}

int mmhoriz_region_query(void* address, void** base, size_t* size, int* protection)
{
    if (!base || !size || !protection) return EINVAL;
#if defined(__SWITCH__)
    MemoryInfo info;
    u32 page;
    Result rc = svcQueryMemory(&info, &page, (u64)address);
    if (R_FAILED(rc)) return EFAULT;
    *base       = (void*)info.addr;
    *size       = info.size;
    *protection = info.perm & 7;
    return 0;
#else
    FILE* f = fopen("/proc/self/maps", "r");
    if (!f) return EFAULT;
    char line[512];
    uintptr_t target = (uintptr_t)address;
    int rc           = EFAULT;
    while (fgets(line, sizeof(line), f)) {
        unsigned long start, end;
        char perms[5];
        if (sscanf(line, "%lx-%lx %4s", &start, &end, perms) != 3) continue;
        if (target >= start && target < end) {
            int prot = 0;
            if (perms[0] == 'r') prot |= 1;
            if (perms[1] == 'w') prot |= 2;
            if (perms[2] == 'x') prot |= 4;
            *base       = (void*)start;
            *size       = (size_t)(end - start);
            *protection = prot;
            rc          = 0;
            break;
        }
    }
    fclose(f);
    return rc;
#endif
}

int mmhoriz_code_get_write_alias(void* address, void** rw, size_t* available)
{
    if (!rw || !available) return EINVAL;
    return minipal_horiz_get_write_alias(address, rw, available) ? 0 : EFAULT;
}

/* MonoMod trampoline pools share CoreCLR's double-mapped code arena
 * (minipal_horiz_reserve_code / minipal_horiz_release_code) so MonoMod does
 * not consume separate Horizon KCodeMemory kernel slab objects. */
void* mmhoriz_code_reserve(size_t size, void* hint, void** rw)
{
    (void)hint; /* ARM64 MonoMod uses absolute jumps; caller checks requested ranges. */
    size_t page = mmhoriz_page_size();
    if (!rw || !size || size > SIZE_MAX - (page - 1)) return NULL;
    *rw = NULL;

    size_t aligned = mmhoriz_align_up(size, page);
    void* rx_out   = minipal_horiz_reserve_code(aligned, rw);
    if (!rx_out)
        yatsu_logf("mmhoriz: reserve(0x%zx) failed, no code area available\n", size);

    return rx_out;
}

int mmhoriz_code_release(void* rx, size_t size)
{
    size_t page = mmhoriz_page_size();
    if (!rx || !size || size > SIZE_MAX - (page - 1)) return EINVAL;
    if (((uintptr_t)rx & (page - 1)) != 0) return EINVAL;

    size_t aligned = mmhoriz_align_up(size, page);
    return minipal_horiz_release_code(rx, aligned) ? 0 : EINVAL;
}

int mmhoriz_code_flush(void* address, size_t size)
{
    if (size == 0) return 0;
    return minipal_horiz_flush_instruction_cache(address, size) ? 0 : EFAULT;
}

int mmhoriz_prot_readonly_patch(
    void* address, size_t length, const void* data, void* backup
)
{
    if (!data || !length) return EINVAL;
    void* rw;
    size_t available;
    bool code = mmhoriz_code_get_write_alias(address, &rw, &available) == 0;
    if (!code) {
        void* base;
        int protection;
        size_t size;
        if (mmhoriz_region_query(address, &base, &size, &protection) ||
            (protection & 3) != 3)
            return EACCES; /* Never claim arbitrary rodata is writable. */
        uintptr_t offset = (uintptr_t)address - (uintptr_t)base;
        available        = size - offset;
        rw               = address;
    }
    if (length > available) return EFAULT;
    if (backup) memcpy(backup, address, length);
    if (length == sizeof(uintptr_t) && ((uintptr_t)rw % sizeof(uintptr_t)) == 0) {
        uintptr_t value;
        memcpy(&value, data, sizeof(value));
        __atomic_store_n((uintptr_t*)rw, value, __ATOMIC_RELEASE);
    } else memcpy(rw, data, length);
    return code ? mmhoriz_code_flush(address, length) : 0;
}

void* mmhoriz_ex_get_exception_ptr_fn(void) { return (void*)eh_get_exception_ptr; }
void* mmhoriz_ex_managed_to_native_fn(void) { return (void*)eh_managed_to_native; }
void* mmhoriz_ex_native_to_managed_fn(void) { return (void*)eh_native_to_managed; }

/* Strictly sorted lexicographically by name for host binary search. */
static const yatsu_sym_entry_t k_mmhoriz_syms[] = {
    { "mmhoriz_code_flush",              (void*)(uintptr_t)&mmhoriz_code_flush           },
    { "mmhoriz_code_get_write_alias",    (void*)(uintptr_t)&mmhoriz_code_get_write_alias },
    { "mmhoriz_code_release",            (void*)(uintptr_t)&mmhoriz_code_release         },
    { "mmhoriz_code_reserve",            (void*)(uintptr_t)&mmhoriz_code_reserve         },
    { "mmhoriz_ex_get_exception_ptr_fn",
     (void*)(uintptr_t)&mmhoriz_ex_get_exception_ptr_fn                                  },
    { "mmhoriz_ex_managed_to_native_fn",
     (void*)(uintptr_t)&mmhoriz_ex_managed_to_native_fn                                  },
    { "mmhoriz_ex_native_to_managed_fn",
     (void*)(uintptr_t)&mmhoriz_ex_native_to_managed_fn                                  },
    { "mmhoriz_jit_get_object",          (void*)(uintptr_t)&mmhoriz_jit_get_object       },
    { "mmhoriz_page_size",               (void*)(uintptr_t)&mmhoriz_page_size            },
    { "mmhoriz_prot_readonly_patch",     (void*)(uintptr_t)&mmhoriz_prot_readonly_patch  },
    { "mmhoriz_region_query",            (void*)(uintptr_t)&mmhoriz_region_query         },
};

const yatsu_sym_table_t yatsu_symtab_mmhoriz = {
    .syms  = k_mmhoriz_syms,
    .count = sizeof(k_mmhoriz_syms) / sizeof(k_mmhoriz_syms[0]),
};
