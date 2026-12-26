/* Nintendo DS DMA controller (4 channels per CPU, 16/32-bit, start modes, ARM9 DMAxFILL).
 * GPL-2.0-or-later. Written from GBATEK "DS DMA Transfers". */
#include <string.h>
#include "nds_internal.h"

void nds_dma_reset(bb_nds *nds)
{
	memset(nds->dma, 0, sizeof(nds->dma));
}

static uint32_t decode_len(unsigned cpu_idx, unsigned ch, uint32_t cnt)
{
	if (cpu_idx == 0) {
		uint32_t n = cnt & 0x1FFFFFu;
		return n ? n : 0x200000u;
	}
	if (ch == 3) {
		uint32_t n = cnt & 0xFFFFu;
		return n ? n : 0x10000u;
	}
	uint32_t n = cnt & 0x3FFFu;
	return n ? n : 0x4000u;
}

static unsigned decode_mode(unsigned cpu_idx, uint32_t cnt)
{
	if (cpu_idx == 0) {
		switch ((cnt >> 27) & 7u) {
		case 0: return NDS_DMA_TRIG_IMMEDIATE;
		case 1: return NDS_DMA_TRIG_VBLANK;
		case 2: return NDS_DMA_TRIG_HBLANK;
		case 3: return NDS_DMA_TRIG_DISPLAY;
		case 5: return NDS_DMA_TRIG_CARD;
		case 7: return NDS_DMA_TRIG_GXFIFO;
		default: return 0xFFu;
		}
	}
	switch ((cnt >> 28) & 3u) {
	case 0: return NDS_DMA_TRIG_IMMEDIATE;
	case 1: return NDS_DMA_TRIG_VBLANK;
	case 2: return NDS_DMA_TRIG_CARD;
	default: return 0xFFu;
	}
}

static int32_t addr_delta(unsigned ctrl, uint32_t step)
{
	if (ctrl == 0 || ctrl == 3) return (int32_t)step;
	if (ctrl == 1) return -(int32_t)step;
	return 0;
}

static void run_channel(bb_nds *nds, unsigned cpu_idx, unsigned ch, unsigned trig)
{
	nds_dma_ch *d = &nds->dma[cpu_idx][ch];
	bool wide = (d->cnt & (1u << 26)) != 0;
	uint32_t step = wide ? 4u : 2u;
	int32_t ds = addr_delta((d->cnt >> 23) & 3u, step);
	int32_t dd = addr_delta((d->cnt >> 21) & 3u, step);
	bool repeat = (d->cnt & (1u << 25)) != 0 && trig != NDS_DMA_TRIG_IMMEDIATE && trig != NDS_DMA_TRIG_GXFIFO;
	uint32_t count = d->cur_len;

	if (trig == NDS_DMA_TRIG_CARD) {
		/* Cartridge DMA triggers per word-ready DRQ; repeat channels drain the whole block. */
		for (;;) {
			uint32_t prev_pos = nds->cart.block_pos;
			uint32_t done = 0;
			count = d->cur_len;
			while (done < count && nds->cart.word_ready) {
				uint32_t v = (cpu_idx == 0) ? nds_arm9_read32(nds, d->cur_sad) : nds_arm7_read32(nds, d->cur_sad);
				if (cpu_idx == 0) nds_arm9_write32(nds, d->cur_dad, v);
				else nds_arm7_write32(nds, d->cur_dad, v);
				d->cur_sad = (uint32_t)((int32_t)d->cur_sad + ds);
				d->cur_dad = (uint32_t)((int32_t)d->cur_dad + dd);
				done++;
			}
			if (d->cnt & (1u << 30))
				nds_irq_raise(nds, cpu_idx, NDS_IRQ_DMA0 << ch);
			if (nds->running_cpu == cpu_idx)
				(cpu_idx == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
			if (repeat) {
				d->cur_len = decode_len(cpu_idx, ch, d->cnt);
				if (((d->cnt >> 21) & 3u) == 3u)
					d->cur_dad = d->dad;
				if (!nds->cart.word_ready || !d->active || nds->cart.block_pos == prev_pos)
					break;
			} else {
				d->cnt &= ~(1u << 31);
				d->active = false;
				break;
			}
		}
		return;
	} else if (wide) {
		for (uint32_t i = 0; i < count; i++) {
			uint32_t v = (cpu_idx == 0) ? nds_arm9_read32(nds, d->cur_sad) : nds_arm7_read32(nds, d->cur_sad);
			if (cpu_idx == 0) nds_arm9_write32(nds, d->cur_dad, v);
			else nds_arm7_write32(nds, d->cur_dad, v);
			d->cur_sad = (uint32_t)((int32_t)d->cur_sad + ds);
			d->cur_dad = (uint32_t)((int32_t)d->cur_dad + dd);
		}
	} else {
		for (uint32_t i = 0; i < count; i++) {
			uint16_t v = (cpu_idx == 0) ? nds_arm9_read16(nds, d->cur_sad) : nds_arm7_read16(nds, d->cur_sad);
			if (cpu_idx == 0) nds_arm9_write16(nds, d->cur_dad, v);
			else nds_arm7_write16(nds, d->cur_dad, v);
			d->cur_sad = (uint32_t)((int32_t)d->cur_sad + ds);
			d->cur_dad = (uint32_t)((int32_t)d->cur_dad + dd);
		}
	}

	if (d->cnt & (1u << 30))
		nds_irq_raise(nds, cpu_idx, NDS_IRQ_DMA0 << ch);
	if (nds->running_cpu == cpu_idx)
		(cpu_idx == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;

	if (repeat) {
		d->cur_len = decode_len(cpu_idx, ch, d->cnt);
		if (((d->cnt >> 21) & 3u) == 3u)
			d->cur_dad = d->dad;
	} else {
		d->cnt &= ~(1u << 31);
		d->active = false;
	}
}

void nds_dma_trigger(bb_nds *nds, unsigned cpu_idx, unsigned trig)
{
	for (unsigned ch = 0; ch < 4; ch++) {
		nds_dma_ch *d = &nds->dma[cpu_idx][ch];
		if (!d->active) continue;
		if (decode_mode(cpu_idx, d->cnt) == trig)
			run_channel(nds, cpu_idx, ch, trig);
	}
}

uint32_t nds_dma_read(const bb_nds *nds, unsigned cpu_idx, unsigned ch, unsigned reg)
{
	if (ch >= 4) return 0;
	const nds_dma_ch *d = &nds->dma[cpu_idx][ch];
	if (reg == 0) return d->sad;
	if (reg == 1) return d->dad;
	if (reg == 2) return d->cnt;
	return d->fill;
}

void nds_dma_write(bb_nds *nds, unsigned cpu_idx, unsigned ch, unsigned reg, uint32_t val)
{
	if (ch >= 4) return;
	nds_dma_ch *d = &nds->dma[cpu_idx][ch];
	if (reg == 0) { d->sad = val & (cpu_idx == 0 ? 0x0FFFFFFFu : 0x07FFFFFFu); return; }
	if (reg == 1) { d->dad = val & (cpu_idx == 0 ? 0x0FFFFFFFu : 0x07FFFFFFu); return; }
	if (reg == 3) { d->fill = val; return; }
	bool was_on = (d->cnt & (1u << 31)) != 0;
	bool now_on = (val & (1u << 31)) != 0;
	d->cnt = val;
	d->active = now_on;
	if (!was_on && now_on) {
		d->cur_sad = d->sad;
		d->cur_dad = d->dad;
		d->cur_len = decode_len(cpu_idx, ch, val);
		if (decode_mode(cpu_idx, val) == NDS_DMA_TRIG_IMMEDIATE)
			run_channel(nds, cpu_idx, ch, NDS_DMA_TRIG_IMMEDIATE);
		else if (decode_mode(cpu_idx, val) == NDS_DMA_TRIG_CARD && nds->cart.word_ready)
			run_channel(nds, cpu_idx, ch, NDS_DMA_TRIG_CARD);
		else if (decode_mode(cpu_idx, val) == NDS_DMA_TRIG_GXFIFO)
			run_channel(nds, cpu_idx, ch, NDS_DMA_TRIG_GXFIFO);
	}
}
