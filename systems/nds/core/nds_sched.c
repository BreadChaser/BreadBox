/* Nintendo DS dual-CPU scheduler (2:1 clock ratio) and machine lifecycle. GPL-2.0-or-later.
 * Written from GBATEK "DS LCD Timing" and system overview: 263 scanlines, 2130 master cycles/line. */
#include <stdlib.h>
#include <string.h>
#include "nds_header.h"
#include "nds_internal.h"

bb_nds *bb_nds_create(void)
{
	bb_nds *nds = calloc(1, sizeof(*nds));
	if (!nds) return NULL;
	bb_arm_bus b9 = nds_bus_arm9(nds);
	bb_arm_bus b7 = nds_bus_arm7(nds);
	bb_arm_init(&nds->arm9, BB_ARM_V5TE, &b9);
	bb_arm_init(&nds->arm7, BB_ARM_V4T, &b7);
	nds_backup_reset(nds, true);
	bb_nds_reset(nds);
	return nds;
}

void bb_nds_destroy(bb_nds *nds)
{
	if (!nds) return;
	nds_jit_destroy(nds);
	nds_gpu3d_destroy(nds);
	nds_backup_destroy(nds);
	free(nds);
}

void bb_nds_reset(bb_nds *nds)
{
	memset(nds->main_ram, 0, sizeof(nds->main_ram));
	memset(nds->swram, 0, sizeof(nds->swram));
	memset(nds->arm7_wram, 0, sizeof(nds->arm7_wram));
	memset(nds->itcm, 0, sizeof(nds->itcm));
	memset(nds->dtcm, 0, sizeof(nds->dtcm));
	memset(nds->palette, 0, sizeof(nds->palette));
	memset(nds->oam, 0, sizeof(nds->oam));
	memset(nds->intr_wait, 0, sizeof(nds->intr_wait));
	memset(nds->smc_main, 0, sizeof(nds->smc_main));
	memset(nds->rw_dirty_main, 1, sizeof(nds->rw_dirty_main));
	memset(nds->spec_r9, 0, sizeof(nds->spec_r9));
	memset(nds->spec_w9, 0, sizeof(nds->spec_w9));
	memset(nds->smc_swram, 0, sizeof(nds->smc_swram));
	memset(nds->smc_arm7_wram, 0, sizeof(nds->smc_arm7_wram));
	memset(nds->smc_itcm, 0, sizeof(nds->smc_itcm));
	nds->spec_epoch = 0;
	nds->spec_fail_streak = 0;
	nds->spec_backoff = 0;
	nds->spec_slice = 32u;
	nds->spec_active = false;
	nds->spec_abort = false;
	nds->spec_undo_ptr = nds->spec_undo;
	nds->spec_undo_end = nds->spec_undo + NDS_SPEC_UNDO_MAX * 2u;
	nds->spec_slices_ok = 0;
	nds->spec_slices_conflict = 0;
	nds->spec_slices_abort = 0;
	nds_jit_on_reset(nds);

	nds_cp15_reset(nds);
	nds_vram_reset(&nds->vram);
	nds_timers_reset(nds);
	nds_dma_reset(nds);
	nds_ipc_reset(nds);
	nds_cart_reset(nds);
	nds_math_reset(&nds->math);
	nds_spi_reset(&nds->spi);
	nds_rtc_reset(nds);
	nds_ppu_reset(nds);
	nds_gpu3d_reset(nds);
	nds_spu_reset(nds);
	nds_backup_reset(nds, false);
	nds_bios_install_stubs(nds);

	nds->wramcnt = 0;
	nds->exmemcnt = 0;
	nds->powcnt1 = 0x820Fu;
	nds->powcnt2 = 1;
	nds->postflg[0] = nds->postflg[1] = 0;
	nds->dispstat[0] = nds->dispstat[1] = 0;
	nds->vcount = 0;
	nds->rcnt = 0;
	nds->dispcapcnt = 0;
	nds->capture_active = false;
	nds->ime[0] = nds->ime[1] = 0;
	nds->ie[0] = nds->ie[1] = 0;
	nds->if_reg[0] = nds->if_reg[1] = 0;
	nds->keyinput = 0x03FFu;
	nds->keycnt[0] = nds->keycnt[1] = 0;
	nds->extkeyin = 0x007Fu;
	nds->touching = false;
	nds->touch_x = nds->touch_y = 0;
	nds->master_cycles = 0;
	nds->frame_count = 0;
	nds->sched_line = 0;
	nds->sched_line_cyc = 0;
	nds->sched_phase = 0;
	nds->a9_debt = 0;
	nds->a7_debt = 0;
	nds->running_cpu = 2u;
	nds->in_arm9_step = false;
	nds->a9_step_start_cyc = 0;
	nds->a9_step_debt0 = 0;
	nds->a9_step_budget_m = 0;
	nds->a7_caught_up_m = 0;
	nds->ppu_ver[0] = nds->ppu_ver[1] = 1u;
	nds->pal_ver[0] = nds->pal_ver[1] = 1u;
	nds->oam_ver[0] = nds->oam_ver[1] = 1u;

	bb_arm_reset(&nds->arm9);
	bb_arm_reset(&nds->arm7);
	nds->arm9.cycles = nds->arm7.cycles = 0;
	nds->arm9.instructions = nds->arm7.instructions = 0;

	if (nds->rom_loaded)
		nds_bios_direct_boot(nds);
	nds_jit_on_cp15_change(nds);
	nds_jit_on_wramcnt_change(nds);
}

bool bb_nds_load_rom(bb_nds *nds, const uint8_t *rom, uint32_t size)
{
	if (!nds || !rom || size < BB_NDS_HEADER_SIZE) return false;
	if (!bb_nds_header_parse(rom, BB_NDS_HEADER_SIZE, size, NULL)) return false;
	nds->rom_ptr = rom;
	nds->rom_size = size;
	memset(&nds->rom_src, 0, sizeof(nds->rom_src));
	memcpy(nds->header_copy, rom, BB_NDS_HEADER_SIZE);
	nds->rom_loaded = true;
	nds_backup_select_for_header(nds);
	bb_nds_reset(nds);
	return true;
}

bool bb_nds_load_source(bb_nds *nds, const bb_nds_rom_source *src)
{
	if (!nds || !src || !src->read || src->size < BB_NDS_HEADER_SIZE) return false;
	uint8_t head[BB_NDS_HEADER_SIZE];
	if (src->read(src->ctx, 0, head, sizeof(head)) < sizeof(head)) return false;
	if (!bb_nds_header_parse(head, sizeof(head), src->size, NULL)) return false;
	nds->rom_ptr = NULL;
	nds->rom_size = src->size;
	nds->rom_src = *src;
	memcpy(nds->header_copy, head, BB_NDS_HEADER_SIZE);
	nds->rom_loaded = true;
	nds_backup_select_for_header(nds);
	bb_nds_reset(nds);
	return true;
}

void bb_nds_set_input(bb_nds *nds, uint32_t keys, bool touching, unsigned touch_x, unsigned touch_y)
{
	nds->keyinput = (uint16_t)(~keys & 0x03FFu);
	uint16_t ext = 0x007Fu;   /* X=1, Y=1, debug=1, pen_up=1, hinge_open=0 */
	if (keys & BB_NDS_BTN_X) ext &= (uint16_t)~(1u << 0);
	if (keys & BB_NDS_BTN_Y) ext &= (uint16_t)~(1u << 1);
	if (touching) ext &= (uint16_t)~(1u << 6);
	nds->extkeyin = ext;
	nds->touching = touching;
	nds->touch_x = touch_x < BB_NDS_SCREEN_W ? touch_x : (BB_NDS_SCREEN_W - 1u);
	nds->touch_y = touch_y < BB_NDS_SCREEN_H ? touch_y : (BB_NDS_SCREEN_H - 1u);

	/* Keypad IRQ check on both CPUs (GBATEK: KEYCNT bit 14 enable, bit 15 AND/OR). */
	for (unsigned cpu = 0; cpu < 2; cpu++) {
		uint16_t kc = nds->keycnt[cpu];
		if (!(kc & (1u << 14))) continue;
		uint16_t mask = kc & 0x03FFu;
		uint16_t pressed = (uint16_t)(keys & 0x03FFu);
		bool hit = (kc & (1u << 15)) ? ((pressed & mask) == mask && mask != 0) : ((pressed & mask) != 0);
		if (hit) nds_irq_raise(nds, cpu, NDS_IRQ_KEYPAD);
	}
}

#define NDS_SCHED_DUAL_SLICE 256u

void nds_sched_set_max_step(bb_nds *nds, uint32_t max_step)
{
	if (nds) nds->sched_max_step = max_step;
}

static uint32_t arm7_local_elapsed(const bb_nds *nds)
{
	bool in_jit = false;
	uint64_t jit_el = nds_jit_active_elapsed(nds, 1, &in_jit);
	uint64_t el = (nds->arm7.cycles - nds->a7_step_start_cyc) + jit_el;
	if (!in_jit && el >= 2u) el -= 2u;
	return (uint32_t)(nds->a7_step_debt0 + el);
}

static uint32_t run_arm7_slice(bb_nds *nds, uint32_t budget_m)
{
	if (nds->arm7.halted) {
		nds->a7_debt = 0;
		return budget_m;
	}
	if (nds->a7_debt >= budget_m) {
		nds->a7_debt -= budget_m;
		return budget_m;
	}
	uint32_t debt0 = nds->a7_debt;
	uint32_t need = budget_m - debt0;
	nds->a7_debt = 0;
	nds->a7_step_start_cyc = nds->arm7.cycles;
	nds->a7_step_debt0 = debt0;
	nds->a7_yield_m = 0u;
	nds->running_cpu = 1u;
	uint64_t used = nds_jit_run_cpu(nds, 1, need);
	nds->running_cpu = 2u;
	if (nds->arm7.yield_req) {
		uint32_t tot = debt0 + (uint32_t)used;
		uint32_t ret = tot;
		if (nds->a7_yield_m > 0u && nds->a7_yield_m < ret)
			ret = nds->a7_yield_m;
		if (ret == 0u) ret = 1u;
		if (ret > budget_m) ret = budget_m;
		nds->a7_debt = (tot > ret) ? (tot - ret) : 0u;
		return ret;
	}
	if (nds->arm7.halted) {
		nds->a7_debt = 0;
		return budget_m;
	}
	if (used > need) nds->a7_debt = (uint32_t)(used - need);
	return budget_m;
}

void nds_sched_sync_peer(bb_nds *nds)
{
	if (!nds || !nds->in_arm9_step) return;
	bool in_jit = false;
	uint64_t jit_el = nds_jit_active_elapsed(nds, 0, &in_jit);
	uint64_t a9_elapsed = (nds->arm9.cycles - nds->a9_step_start_cyc) + jit_el;
	/* In the interpreter, bb_arm_step (+1) and load/store (+1) increment cycles before the bus call. */
	if (!in_jit && a9_elapsed >= 2u)
		a9_elapsed -= 2u;
	uint32_t target_m = (uint32_t)((nds->a9_step_debt0 + a9_elapsed) >> 1);
	if (target_m > nds->a9_step_budget_m) target_m = nds->a9_step_budget_m;
	if (target_m <= nds->a7_caught_up_m) return;

	if (nds->arm7.halted) {
		nds->a7_caught_up_m = target_m;
		nds->a7_debt = 0;
		return;
	}

	uint32_t left = target_m - nds->a7_caught_up_m;
	nds->in_arm9_step = false;
	while (left > 0 && !nds->arm7.halted) {
		uint32_t ran = run_arm7_slice(nds, left);
		nds->a7_caught_up_m += ran;
		left -= ran;
	}
	if (nds->arm7.halted && left > 0) {
		nds->a7_caught_up_m += left;
		nds->a7_debt = 0;
	}
	nds->running_cpu = 0u;
	nds->in_arm9_step = true;
}

void nds_sched_yield_cpu(bb_nds *nds, unsigned cpu_idx)
{
	if (!nds) return;
	if (cpu_idx == 1u && nds->running_cpu == 1u && !nds->spec_active) {
		uint32_t ym = arm7_local_elapsed(nds) + 1u;
		if (nds->a7_yield_m == 0u || ym < nds->a7_yield_m)
			nds->a7_yield_m = ym;
	}
	(cpu_idx == 0u ? &nds->arm9 : &nds->arm7)->yield_req = true;
}

void nds_sched_sync_devices(bb_nds *nds)
{
	if (!nds || nds->spec_active || nds->running_cpu >= 2u) return;
	uint32_t cur_m = 0;
	if (nds->running_cpu == 0u) {
		bool in_jit = false;
		uint64_t jit_el = nds_jit_active_elapsed(nds, 0, &in_jit);
		uint64_t el = (nds->arm9.cycles - nds->a9_step_start_cyc) + jit_el;
		if (!in_jit && el >= 2u) el -= 2u;
		cur_m = (uint32_t)((nds->a9_step_debt0 + el) >> 1);
	} else {
		cur_m = nds->a7_caught_up_m + arm7_local_elapsed(nds);
	}
	if (cur_m > nds->a9_step_budget_m) cur_m = nds->a9_step_budget_m;
	if (cur_m <= nds->dev_caught_up_m) return;
	uint32_t dt = cur_m - nds->dev_caught_up_m;
	nds->dev_caught_up_m = cur_m;
	nds_timers_defer(nds, dt);
	nds_spu_defer(nds, dt);
	nds->rtc_pending_m += dt;
}

uint32_t nds_sched_spec_elapsed_m(const bb_nds *nds, unsigned cpu_idx)
{
	if (!nds) return 0u;
	uint32_t cur_m;
	if (cpu_idx == 0u) {
		bool in_jit = false;
		uint64_t jit_el = nds_jit_active_elapsed(nds, 0, &in_jit);
		uint64_t el = (nds->arm9.cycles - nds->a9_step_start_cyc) + jit_el;
		if (!in_jit && el >= 2u) el -= 2u;
		cur_m = (uint32_t)((nds->a9_step_debt0 + el) >> 1);
	} else {
		cur_m = arm7_local_elapsed(nds);
	}
	if (cur_m > nds->a9_step_budget_m) cur_m = nds->a9_step_budget_m;
	return cur_m;
}

static void spec_undo_replay(bb_nds *nds)
{
	uint32_t *p = nds->spec_undo_ptr;
	while (p > nds->spec_undo) {
		p -= 2;
		uint32_t old_val = p[0];
		uint32_t tag_off = p[1];
		uint32_t off = tag_off & NDS_UNDO_OFF_MASK;
		switch (tag_off & NDS_UNDO_REG_MASK) {
		case NDS_UNDO_REG_MAIN:      nds_wr32(nds->main_ram + off, old_val); break;
		case NDS_UNDO_REG_PAL:       nds_wr32(nds->palette + off, old_val); break;
		case NDS_UNDO_REG_DTCM:      nds_wr32(nds->dtcm + off, old_val); break;
		case NDS_UNDO_REG_OAM:       nds_wr32(nds->oam + off, old_val); break;
		case NDS_UNDO_REG_ARM7_WRAM: nds_wr32(nds->arm7_wram + off, old_val); break;
		case NDS_UNDO_REG_ITCM:      nds_wr32(nds->itcm + off, old_val); break;
		case NDS_UNDO_REG_SWRAM:     nds_wr32(nds->swram + off, old_val); break;
		default: break;
		}
	}
	nds->spec_undo_ptr = nds->spec_undo;
	nds->spec_abort = false;
}

static bool try_speculative_slice(bb_nds *nds, uint32_t step)
{
	if (++nds->spec_epoch == 0u) {
		memset(nds->spec_r9, 0, sizeof(nds->spec_r9));
		memset(nds->spec_w9, 0, sizeof(nds->spec_w9));
		nds->spec_epoch = 1u;
	}
	/* Run lighter ARM7 FIRST so ARM7 I/O aborts discard zero ARM9 cycles! */
	bb_arm save_a7 = nds->arm7;
	uint32_t save_d7 = nds->a7_debt;
	uint16_t save_rcnt = nds->rcnt;
	uint16_t save_ds7 = nds->dispstat[1];
	uint32_t save_ime7 = nds->ime[1], save_ie7 = nds->ie[1], save_if7 = nds->if_reg[1];

	nds->a9_step_budget_m = step;
	nds->spec_undo_ptr = nds->spec_undo;
	nds->spec_undo_end = nds->spec_undo + NDS_SPEC_UNDO_MAX * 2u;
	nds->spec_active = true;
	nds->spec_abort = false;
	nds_jit_set_spec_mode(nds, nds->spec_epoch);

	if (nds->a7_debt >= step) {
		nds->a7_debt -= step;
	} else {
		uint32_t debt7 = nds->a7_debt;
		uint32_t need7 = step - debt7;
		nds->a7_debt = 0;
		nds->a7_step_start_cyc = nds->arm7.cycles;
		nds->a7_step_debt0 = debt7;
		nds->running_cpu = 1u;
		uint64_t used7 = nds_jit_run_cpu(nds, 1, need7);
		nds->running_cpu = 2u;
		if (used7 > need7) nds->a7_debt = (uint32_t)(used7 - need7);
	}

	if (nds->arm7.halted) nds->a7_debt = 0u;
	bool a7_ok = !nds->spec_abort && !nds->arm7.yield_req;
	if (!a7_ok) {
		nds->spec_active = false;
		nds_jit_set_spec_mode(nds, 0u);
		nds->spec_slices_abort++;
		spec_undo_replay(nds);
		nds->arm7 = save_a7;
		nds->a7_debt = save_d7;
		nds->rcnt = save_rcnt;
		nds->dispstat[1] = save_ds7;
		nds->ime[1] = save_ime7;
		nds->ie[1] = save_ie7;
		nds->if_reg[1] = save_if7;
		return false;
	}

	bb_arm save_a9 = nds->arm9;
	nds_math save_math = nds->math;
	uint32_t save_d9 = nds->a9_debt;
	uint16_t save_ds9 = nds->dispstat[0];
	uint32_t save_ime9 = nds->ime[0], save_ie9 = nds->ie[0], save_if9 = nds->if_reg[0];
	uint32_t save_pv0 = nds->pal_ver[0], save_pv1 = nds->pal_ver[1];
	uint32_t save_ov0 = nds->oam_ver[0], save_ov1 = nds->oam_ver[1];

	nds->spec_a7_undo_base = nds->spec_undo_ptr;
	if (nds->a9_debt >= step * 2u) {
		nds->a9_debt -= step * 2u;
	} else {
		uint32_t debt9 = nds->a9_debt;
		uint32_t need9 = step * 2u - debt9;
		nds->a9_debt = 0;
		nds->a9_step_start_cyc = nds->arm9.cycles;
		nds->a9_step_debt0 = debt9;
		nds->running_cpu = 0u;
		uint64_t used9 = nds_jit_run_cpu(nds, 0, need9);
		nds->running_cpu = 2u;
		if (used9 > need9) nds->a9_debt = (uint32_t)(used9 - need9);
	}

	nds->spec_active = false;
	nds_jit_set_spec_mode(nds, 0u);

	if (nds->arm9.halted) nds->a9_debt = 0u;
	if (!nds->spec_abort && !nds->arm9.yield_req) {
		/* Commit Main RAM dirty-page bits ONLY once the speculative slice succeeds. */
		for (const uint32_t *u = nds->spec_undo; u < nds->spec_undo_ptr; u += 2) {
			uint32_t tag_off = u[1];
			if ((tag_off & NDS_UNDO_REG_MASK) == NDS_UNDO_REG_MAIN)
				nds->rw_dirty_main[(tag_off & NDS_UNDO_OFF_MASK) >> 12] = 1u;
		}
		nds->spec_slices_ok++;
		return true;
	}
	nds->spec_slices_conflict++;
	spec_undo_replay(nds);
	nds->arm9 = save_a9;
	nds->arm7 = save_a7;
	nds->math = save_math;
	nds->a9_debt = save_d9;
	nds->a7_debt = save_d7;
	nds->rcnt = save_rcnt;
	nds->dispstat[0] = save_ds9;
	nds->dispstat[1] = save_ds7;
	nds->ime[0] = save_ime9; nds->ie[0] = save_ie9; nds->if_reg[0] = save_if9;
	nds->ime[1] = save_ime7; nds->ie[1] = save_ie7; nds->if_reg[1] = save_if7;
	nds->pal_ver[0] = save_pv0; nds->pal_ver[1] = save_pv1;
	nds->oam_ver[0] = save_ov0; nds->oam_ver[1] = save_ov1;
	return false;
}

bool nds_sched_try_spec_for_test(bb_nds *nds, uint32_t step)
{
	return nds && try_speculative_slice(nds, step);
}

static uint32_t run_lockstep_burst(bb_nds *nds, uint32_t max_cycles)
{
	uint32_t done = 0u;
	nds_jit_set_main_sync(nds, true);
	while (done < max_cycles && !nds->arm9.halted && !nds->arm7.halted
	       && !nds->spu.cap_active && !nds->spu.non_main_src) {
		nds->in_arm9_step = false;
		nds->a9_step_budget_m = 1u;
		nds->a7_caught_up_m = 0u;
		nds->dev_caught_up_m = 0u;
		if (nds->a9_debt >= 2u) {
			nds->a9_debt -= 2u;
		} else {
			uint32_t debt0 = nds->a9_debt;
			uint32_t need9 = 2u - debt0;
			nds->a9_debt = 0u;
			nds->a9_step_start_cyc = nds->arm9.cycles;
			nds->a9_step_debt0 = debt0;
			nds->in_arm9_step = true;
			nds->running_cpu = 0u;
			uint64_t used9 = nds_jit_run_cpu(nds, 0, need9);
			nds->running_cpu = 2u;
			nds->in_arm9_step = false;
			if (nds->arm9.yield_req) {
				uint32_t tot9 = debt0 + (uint32_t)used9;
				if (tot9 > 2u) nds->a9_debt = tot9 - 2u;
			} else if (nds->arm9.halted) {
				nds->a9_debt = 0u;
			} else if (used9 > need9) {
				nds->a9_debt = (uint32_t)(used9 - need9);
			}
		}
		if (nds->a7_caught_up_m == 0u)
			(void)run_arm7_slice(nds, 1u);
		if (nds->dev_caught_up_m == 0u) {
			if (nds->timer_active_mask) {
				nds->timer_pending_m++;
				if (nds->timer_pending_m >= nds->timer_next_irq_m)
					nds_timers_flush(nds);
			}
			if (nds->spu.soundcnt & (1u << 15))
				nds->spu.pending_m++;
			nds->rtc_pending_m++;
		}
		nds->master_cycles++;
		done++;
	}
	nds_jit_set_main_sync(nds, false);
	return done;
}

static void run_master_span(bb_nds *nds, uint32_t span)
{
	while (span > 0) {
		uint32_t step = span;
		if (nds->timer_active_mask) {
			uint32_t t_ev = nds_timers_next_event(nds);
			if (t_ev < step) step = t_ev;
		}
		bool spu_strict = nds->spu.cap_active || nds->spu.non_main_src;
		if (spu_strict) {
			nds_spu_flush(nds);
			uint32_t s_ev = nds_spu_next_event(nds);
			if (s_ev < step) step = s_ev;
		}
		if (nds->sched_max_step > 0 && step > nds->sched_max_step) {
			step = nds->sched_max_step;
		} else if (nds->arm9.halted && nds->arm7.halted) {
			nds->a9_debt = 0u;
			nds->a7_debt = 0u;
			nds->spec_backoff = 0u;
			nds->spec_fail_streak = 0u;
			nds_timers_defer(nds, step);
			nds_spu_defer(nds, step);
			if (spu_strict) nds_spu_flush(nds);
			nds->rtc_pending_m += step;
			nds->master_cycles += step;
			span -= step;
			continue;
		} else if (!nds->arm9.halted && !nds->arm7.halted) {
			uint32_t cap = nds->spec_slice ? nds->spec_slice : 32u;
			if (step > cap) step = cap;
		}

		/* Fast speculative dual-CPU slice: adaptive window (64..512), rolls back to tight
		 * 1-cycle lockstep burst on shared-page/SPU-page conflict, I/O, SMC, or IRQ. */
		if (nds->arm9.halted || nds->arm7.halted) {
			nds->spec_backoff = 0u;
			nds->spec_fail_streak = 0u;
		} else if (step > 1u && nds->sched_max_step == 0u) {
			if (nds->spec_backoff > 0u && !spu_strict) {
				uint32_t n = nds->spec_backoff < step ? nds->spec_backoff : step;
				uint32_t ran = run_lockstep_burst(nds, n);
				nds->spec_backoff = (uint16_t)(nds->spec_backoff - ran);
				span -= ran;
				continue;
			} else if (nds->spec_backoff > 0u) {
				nds->spec_backoff--;
				step = 1u;
			} else if (!nds->arm9.irq_line && !nds->arm7.irq_line
			           && !nds->arm9.fiq_line && !nds->arm7.fiq_line
			           && try_speculative_slice(nds, step)) {
				nds->spec_fail_streak = 0u;
				nds->spec_backoff = 0u;
				if (nds->spec_slice < NDS_SCHED_DUAL_SLICE)
					nds->spec_slice = (uint16_t)(nds->spec_slice << 1);
				nds_timers_defer(nds, step);
				nds_spu_defer(nds, step);
				if (spu_strict) nds_spu_flush(nds);
				nds->rtc_pending_m += step;
				nds->master_cycles += step;
				span -= step;
				continue;
			} else {
				if (!nds->arm9.irq_line && !nds->arm7.irq_line
				    && !nds->arm9.fiq_line && !nds->arm7.fiq_line) {
					if (nds->spec_slice > 32u) nds->spec_slice >>= 1;
					if (nds->spec_fail_streak < 3u) nds->spec_fail_streak++;
					nds->spec_backoff = (uint16_t)(2u << (nds->spec_fail_streak - 1u));
				}
				step = 1u;
			}
		}

		uint32_t a9_target = step;
		bool a9_was_halted = nds->arm9.halted;
		nds->in_arm9_step = false;
		nds->a9_step_budget_m = step;
		nds->a7_caught_up_m = 0;
		nds->dev_caught_up_m = 0;
		if (nds->arm9.halted) {
			nds->a9_debt = 0;
		} else if (nds->a9_debt >= step * 2u) {
			nds->a9_debt -= step * 2u;
		} else {
			uint32_t debt0 = nds->a9_debt;
			uint32_t need9 = step * 2u - debt0;
			nds->a9_debt = 0;
			nds->a9_step_start_cyc = nds->arm9.cycles;
			nds->a9_step_debt0 = debt0;
			nds->a9_step_budget_m = step;
			nds->in_arm9_step = true;
			nds->running_cpu = 0u;
			nds_jit_set_main_sync(nds, !nds->arm7.halted);
			uint64_t used9 = nds_jit_run_cpu(nds, 0, need9);
			nds_jit_set_main_sync(nds, false);
			nds->running_cpu = 2u;
			nds->in_arm9_step = false;
			if (nds->arm9.yield_req) {
				uint32_t tot9 = debt0 + (uint32_t)used9;
				uint32_t ran_m = tot9 >> 1;
				if (ran_m < nds->a7_caught_up_m + 1u) ran_m = nds->a7_caught_up_m + 1u;
				if (ran_m < a9_target) {
					a9_target = ran_m;
					if (tot9 > ran_m * 2u) nds->a9_debt = tot9 - ran_m * 2u;
				} else if (tot9 > a9_target * 2u) {
					nds->a9_debt = tot9 - a9_target * 2u;
				}
			} else if (nds->arm9.halted) {
				nds->a9_debt = 0;
			} else if (used9 > need9) {
				nds->a9_debt = (uint32_t)(used9 - need9);
			}
		}

		uint32_t actual = a9_target;
		if (nds->a7_caught_up_m < a9_target) {
			uint32_t rem7 = a9_target - nds->a7_caught_up_m;
			uint32_t ran7 = run_arm7_slice(nds, rem7);
			actual = nds->a7_caught_up_m + ran7;
			if (actual < a9_target && !a9_was_halted && !nds->arm9.halted)
				nds->a9_debt += (a9_target - actual) * 2u;
		}

		if (actual > nds->dev_caught_up_m) {
			uint32_t rem_dev = actual - nds->dev_caught_up_m;
			nds_timers_defer(nds, rem_dev);
			nds_spu_defer(nds, rem_dev);
			if (spu_strict) nds_spu_flush(nds);
			nds->rtc_pending_m += rem_dev;
		}
		nds->master_cycles += actual;
		span -= actual;
	}
}

static void start_scanline(bb_nds *nds, unsigned y)
{
	nds->vcount = (uint16_t)y;
	for (unsigned cpu = 0; cpu < 2; cpu++) {
		nds->dispstat[cpu] &= (uint16_t)~(1u << 1);   /* clear HBlank */
		if (y == NDS_SCANLINES_VIS) {
			nds->dispstat[cpu] |= (1u << 0);          /* set VBlank */
			if (nds->dispstat[cpu] & (1u << 3))
				nds_irq_raise(nds, cpu, NDS_IRQ_VBLANK);
		} else if (y == NDS_SCANLINES_TOTAL - 1u) {
			nds->dispstat[cpu] &= (uint16_t)~(1u << 0); /* VBlank flag clears on line 262 */
		}
		unsigned lyc = ((nds->dispstat[cpu] >> 8) & 0xFFu) | ((nds->dispstat[cpu] & 0x80u) << 1);
		if (y == lyc) {
			nds->dispstat[cpu] |= (1u << 2);
			if (nds->dispstat[cpu] & (1u << 5))
				nds_irq_raise(nds, cpu, NDS_IRQ_VCOUNT);
		} else {
			nds->dispstat[cpu] &= (uint16_t)~(1u << 2);
		}
	}
	if (y == 0)
		nds_ppu_vblank_latch(nds);
	if (y == NDS_SCANLINES_VIS) {
		nds_ppu_vblank_end_capture(nds);
		nds_gpu3d_vblank_swap(nds);
		nds_dma_trigger(nds, 0, NDS_DMA_TRIG_VBLANK);
		nds_dma_trigger(nds, 1, NDS_DMA_TRIG_VBLANK);
	}
	if (y < NDS_SCANLINES_VIS)
		nds_dma_trigger(nds, 0, NDS_DMA_TRIG_DISPLAY);
}

static void start_hblank(bb_nds *nds, unsigned y)
{
	if (y < NDS_SCANLINES_VIS && !nds->skip_video) {
		if (nds->gpu2d_defer && nds->gpu2d_on_hblank)
			nds->gpu2d_on_hblank(nds, y);
		else
			nds_ppu_render_scanline(nds, y);
	}
	for (unsigned cpu = 0; cpu < 2; cpu++) {
		nds->dispstat[cpu] |= (1u << 1);   /* set HBlank */
		if (nds->dispstat[cpu] & (1u << 4))
			nds_irq_raise(nds, cpu, NDS_IRQ_HBLANK);
	}
	if (y < NDS_SCANLINES_VIS)
		nds_dma_trigger(nds, 0, NDS_DMA_TRIG_HBLANK);
	if (nds->gpu3d && (nds->ie[0] & NDS_IRQ_GXFIFO))
		nds_gpu3d_check_irq(nds);
}

void nds_sched_step_master(bb_nds *nds, uint32_t cycles)
{
	nds_spu_sync_state(nds);
	nds_timers_recompute(nds);
	while (cycles > 0u) {
		if (nds->sched_phase == 0u) {
			start_scanline(nds, nds->sched_line);
			nds->sched_phase = 1u;
		}
		if (nds->sched_phase == 1u) {
			uint32_t rem = NDS_CYCLES_VISIBLE - nds->sched_line_cyc;
			uint32_t run = (cycles < rem) ? cycles : rem;
			run_master_span(nds, run);
			nds->sched_line_cyc = (uint16_t)(nds->sched_line_cyc + run);
			cycles -= run;
			if (nds->sched_line_cyc >= NDS_CYCLES_VISIBLE) {
				start_hblank(nds, nds->sched_line);
				nds->sched_phase = 2u;
			}
			continue;
		}
		uint32_t rem = (NDS_CYCLES_VISIBLE + NDS_CYCLES_HBLANK) - nds->sched_line_cyc;
		uint32_t run = (cycles < rem) ? cycles : rem;
		run_master_span(nds, run);
		nds->sched_line_cyc = (uint16_t)(nds->sched_line_cyc + run);
		cycles -= run;
		if (nds->sched_line_cyc >= NDS_CYCLES_VISIBLE + NDS_CYCLES_HBLANK) {
			nds_spu_flush(nds);
			nds->sched_line_cyc = 0u;
			nds->sched_phase = 0u;
			nds->sched_line++;
			if (nds->sched_line >= NDS_SCANLINES_TOTAL) {
				nds->sched_line = 0u;
				nds->frame_count++;
			}
		}
	}
	nds_timers_flush(nds);
	nds_spu_flush(nds);
	nds_rtc_flush(nds);
}

void bb_nds_run_frame(bb_nds *nds)
{
	if (nds->sched_phase != 0u || nds->sched_line != 0u || nds->sched_line_cyc != 0u) {
		nds_sched_step_master(nds, NDS_SCANLINES_TOTAL * (NDS_CYCLES_VISIBLE + NDS_CYCLES_HBLANK));
		return;
	}
	nds_spu_sync_state(nds);
	nds_timers_recompute(nds);
	for (unsigned y = 0; y < NDS_SCANLINES_TOTAL; y++) {
		start_scanline(nds, y);
		run_master_span(nds, NDS_CYCLES_VISIBLE);
		start_hblank(nds, y);
		run_master_span(nds, NDS_CYCLES_HBLANK);
	}
	nds_timers_flush(nds);
	nds_spu_flush(nds);
	nds_rtc_flush(nds);
	nds->frame_count++;
}

const uint16_t *bb_nds_top_fb(const bb_nds *nds)
{
	/* GBATEK POWCNT1 bit 15: 1 = Engine A on top screen, 0 = Engine B on top screen. */
	return (nds->powcnt1 & (1u << 15)) ? nds->ppu[0].fb : nds->ppu[1].fb;
}

const uint16_t *bb_nds_bottom_fb(const bb_nds *nds)
{
	return (nds->powcnt1 & (1u << 15)) ? nds->ppu[1].fb : nds->ppu[0].fb;
}

uint32_t bb_nds_frame_count(const bb_nds *nds) { return nds->frame_count; }
uint32_t bb_nds_read_main_ram32(const bb_nds *nds, uint32_t off) { return nds_rd32(nds->main_ram + (off & (NDS_MAIN_RAM_MASK & ~3u))); }
void bb_nds_write_main_ram32(bb_nds *nds, uint32_t off, uint32_t v)
{
	uint32_t a = off & (NDS_MAIN_RAM_MASK & ~3u);
	if (nds->smc_main[a >> 12] & NDS_SMC_BIT_SPU)
		nds_spu_flush(nds);
	nds_wr32(nds->main_ram + a, v);
	nds->rw_dirty_main[a >> 12] = 1u;
	if (nds->smc_main[a >> 12] & NDS_SMC_BIT_CODE)
		nds_jit_smc_hit(nds, NDS_SMC_REG_MAIN, a);
}
void bb_nds_set_skip_video(bb_nds *nds, bool skip) { if (nds) nds->skip_video = skip; }
size_t bb_nds_audio_read(bb_nds *nds, int16_t *dst_stereo, size_t max_frames)
{
	return nds_spu_read_samples(nds, dst_stereo, max_frames);
}
void bb_nds_audio_clear(bb_nds *nds) { nds_spu_clear_ring(nds); }

static uint32_t fnv_mix(uint32_t h, const void *data, size_t len)
{
	const uint8_t *p = data;
	for (size_t i = 0; i < len; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static uint32_t hash_cpu_state(const bb_arm *c)
{
	uint32_t h = 2166136261u;
	h = fnv_mix(h, c->r, sizeof(c->r));
	h = fnv_mix(h, &c->cpsr, sizeof(c->cpsr));
	h = fnv_mix(h, c->spsr, sizeof(c->spsr));
	h = fnv_mix(h, c->usr_r8_12, sizeof(c->usr_r8_12));
	h = fnv_mix(h, c->fiq_r8_12, sizeof(c->fiq_r8_12));
	h = fnv_mix(h, c->bank_r13_14, sizeof(c->bank_r13_14));
	h = fnv_mix(h, &c->vector_base, sizeof(c->vector_base));
	uint8_t flags = (uint8_t)((c->irq_line ? 1u : 0u) | (c->fiq_line ? 2u : 0u) | (c->halted ? 4u : 0u));
	return fnv_mix(h, &flags, 1u);
}

void bb_nds_digest_state(const bb_nds *nds, bb_nds_digest *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!nds) return;
	if (nds->timer_pending_m || nds->spu.pending_m || nds->rtc_pending_m) {
		bb_nds *m = (bb_nds *)nds;
		nds_timers_flush(m);
		nds_spu_flush(m);
		nds_rtc_flush(m);
	}
	out->cpu9_hash = hash_cpu_state(&nds->arm9);
	out->cpu7_hash = hash_cpu_state(&nds->arm7);

	uint32_t sh = 2166136261u;
	sh = fnv_mix(sh, nds->timer, sizeof(nds->timer));
	sh = fnv_mix(sh, nds->ime, sizeof(nds->ime));
	sh = fnv_mix(sh, nds->ie, sizeof(nds->ie));
	sh = fnv_mix(sh, nds->if_reg, sizeof(nds->if_reg));
	sh = fnv_mix(sh, nds->dispstat, sizeof(nds->dispstat));
	sh = fnv_mix(sh, &nds->vcount, sizeof(nds->vcount));
	sh = fnv_mix(sh, &nds->wramcnt, sizeof(nds->wramcnt));
	sh = fnv_mix(sh, &nds->exmemcnt, sizeof(nds->exmemcnt));
	sh = fnv_mix(sh, &nds->ipc, sizeof(nds->ipc));
	sh = fnv_mix(sh, nds->dma, sizeof(nds->dma));
	sh = fnv_mix(sh, &nds->cp15, sizeof(nds->cp15));
	sh = fnv_mix(sh, &nds->a9_debt, sizeof(nds->a9_debt));
	sh = fnv_mix(sh, &nds->a7_debt, sizeof(nds->a7_debt));
	out->sys_hash = sh;

	uint32_t rh = 2166136261u;
	rh = fnv_mix(rh, nds->main_ram, sizeof(nds->main_ram));
	rh = fnv_mix(rh, nds->swram, sizeof(nds->swram));
	rh = fnv_mix(rh, nds->arm7_wram, sizeof(nds->arm7_wram));
	rh = fnv_mix(rh, nds->itcm, sizeof(nds->itcm));
	rh = fnv_mix(rh, nds->dtcm, sizeof(nds->dtcm));
	out->ram_hash = rh;

	out->arm9_cycles = nds->arm9.cycles;
	out->arm7_cycles = nds->arm7.cycles;
	out->arm9_insns = nds->arm9.instructions;
	out->arm7_insns = nds->arm7.instructions;
	out->master_cycles = nds->master_cycles;
}
