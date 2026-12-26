/* Nintendo DS timers (4 per CPU, 33.513982 MHz bus clock, prescalers and cascade).
 * GPL-2.0-or-later. Written from GBATEK "DS Timers". */
#include <string.h>
#include "nds_internal.h"

static const uint8_t prescaler_shift[4] = { 0u, 6u, 8u, 10u };

void nds_timers_recompute(bb_nds *nds)
{
	uint8_t mask = 0u;
	uint32_t best = UINT32_MAX;
	for (unsigned cpu = 0; cpu < 2u; cpu++) {
		for (unsigned ch = 0; ch < 4u; ch++) {
			const nds_timer *t = &nds->timer[cpu][ch];
			if (!(t->cnt & 0x80u)) continue;
			if (ch > 0u && (t->cnt & 0x04u)) continue; /* cascade: driven by previous timer */
			mask |= (uint8_t)(1u << (cpu * 4u + ch));
			bool has_irq = (t->cnt & 0x40u) != 0;
			bool feeds = (ch + 1u < 4u) && ((nds->timer[cpu][ch + 1u].cnt & 0x84u) == 0x84u);
			if (!has_irq && !feeds) continue;
			uint8_t sh = prescaler_shift[t->cnt & 3u];
			uint32_t to_ovf = 0x10000u - t->counter;
			uint64_t rem = ((uint64_t)to_ovf << sh) - t->sub_cycles;
			if (rem == 0u) rem = 1u;
			if (rem < best) best = (uint32_t)rem;
		}
	}
	nds->timer_active_mask = mask;
	nds->timer_next_irq_m = best;
}

void nds_timers_reset(bb_nds *nds)
{
	memset(nds->timer, 0, sizeof(nds->timer));
	nds->timer_active_mask = 0u;
	nds->timer_next_irq_m = UINT32_MAX;
	nds->timer_pending_m = 0u;
}

static void timer_add_ticks(bb_nds *nds, unsigned cpu_idx, unsigned ch, uint32_t ticks)
{
	while (ch < 4 && ticks > 0) {
		nds_timer *t = &nds->timer[cpu_idx][ch];
		uint32_t to_ovf = 0x10000u - t->counter;
		if (ticks < to_ovf) {
			t->counter = (uint16_t)(t->counter + ticks);
			return;
		}
		ticks -= to_ovf;
		uint32_t period = 0x10000u - t->reload;
		uint32_t overflows = 1u + (ticks / period);
		t->counter = (uint16_t)(t->reload + (ticks % period));
		if (t->cnt & (1u << 6))
			nds_irq_raise(nds, cpu_idx, NDS_IRQ_TIMER0 << ch);
		/* Cascade to next timer if it is enabled and in count-up mode. */
		if (ch + 1u < 4u) {
			nds_timer *next = &nds->timer[cpu_idx][ch + 1u];
			if ((next->cnt & 0x84u) == 0x84u) {
				ch++;
				ticks = overflows;
				continue;
			}
		}
		return;
	}
}

void nds_timers_step(bb_nds *nds, uint32_t master_cycles)
{
	uint8_t mask = nds->timer_active_mask;
	if (mask == 0u || master_cycles == 0u) return;
	for (uint32_t m = mask; m; m &= m - 1u) {
		unsigned idx = (unsigned)__builtin_ctz(m);
		unsigned cpu = idx >> 2, ch = idx & 3u;
		nds_timer *t = &nds->timer[cpu][ch];
		uint8_t sh = prescaler_shift[t->cnt & 3u];
		uint32_t total = t->sub_cycles + master_cycles;
		uint32_t ticks = total >> sh;
		t->sub_cycles = total & ((1u << sh) - 1u);
		if (ticks > 0u)
			timer_add_ticks(nds, cpu, ch, ticks);
	}
	nds_timers_recompute(nds);
}

void nds_timers_defer(bb_nds *nds, uint32_t master_cycles)
{
	if (nds->timer_active_mask == 0u) return;
	nds->timer_pending_m += master_cycles;
	if (nds->timer_pending_m >= nds->timer_next_irq_m)
		nds_timers_flush(nds);
}

void nds_timers_flush(bb_nds *nds)
{
	uint32_t m = nds->timer_pending_m;
	if (m == 0u) return;
	nds->timer_pending_m = 0u;
	nds_timers_step(nds, m);
}

uint32_t nds_timers_next_event(const bb_nds *nds)
{
	if (nds->timer_next_irq_m == UINT32_MAX) return NDS_CYCLES_SCANLINE;
	uint32_t rem = (nds->timer_next_irq_m > nds->timer_pending_m)
	             ? (nds->timer_next_irq_m - nds->timer_pending_m) : 1u;
	return rem < NDS_CYCLES_SCANLINE ? rem : NDS_CYCLES_SCANLINE;
}

uint16_t nds_timer_read(const bb_nds *nds, unsigned cpu_idx, unsigned ch, bool high)
{
	if (ch >= 4) return 0;
	return high ? nds->timer[cpu_idx][ch].cnt : nds->timer[cpu_idx][ch].counter;
}

void nds_timer_write(bb_nds *nds, unsigned cpu_idx, unsigned ch, bool high, uint16_t val)
{
	if (ch >= 4) return;
	nds_sched_sync_devices(nds);
	nds_timers_flush(nds);
	nds_timer *t = &nds->timer[cpu_idx][ch];
	if (!high) {
		t->reload = val;
		return;
	}
	bool was_on = (t->cnt & 0x80u) != 0;
	bool now_on = (val & 0x80u) != 0;
	t->cnt = (uint16_t)(val & (ch == 0 ? 0x00C3u : 0x00C7u));
	if (!was_on && now_on) {
		t->counter = t->reload;
		t->sub_cycles = 0;
	}
	nds_timers_recompute(nds);
	nds_sched_yield_cpu(nds, cpu_idx);
}
