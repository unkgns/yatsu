// libnx _nvCleanup() calls tmemWaitForPermission(&g_nvTransfermem, Perm_Rw)
// even when transfer memory creation failed (src_addr == NULL), which spins
// indefinitely in svcQueryMemory(0) on MemType_Unmapped.
#include <stddef.h>
#include <switch.h>

extern Result __real_tmemWaitForPermission(TransferMemory* t, Permission perm);

__attribute__((used)) Result __wrap_tmemWaitForPermission(TransferMemory* t, Permission perm)
{
    if (t->src_addr == NULL) return 0;

    return __real_tmemWaitForPermission(t, perm);
}
