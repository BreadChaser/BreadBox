/* State calls and memory for the rewind history of a libretro-hosted game. GPL-2.0-or-later. */
#include "retro_rewind_host.h"
#ifdef BB_RETRO_SPEED
#if defined(__3DS__)
#include "cold_code.h"
BB_MENU_OBJECT;
#endif
#ifdef BB_CORE_MEMORY_RULES
#define SPEED_SESSION BB_SESSION_BSS
#else
#define SPEED_SESSION
#endif
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "app_log.h"
#include "retro_rewind.h"

static bb_retro_host *rh_host SPEED_SESSION;
static bool rh_measure SPEED_SESSION;
static size_t rh_ram_bytes SPEED_SESSION;
static unsigned rh_captures SPEED_SESSION;
static uint64_t rh_capture_ticks SPEED_SESSION, rh_capture_peak SPEED_SESSION;
static char *rh_block SPEED_SESSION;   /* the history's one block, from the one malloc in bb_retro_rewind_open */

static size_t rh_state_bytes(void)
{
	return rh_host && rh_host->loaded ? rh_host->desc->core->serialize_size() : 0;
}

/* The engine works in whole 32-bit words: it hands over a buffer rounded up from the state's size (Gambatte's states are
 * not a multiple of 4), so the state goes in the first bytes and the rounding bytes stay zero. */
static bool rh_save(void *buf, size_t n)
{
	size_t size = rh_state_bytes(), len = 0;
	if (!size || n < size)
		return false;
	uint64_t start = rh_measure ? rh_host->services.ticks() : 0;
	if (!bb_retro_state_save(rh_host, buf, size, &len) || len != size)
		return false;
	memset((char *)buf + size, 0, n - size);
	if (rh_measure) {
		uint64_t elapsed = rh_host->services.ticks() - start;
		rh_capture_ticks += elapsed;
		if (elapsed > rh_capture_peak)
			rh_capture_peak = elapsed;
		rh_captures++;
	}
	return true;
}

static bool restore_progress(size_t ram_bytes, const uint8_t *clock, size_t clock_bytes)
{
	if (ram_bytes) {
		void *ram = NULL;
		size_t size = 0;
		if (!bb_retro_battery(rh_host, &ram, &size) || size != ram_bytes)
			return false;
		memcpy(ram, rh_block, size);
	}
	return !clock_bytes || bb_retro_rtc_set(rh_host, clock, clock_bytes);
}

/* Rewind keeps the current battery and clock. A partial load may have changed
 * the core before it reported failure. Reset it while the original progress is
 * still available, and let the runner continue only after restoring both. */
static bb_state_result rh_load(const void *buf, size_t n)
{
#ifdef BB_STATE_PREFLIGHT
	const char *brief;
	size_t state_bytes = rh_state_bytes();
	if (n >= state_bytes && bb_retro_state_refusal(rh_host, buf, state_bytes, &brief))
		return BB_STATE_OTHER;
#endif
	uint8_t clock[32];
	size_t clock_bytes = bb_retro_rtc_size(rh_host);
	if (clock_bytes > sizeof(clock) || (clock_bytes && !bb_retro_rtc_get(rh_host, clock, clock_bytes)))
		return BB_STATE_OTHER;
	if (rh_ram_bytes) {
		void *ram = NULL;
		size_t size = 0;
		if (!bb_retro_battery(rh_host, &ram, &size) || size != rh_ram_bytes)
			return BB_STATE_OTHER;
		memcpy(rh_block, ram, rh_ram_bytes);
	}
	bb_state_result result = n >= rh_state_bytes()
		? bb_retro_state_load(rh_host, buf, rh_state_bytes(), false) : BB_STATE_DAMAGED;
	if (result == BB_STATE_DAMAGED)
		return result;
	if (result == BB_STATE_OK && restore_progress(rh_ram_bytes, clock, clock_bytes))
		return BB_STATE_OK;

	rh_host->desc->core->reset();
	rh_host->invalid = !restore_progress(rh_ram_bytes, clock, clock_bytes);
	bb_retro_rebase(rh_host);
	return BB_STATE_PARTLY;
}

static const bb_rewind_ops rh_ops = {.size = rh_state_bytes, .save = rh_save, .load = rh_load};

int bb_retro_rewind_open(bb_retro_host *h, size_t bytes, int core)
{
	if (!bytes)
		return BB_RETRO_REWIND_OFF;
	rh_host = h;
	void *ram = NULL;
	size_t keep = 0;
	if (!bb_retro_battery(h, &ram, &keep))
		keep = 0;
	if (bytes < keep + bb_rewind_block_need(rh_state_bytes()) + BB_REWIND_BLOCK_RING) {
		log_printf("retro: rewind unavailable (budget %u)\n", (unsigned)bytes);
		return BB_RETRO_REWIND_MEMORY;
	}
	rh_block = malloc(bytes);   /* the only allocation of the history: once, here, a fixed size */
	if (!rh_block) {
		log_printf("retro: rewind unavailable (no memory for %u)\n", (unsigned)bytes);
		return BB_RETRO_REWIND_MEMORY;
	}
	if (!bb_rewind_start_block(&rh_ops, rh_block + keep, bytes - keep, core)) {
		free(rh_block);
		rh_block = NULL;
		return BB_RETRO_REWIND_MEMORY;
	}
	rh_ram_bytes = keep;
	rh_measure = core == BB_REWIND_INLINE && h->services.ticks && h->services.ticks_per_second;
	rh_captures = 0;
	rh_capture_ticks = rh_capture_peak = 0;
	log_printf("retro: rewind state_bytes=%zu block_bytes=%zu battery_bytes=%zu\n", rh_state_bytes(), bytes, keep);
	return BB_RETRO_REWIND_ON;
}

void bb_retro_rewind_close(void)
{
	if (rh_captures) {
		uint64_t hz = rh_host->services.ticks_per_second;
		log_printf("retro: rewind snapshots=%u snapshot_avg_us=%llu snapshot_max_us=%llu\n", rh_captures,
			(unsigned long long)(rh_capture_ticks * 1000000 / hz / rh_captures),
			(unsigned long long)(rh_capture_peak * 1000000 / hz));
		rh_captures = 0;
	}
	bb_rewind_stop();
	free(rh_block);
	rh_block = NULL;
}
#endif
