// What the core's save state leaves out, or changes when it loads one
// (state_ext.h). Checked by tools/state-replay (a loaded state must continue
// exactly like the game that saved it) and tests/core/state_restore.c.
#include <string.h>
#include "../../core/libpcsxcore/psxcommon.h"
#include "../../core/libpcsxcore/r3000a.h"
#include "../../core/libpcsxcore/psxcounters.h"
#include "../../core/libpcsxcore/psxevents.h"
#include "../../core/libpcsxcore/sio.h"
#include "../../core/libpcsxcore/gpu.h"
#include "cold_code.h"
#include "state_ext.h"
BB_MENU_OBJECT;

#define CARD_BYTES (128 * 1024)
#define COUNTERS 4

extern char Mcd1Data[], Mcd2Data[];

// the counters as the state holds them, read by psxRcntFreeze
struct observation {
	bool counters, next, nexts, gpu;
	u32 gp1_02, gpu_status;   // GPUFreeze_t ulControl[2], ulStatus
	Rcnt rc[COUNTERS];
	u32 next_counter, nexts_counter;
	// mdecFreeze, which follows: reg0, reg1, then three offsets into RAM or
	// the block buffer (rl, rl_end, block_buffer_pos), then the buffer
	unsigned mdec_fields;
	u32 mdec_v[3];
	unsigned char *block_buffer;
	// cdrFreeze's record: where it went and where it came from
	void *cdr;
	const void *cdr_saved;
	size_t cdr_len;
	u32 cdr_after_load;   // hash of the drive once cdrFreeze finished
	// the counter event as the state holds it (psxRcntFreeze schedules it again)
	u32 rcnt_event_cycle, rcnt_event_start;
	unsigned sio_reads;
};
static struct observation *seen;
#define MDEC_BLOCK_BYTES (16 * 16 * 3)

unsigned state_ext_card_hash(const void *card, size_t len)
{
	const unsigned char *p = card;
	u32 h = 2166136261u;
	u32 prime = 16777619u;
#if defined(__arm__)
	// Keep the prime in a register so ARM uses MUL for each dependent step.
	__asm__("" : "+r"(prime));
#endif
	while (len >= 16) {
		u32 a, b, c, d;
		memcpy(&a, p, 4);
		memcpy(&b, p + 4, 4);
		memcpy(&c, p + 8, 4);
		memcpy(&d, p + 12, 4);
		h = (h ^ a) * prime;
		h = (h ^ b) * prime;
		h = (h ^ c) * prime;
		h = (h ^ d) * prime;
		p += 16;
		len -= 16;
	}
	while (len >= 4) {
		u32 word;
		memcpy(&word, p, 4);
		h = (h ^ word) * prime;
		p += 4;
		len -= 4;
	}
	return h;
}

static const char *card_data(int i)
{
	return i ? Mcd2Data : Mcd1Data;
}

const state_ext_t *state_ext_find(const void *data, size_t len, state_ext_t *copy)
{
	state_ext_footer_t f;
	if (!data || len < sizeof(f) + sizeof(*copy))
		return NULL;
	memcpy(&f, (const char *)data + len - sizeof(f), sizeof(f));
	if (f.magic != STATE_EXT_MAGIC || f.size < sizeof(*copy) || f.size > len - sizeof(f))
		return NULL;
	memcpy(copy, (const char *)data + len - sizeof(f) - f.size, sizeof(*copy));
	return copy->version >= 1 ? copy : NULL;
}

static size_t ext_write(char *dst, size_t room)
{
	state_ext_t e;
	state_ext_footer_t f = { sizeof(e), STATE_EXT_MAGIC };
	if (room < sizeof(e) + sizeof(f))
		return 0;
	memset(&e, 0, sizeof(e));
	e.version = 1;
	for (int i = 0; i < 2; i++) {
		e.mcd_flag[i] = McdFlag[i];
		e.mcd_on[i] = !McdDisable[i];
		e.card_hash[i] = e.mcd_on[i] ? state_ext_card_hash(card_data(i), CARD_BYTES) : 0;
	}
	e.sub_cycle = psxRegs.subCycle;
	memcpy(dst, &e, sizeof(e));
	memcpy(dst + sizeof(e), &f, sizeof(f));
	return sizeof(e) + sizeof(f);
}

static void observe_mdec(const void *field, size_t len)
{
	if (!seen->mdec_fields || seen->mdec_fields > 6)
		return;
	unsigned k = seen->mdec_fields++;   // 1, 2: reg0, reg1; 3-5: offsets; 6: the buffer
	if (k <= 5 && len != 4)
		seen->mdec_fields = 0;   // not the layout this build knows
	else if (k >= 3 && k <= 5)
		memcpy(&seen->mdec_v[k - 3], field, 4);
	else if (k == 6 && len == MDEC_BLOCK_BYTES)
		seen->block_buffer = (unsigned char *)field;
	else if (k == 6)
		seen->mdec_fields = 0;
}

static void ext_writing(const void *src, size_t len)
{
	if (!seen)
		return;
	if (src == &psxRegs.psxNextsCounter && len == sizeof(psxRegs.psxNextsCounter))
		seen->mdec_fields = 1;
	else
		observe_mdec(src, len);
}

static void ext_read(const void *dst, const void *src, size_t len)
{
	if (!seen)
		return;
	// sioFreeze reads 12 fields (its buffer first); cdrFreeze's record follows
	if (len == 256 && !seen->sio_reads)
		seen->sio_reads = 1;
	else if (seen->sio_reads && seen->sio_reads < 13 && ++seen->sio_reads == 13 && len > 1024) {
		seen->cdr = (void *)dst;
		seen->cdr_saved = src;
		seen->cdr_len = len;
	}
	if (dst == (const void *)rcnts && len == sizeof(seen->rc)) {
		memcpy(seen->rc, rcnts, sizeof(seen->rc));
		seen->counters = true;
		seen->rcnt_event_cycle = psxRegs.intCycle[PSXINT_RCNT].cycle;
		seen->rcnt_event_start = psxRegs.intCycle[PSXINT_RCNT].sCycle;
		if (seen->cdr)   // cdrFreeze, which loads before the counters, is done
			seen->cdr_after_load = state_ext_card_hash(seen->cdr, seen->cdr_len);
	} else if (len == sizeof(GPUFreeze_t)) {
		const GPUFreeze_t *g = dst;
		seen->gp1_02 = g->ulControl[2];
		seen->gpu_status = g->ulStatus;
		seen->gpu = true;
	} else if (dst == (const void *)&psxRegs.psxNextCounter && len == 4) {
		seen->next_counter = psxRegs.psxNextCounter;
		seen->next = true;
	} else if (dst == (const void *)&psxRegs.psxNextsCounter && len == 4) {
		seen->nexts_counter = psxRegs.psxNextsCounter;
		seen->nexts = true;
		seen->mdec_fields = 1;
	} else {
		observe_mdec(dst, len);
	}
}

// mdecFreeze puts a decode stopped inside a block back at the block's start
// (its output then repeats pixels), and turns a source pointer that never
// pointed into RAM (still NULL) into one that does. The pointers sit just
// before the block buffer in mdec.c's state (rl, rl_end, block_buffer_pos,
// block_buffer): checked against what mdecFreeze just set before changing them.
static void restore_mdec(void)
{
	unsigned char *bb = seen->block_buffer;
	if (!bb)
		return;
	unsigned char **pos = (unsigned char **)bb - 1;
	const u16 **rl = (const u16 **)bb - 3, **rl_end = (const u16 **)bb - 2;
	const u8 *base = psxRegs.ptrs.psxM;
	u32 v = seen->mdec_v[2];
	if (*pos != (v && v < MDEC_BLOCK_BYTES ? bb : NULL) ||
	    *rl != (const u16 *)(base + (seen->mdec_v[0] & 0x1ffffe)) ||
	    *rl_end != (const u16 *)(base + (seen->mdec_v[1] & 0x1ffffe)))
		return;
	if (v && v < MDEC_BLOCK_BYTES)
		*pos = bb + v;
	// a pointer one past the end of RAM (offset 0x200000) is a real one
	if (seen->mdec_v[0] > 0x200000)
		*rl = NULL;
	if (seen->mdec_v[1] > 0x200000)
		*rl_end = NULL;
}

static void ext_saved(void)
{
	if (seen)
		restore_mdec();
}

// psxRcntFreeze rewrites every counter past 0x1000 from its count, which
// drops the part of a count still in progress (up to one scanline for the
// hblank-clocked counter 1), and schedules the next counter event again from
// that. The saved counters are the running game's own: put them back while
// they agree with what the load derived (same modes and clock rates).
static void restore_counters(void)
{
	if (!seen->counters || !seen->next || !seen->nexts)
		return;
	for (int i = 0; i < COUNTERS; i++)
		if (seen->rc[i].mode != rcnts[i].mode || seen->rc[i].target != rcnts[i].target ||
		    seen->rc[i].rate != rcnts[i].rate)
			return;
	memcpy(rcnts, seen->rc, sizeof(seen->rc));
	psxRegs.psxNextCounter = seen->next_counter;
	psxRegs.psxNextsCounter = seen->nexts_counter;
	psxRegs.event_cycles[PSXINT_RCNT] = psxRegs.psxNextsCounter + psxRegs.psxNextCounter;
	psxRegs.intCycle[PSXINT_RCNT].cycle = seen->rcnt_event_cycle;
	psxRegs.intCycle[PSXINT_RCNT].sCycle = seen->rcnt_event_start;
}

// the GPU's interrupt bit and GP1(02) word (state_ext_gpu.c)
static void restore_gpu(void)
{
	if (seen->gpu)
		state_ext_gpu_restore(seen->gp1_02, seen->gpu_status);
}

static void ext_loaded(const void *data, size_t len)
{
	state_ext_t e;
	restore_counters();
	restore_gpu();
	restore_mdec();
	bool ext = state_ext_find(data, len, &e) != NULL;
	// cdrFreeze repairs states of older core versions: it recomputes the FIFO
	// size from the current mode, re-reads the last sector and clamps counts.
	// A state with the record comes from a build that writes this layout: the
	// drive goes back exactly as it was.
	// Only while nothing touched the drive after the core's load: a state of
	// another disc of the game switches discs after it (a lid change that
	// resets the drive), and the saved sector cache would name the old disc.
	if (ext && seen->cdr && seen->cdr_after_load == state_ext_card_hash(seen->cdr, seen->cdr_len))
		memcpy(seen->cdr, seen->cdr_saved, seen->cdr_len);
	if (!ext)
		return;   // an older state: the card counts as newly inserted, as before
	// sioFreeze marks both cards as new. A card that is still the one the
	// game saw keeps its flag; a changed card stays new, so the game reads
	// its directory again before it writes.
	for (int i = 0; i < 2; i++)
		if (e.mcd_on[i] && !McdDisable[i] &&
		    e.card_hash[i] == state_ext_card_hash(card_data(i), CARD_BYTES))
			McdFlag[i] = e.mcd_flag[i];
	psxRegs.subCycle = e.sub_cycle;
}

static bool with_observation(bool (*transfer)(void *, size_t), void *data, size_t len)
{
	// SaveFuncs callbacks and load repair complete before the wrapper returns.
	struct observation local = {0};
	struct observation *previous = seen;
	seen = &local;
	bool ok = transfer(data, len);
	seen = previous;
	return ok;
}

static const state_ext_hooks_t hooks = {
	.transfer = with_observation,
	.write = ext_write,
	.read = ext_read,
	.writing = ext_writing,
	.saved = ext_saved,
	.loaded = ext_loaded,
};

void state_ext_install(void)
{
	state_ext_hooks = &hooks;
}
