/* Runtime loader for the experimental SNES core. GPL-2.0-or-later. */
#include <3ds.h>

#include "bb_save.h"
#include "bb_system.h"
#include "snes_blob.h"
#include "../../build/systems/snes/loadable.h"

bool bb_snes_emulator_test(void)
{
#ifdef BB_SNES_EMULATOR_TEST
    s64 emulator = 0;
    return R_SUCCEEDED(svcGetSystemInfo(&emulator, 0x20000, 0)) && emulator >= 2;
#else
    return false;
#endif
}

/* 256-byte alignment lets the ARMv6K 65816 FastPage table encode ROM pointers directly. */
void *bb_snes_linear_alloc(size_t bytes) { return linearMemAlign(bytes, 256); }
void bb_snes_linear_free(void *ptr) { linearFree(ptr); }

/* A live worker can still reference the frame stack and the executable arena.
 * A timed-out join must end the guest instead of reusing either region. */
__attribute__((noreturn)) void bb_snes_worker_timeout(void)
{
    bb_save_invalidate();
    bb_exit_abandon();
    svcExitProcess();
    __builtin_unreachable();
}

#define BB_LOADER_ID "snes"
#define BB_LOADER_BYTES BB_SNES_LOADABLE_BYTES
#define BB_LOADER_BLOB bb_snes_blob
#define BB_LOADER_LOAD bb_snes_blob_load
#define BB_LOADER_UNLOAD bb_snes_blob_unload
#define BB_LOADER_EMULATOR_TEST bb_snes_emulator_test
#define BB_LOADER_REASON(status) ((status) == BB_BLOB_EXEC \
    ? "Could not start the game\nSNES needs Luma3DS." \
    : "Could not start the game\nThe SNES core could not be loaded.")
#include "../common/core_blob_load.inc"
