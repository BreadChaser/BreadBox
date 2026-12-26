#include "../../core/libpcsxcore/psxcommon.h"
#include "cold_code.h"

void __real_Apply_Hacks_Cdrom(void);

// Every disc runs the console's frame length (the core's fractional rate: 263
// lines of 3413 dots in NTSC, 566,203 cycles; 314 of 3406 in PAL), not the
// core's even 60/50 Hz default. That default was 1,723 cycles short per NTSC
// frame: games ran 0.3% off the console and DuckStation (566,121 cycles), and
// on the 59.83 Hz 3DS screen the pacer dropped a frame about every 6 seconds.
// The core's own frame code is unchanged; only its setting is chosen here.
BB_FRAME_CODE(ps1) __attribute__((noinline)) void __wrap_Apply_Hacks_Cdrom(void)
{
	__real_Apply_Hacks_Cdrom();
	Config.hacks.fractional_Framerate = 1;
}
