#include "bb_oldmode.h"
#include <string.h>

static bool requested;

void bb_oldmode_startup_word(const char *word)
{
	if (!strcmp(word, "oldmode"))
		requested = true;
}

bool bb_oldmode_requested(bool remote_authorized, bool physical_new)
{
	return requested && remote_authorized && physical_new;
}

#ifdef __3DS__
#include <3ds.h>
#include <stdint.h>
#include <stdio.h>
#include "app_log.h"
#include "app_main.h"
#include "cold_code.h"

enum { OLD_SYSCORE_LIMIT = 30 };
static bool physical_new, active, has_request;
static u32 requested_share;
static int syscore_core, measured_share = -1, clock_mhz;

extern char __psx3d_libs_text_start[], __psx3d_libs_text_end[];
Result __real_APT_CheckNew3DS(bool *out);
Result __real_CFGU_GetSystemModel(u8 *model);
Result __real_APT_SetAppCpuTimeLimit(u32 percent);
Result __real_APT_GetAppCpuTimeLimit(u32 *percent);
Thread __real_threadCreate(ThreadFunc entry, void *arg, size_t stack, int prio, int core, bool detached);

PSX3D_COLD bool bb_oldmode_begin(bool remote_authorized)
{
	__real_APT_CheckNew3DS(&physical_new);
	active = bb_oldmode_requested(remote_authorized, physical_new);
	// libctru saves this choice and reapplies it on wake. It sets both CPU and L2.
	osSetSpeedupEnable(!active);
	return active;
}

static inline bool library_caller(const void *caller)
{
	return (uintptr_t)caller >= (uintptr_t)__psx3d_libs_text_start &&
	       (uintptr_t)caller < (uintptr_t)__psx3d_libs_text_end;
}

PSX3D_COLD Result __wrap_APT_CheckNew3DS(bool *out)
{
	Result rc = __real_APT_CheckNew3DS(out);
	// HID and other libctru services still need the physical model.
	if (active && R_SUCCEEDED(rc) && !library_caller(__builtin_return_address(0)))
		*out = false;
	return rc;
}

PSX3D_COLD Result __wrap_CFGU_GetSystemModel(u8 *model)
{
	Result rc = __real_CFGU_GetSystemModel(model);
	if (active && R_SUCCEEDED(rc) && !library_caller(__builtin_return_address(0)))
		*model = *model == CFG_MODEL_N2DSXL ? CFG_MODEL_2DS : CFG_MODEL_3DS;
	return rc;
}

PSX3D_COLD Result __wrap_APT_SetAppCpuTimeLimit(u32 percent)
{
	if (!active)
		return __real_APT_SetAppCpuTimeLimit(percent);
	if (percent > OLD_SYSCORE_LIMIT)
		return (Result)0xd8e05bf4; // The Old's app.rsf MaxCpu error.
	if (R_FAILED(__real_APT_SetAppCpuTimeLimit(percent)))
		syscore_core = 2;
	requested_share = percent;
	has_request = true;
	return 0;
}

PSX3D_COLD Result __wrap_APT_GetAppCpuTimeLimit(u32 *percent)
{
	if (!active || !has_request)
		return __real_APT_GetAppCpuTimeLimit(percent);
	// The New has historically returned zero after accepting the 30% request.
	*percent = requested_share;
	return 0;
}

PSX3D_COLD Thread __wrap_threadCreate(ThreadFunc entry, void *arg, size_t stack, int prio, int core, bool detached)
{
	if (active && (core == 2 || core == 3))
		return NULL;
	if (active && core == 1 && syscore_core == 2)
		core = 2;
	return __real_threadCreate(entry, arg, stack, prio, core, detached);
}

struct probe {
	u32 count;
	bool stop;
};
static struct probe probes[2];

static PSX3D_COLD void probe_main(void *arg)
{
	struct probe *probe = arg;
	u32 count = 0;
	while (!__atomic_load_n(&probe->stop, __ATOMIC_RELAXED))
		__atomic_store_n(&probe->count, ++count, __ATOMIC_RELAXED);
}

static PSX3D_COLD double probe_rate(int core, int ms)
{
	struct probe *probe = &probes[core];
	if (!__real_threadCreate(probe_main, probe, 4096, 0x3f, core, true))
		return 0;
	u64 start = svcGetSystemTick();
	svcSleepThread(ms * 1000000LL);
	u64 elapsed = svcGetSystemTick() - start;
	u32 count = __atomic_load_n(&probe->count, __ATOMIC_RELAXED);
	__atomic_store_n(&probe->stop, true, __ATOMIC_RELAXED);
	return elapsed ? (double)count / elapsed : 0;
}

static PSX3D_COLD int measure_clock_mhz(void)
{
	u64 best = UINT64_MAX;
	for (int repeat = 0; repeat < 3; repeat++) {
		u32 iterations = 20000, dummy = 0;
		u64 start = svcGetSystemTick();
		// ARM11 folds the predicted branch. Thirty adds and SUBS take 31 cycles.
		__asm__ volatile("1:\n.rept 30\nadd %1, %1, #1\n.endr\nsubs %0, %0, #1\nbne 1b\n"
		                 : "+r"(iterations), "+r"(dummy) : : "cc");
		u64 elapsed = svcGetSystemTick() - start;
		if (elapsed && elapsed < best)
			best = elapsed;
	}
	return best == UINT64_MAX ? 0 : (int)(20000.0 * 31 * (SYSCLOCK_ARM11 / 1e6) / best + 0.5);
}

PSX3D_COLD void bb_oldmode_finish_startup(void)
{
	clock_mhz = measure_clock_mhz();
	if (!active) {
		syscore_core = g_syscore_pct > 0 ? 1 : 0;
		return;
	}
	u32 reported = 0;
	__real_APT_GetAppCpuTimeLimit(&reported);
	double full = probe_rate(0, 100);
	double shared = probe_rate(1, 300);
	measured_share = full > 0 ? (int)(100 * shared / full + 0.5) : 0;
	if (!syscore_core)
		syscore_core = measured_share * 2 >= (int)requested_share ? 1 : 2;
	log_printf("BB_OLDMODE=1: %d MHz, syscore %lu%% requested / %lu%% reported, core 1 measured %d%%, using core %d\n",
	           clock_mhz, requested_share, reported, measured_share, syscore_core);
}

PSX3D_COLD const char *bb_oldmode_console(void)
{
	return physical_new ? "new" : "old";
}

PSX3D_COLD const char *bb_oldmode_batch_console(void)
{
	return active ? "New 3DS, oldmode" : physical_new ? "New 3DS" : "Old 3DS";
}

PSX3D_COLD size_t bb_oldmode_status(char *out, size_t size)
{
	int n = snprintf(out, size, ",\"oldmode\":%s,\"clock_mhz\":%d,\"syscore_pct\":%d,"
	                 "\"syscore_core\":%d,\"syscore_measured\":%d",
	                 active ? "true" : "false", clock_mhz, g_syscore_pct, syscore_core, measured_share);
	return n > 0 && (size_t)n < size ? (size_t)n : 0;
}
#endif
