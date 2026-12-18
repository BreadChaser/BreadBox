/* A save state made through the app's path (statefile.c, state_ext.c) must
 * continue exactly like the game that made it: generated PS-X EXE whose loop
 * reads the scanline-clocked timer 1, saved after its count passes 0x1000
 * (where the core's load rebuilds the counter), then the memory card's "new
 * card" flag. No game, BIOS or private file. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "libpcsxcore/r3000a.h"
#include "libpcsxcore/mdec.h"
#include "libpcsxcore/psxcounters.h"
#include "libpcsxcore/sio.h"
#include "state_ext.h"
#include "statefile.h"
#include "../common/ps1_init_reports.h"
int padToggleAnalog(unsigned int index);
bool pica_init(const void *, unsigned);
bool pica_game_begin(bool);
void pica_frame_started(void);
void pica_frame_ended(void);
void renderer_flush_queues(void);
void state_stream_install(void);
void log_printf(const char *fmt, ...) { (void)fmt; }
void log_soon(void) {}
bool gspHasGpuRight(void) { return true; }
void video_game_end(void) {}
extern bool reset_pending;
extern char Mcd1Data[];
#define FRAMES 60
#define COUNTER_AT (32 + 4 + sizeof(boolean) + 128 * 96 * 3 + 0x200000 + 0x80000 + 0xf024)

static uint64_t digest(const void *ptr, size_t n)
{
	const unsigned char *p = ptr;
	uint64_t h = 1469598103934665603ull;
	while (n--)
		h = (h ^ *p++) * 1099511628211ull;
	return h;
}
static void frame(void)
{
	pica_frame_started();
	retro_run();
	renderer_flush_queues();
	pica_frame_ended();
}
static void run(uint64_t out[FRAMES][4])
{
	for (unsigned f = 0; f < FRAMES; f++) {
		frame();
		out[f][0] = digest(psxRegs.ptrs.psxM, 0x200000);
		out[f][1] = digest(&psxRegs.GPR, sizeof(psxRegs.GPR));
		out[f][2] = psxRegs.cycle;
		out[f][3] = digest(rcnts, sizeof(Rcnt) * 4);
	}
}

static void test_gpu_irq_and_subcycle(void *saved, size_t size)
{
	const u32 irq = 1u << 24;
	const u32 command = 0x020055aa;
	state_ext_gpu_restore(command, irq);
	psxRegs.subCycle = 0x4000;
	assert(retro_serialize(saved, size));
	state_ext_gpu_restore(0, 0);
	psxRegs.subCycle = 0;
	assert(retro_unserialize(saved, size));
	GPUFreeze_t header = { .ulFreezeVersion = 1 };
	uint16_t *vram;
	GPU_freeze(1, &header, &vram);
	assert(header.ulStatus & irq);
	assert(header.ulControl[2] == command);
	assert(psxRegs.subCycle == 0x4000);
}

struct mdec_probe {
	unsigned field;
	u32 offset;
};

static int mdec_probe_write(void *file, const void *data, u32 len)
{
	struct mdec_probe *probe = file;
	if (probe->field++ == 4) {
		assert(len == sizeof(probe->offset));
		memcpy(&probe->offset, data, len);
	}
	return len;
}

static u32 live_mdec_offset(void)
{
	const struct PcsxSaveFuncs original = SaveFuncs;
	struct mdec_probe probe = { 0 };
	SaveFuncs.write = mdec_probe_write;
	mdecFreeze(&probe, 1);
	SaveFuncs = original;
	return probe.offset;
}

static void test_mdec_capture(void *saved, size_t size)
{
	u8 *ram = psxRegs.ptrs.psxM;
	u16 encoded[12] = { 0, 0xfe00, 0, 0xfe00, 0, 0xfe00,
	                     0, 0xfe00, 0, 0xfe00, 0, 0xfe00 };
	memcpy(ram + 0x40000, encoded, sizeof(encoded));
	mdecWrite0(0x38000000);
	psxDma0(0x40000, 0x10006, 0x01000201);
	psxDma1(0x50000, 0x10020, 0x01000200);

	// DMA transferred only 128 bytes of the macroblock.
	assert(retro_serialize(saved, size));
	assert(live_mdec_offset() == 128);

	// A load restores the partial block and a refused save leaves it live.
	assert(retro_unserialize(saved, size));
	char refused;
	assert(!retro_serialize(&refused, sizeof(refused)));
	assert(live_mdec_offset() == 128);
}

static void test_card_hash_compatibility(void)
{
	unsigned char storage[39];
	for (unsigned i = 0; i < sizeof(storage); i++)
		storage[i] = (i * 131u) ^ (i >> 1);
	for (unsigned offset = 0; offset < 4; offset++) {
		for (size_t len = 0; len <= sizeof(storage) - offset; len++) {
			uint32_t expected = 2166136261u;
			for (size_t i = 0; i + 4 <= len; i += 4) {
				uint32_t word;
				memcpy(&word, storage + offset + i, 4);
				expected = (expected ^ word) * 16777619u;
			}
			assert(state_ext_card_hash(storage + offset, len) == expected);
		}
	}
}

// A save right after a load must be the same save (the trailer holds the time).
static void same_save_after_load(const char *saved, char *again, size_t size, const char *what)
{
	assert(retro_serialize(again, size));
	memcpy(again + COUNTER_AT, saved + COUNTER_AT, 4);
	for (size_t i = 0; i < size - sizeof(state_trailer_t); i++)
		if (saved[i] != again[i]) {
			fprintf(stderr, "FAIL: %s: a save right after loading differs at byte %zu\n", what, i);
			if (getenv("STATE_DUMP")) {
				FILE *o = fopen("saved.bin", "wb");
				fwrite(saved, 1, size, o); fclose(o);
				o = fopen("again.bin", "wb");
				fwrite(again, 1, size, o); fclose(o);
			}
			exit(1);
		}
}

// psxRcntFreeze schedules the counter event again from the counts it rebuilt;
// with timer 1's target 14 scanlines ahead (sooner than the VBlank counter) that
// event is timer 1's, and the load must keep the saved one.
static void test_near_timer_target(char *saved, char *again, size_t size)
{
	frame();
	psxRcntWtarget(1, (psxRcntRcount1() + 14) & 0xffff);   // reschedules the event: timer 1 is next
	rcnts[1].cycleStart -= rcnts[1].rate / 3;   // part way into a scanline, as a running game is
	psxRcntWtarget(2, rcnts[2].target);   // schedules again from that phase; timer 1 keeps it
	assert(retro_serialize(saved, size));
	assert(retro_unserialize(saved, size));
	same_save_after_load(saved, again, size, "timer 1 target ahead of VBlank");
}

static void (*close_stream)(void *);
static void fail_stream_close(void *file)
{
	/* Inject an out-of-range stream operation after the real core applied
	 * the state. The public wrapper must report a partial restore. */
	assert(SaveFuncs.seek(file, 0x7fffffff, SEEK_CUR) < 0);
	close_stream(file);
}

static void test_partial_restart(char *saved, size_t size)
{
	assert(retro_serialize(saved, size));
	close_stream = SaveFuncs.close;
	SaveFuncs.close = fail_stream_close;
	assert(!retro_unserialize(saved, size) && state_last_result == STATE_PARTLY);
	SaveFuncs.close = close_stream;
	assert(!reset_pending);

	/* Reproduce the old queued reset independently. The app's teardown
	 * must discard it even if the core never enters retro_run. */
	retro_reset();
	assert(reset_pending);
	retro_unload_game();
	retro_deinit();
	assert(!reset_pending);
	assert(init_reports == 2);
	retro_init();
	assert(init_reports == 4);
	struct retro_game_info next = { .path = "timer.exe" };
	assert(retro_load_game(&next));
	state_stream_install();
	assert(retro_unserialize(saved, size));
	/* The timer program never writes register 20. A reset clears it. */
	u32 *untouched = &psxRegs.GPR.r[20];
	*untouched = 0x1234abcd;
	frame();
	assert(*untouched == 0x1234abcd && !reset_pending);
	puts("PASS: partial PlayStation restore refused, next restored session runs without a reset");
}

void dynarec_microtest(void)
{
	static const unsigned shader = 0;
	static uint64_t live[FRAMES][4], loaded[FRAMES][4];
	assert(init_reports == 2); /* runner.c started the first session */
	test_card_hash_compatibility();
	assert(pica_init(&shader, sizeof(shader)));
	assert(pica_game_begin(true));
	state_stream_install();   // installs state_ext.c too
	if (getenv("NO_STATE_EXT"))
		state_ext_hooks = NULL;
	McdDisable[0] = 0;
	padToggleAnalog(0);   // as the app does at game start (ps1_pad.h)
	padToggleAnalog(0);
	for (unsigned f = 0; f < 30; f++)
		frame();
	assert(*(uint16_t *)(psxRegs.ptrs.psxM + 0x100) > 0x1000);   // past the core's rebuild point
	size_t size = retro_serialize_size();
	char *saved = malloc(size), *again = malloc(size);
	assert(saved && again && retro_serialize(saved, size));
	run(live);
	assert(retro_unserialize(saved, size));
	same_save_after_load(saved, again, size, "timer program");
	assert(retro_unserialize(saved, size));
	run(loaded);
	for (unsigned f = 0; f < FRAMES; f++)
		if (memcmp(live[f], loaded[f], sizeof(live[f]))) {
			fprintf(stderr, "FAIL: frame %u after the load differs (RAM %d GPR %d cycle %d counters %d)\n", f,
				live[f][0] != loaded[f][0], live[f][1] != loaded[f][1], live[f][2] != loaded[f][2],
				live[f][3] != loaded[f][3]);
			exit(1);
		}
	// The card: a game that has read it clears its "new card" flag. Loading a
	// state keeps that while the card is the one the state saw...
	McdFlag[0] = 0;
	assert(retro_serialize(saved, size));
	assert(retro_unserialize(saved, size));
	if (McdFlag[0] != 0) {
		fprintf(stderr, "FAIL: loading a state marked the unchanged card as new\n");
		exit(1);
	}
	// ...and marks a card that changed since as new, so the game reads it again.
	Mcd1Data[0x2000] ^= 1;
	assert(retro_unserialize(saved, size));
	assert(McdFlag[0] & 8);
	Mcd1Data[0x2000] ^= 1;
	// A state from a build without the record loads as before (card new).
	const state_ext_hooks_t *hooks = state_ext_hooks;
	state_ext_hooks = NULL;
	assert(retro_serialize(saved, size));
	state_ext_hooks = hooks;
	McdFlag[0] = 0;
	assert(retro_unserialize(saved, size));
	assert(McdFlag[0] & 8);
	test_gpu_irq_and_subcycle(saved, size);
	test_mdec_capture(saved, size);
	test_near_timer_target(saved, again, size);
	test_partial_restart(saved, size);
	free(saved);
	free(again);
	puts("PASS: timer program state round trip through the app's state path: 60 frames identical, card flag kept");
}
