// The GPU part of state_ext.c, apart because gpulib's header and the core's
// plugin header declare the same functions differently.
#include "../../core/plugins/gpulib/gpu.h"
#include "cold_code.h"
#include "state_ext.h"
BB_MENU_OBJECT;

// GPUfreeze replays the saved GP1 commands 8..2 to restore the display; the
// last, GP1(02), acknowledges the GPU interrupt, so a pending one was lost and
// the saved command word changed.
void state_ext_gpu_restore(unsigned gp1_02, unsigned status)
{
	gpu.regs[2] = gp1_02;
	gpu.status = (gpu.status & ~(1u << 24)) | (status & (1u << 24));
}
