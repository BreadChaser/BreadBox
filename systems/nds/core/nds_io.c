/* Nintendo DS I/O registers, interrupts, ARM9 hardware math unit, and ARM7 SPI/touch.
 * GPL-2.0-or-later. Written from GBATEK I/O Map, Math, Interrupts and SPI/TSC2046 sections. */
#include <string.h>
#include "nds_internal.h"

/* ---- Interrupt controller -------------------------------------------------- */
void nds_irq_update(bb_nds *nds, unsigned cpu_idx)
{
	bool pending = (nds->ie[cpu_idx] & nds->if_reg[cpu_idx]) != 0;
	bb_arm *cpu = cpu_idx == 0 ? &nds->arm9 : &nds->arm7;
	/* GBATEK: Halt / CP15 WFI wakes whenever (IE & IF) != 0, even if IME == 0. */
	if (pending) {
		if (cpu_idx == 1u && cpu->halted && nds->in_arm9_step)
			nds_sched_sync_peer(nds);
		cpu->halted = false;
	}
	cpu->irq_line = (nds->ime[cpu_idx] & 1u) != 0 && pending;
}

void nds_irq_raise(bb_nds *nds, unsigned cpu_idx, uint32_t mask)
{
	nds->if_reg[cpu_idx] |= mask;
	nds_irq_update(nds, cpu_idx);
	if (nds->running_cpu < 2u && nds->running_cpu != cpu_idx)
		nds_sched_yield_cpu(nds, nds->running_cpu);
}

/* ---- ARM9 hardware divider & square root (GBATEK: DS Maths) ---------------- */
void nds_math_reset(nds_math *m)
{
	memset(m, 0, sizeof(*m));
}

static void math_compute_div(nds_math *m)
{
	unsigned mode = m->divcnt & 3u;
	m->divcnt &= (uint16_t)~(1u << 14);
	int64_t num = (mode == 0) ? (int64_t)(int32_t)m->div_num : m->div_num;
	int64_t den = (mode == 0 || mode == 1) ? (int64_t)(int32_t)m->div_den : m->div_den;
	if (den == 0) {
		m->divcnt |= (1u << 14);
		if (mode == 0) {
			uint32_t q = num < 0 ? 1u : 0xFFFFFFFFu;
			uint32_t hi = num < 0 ? 0xFFFFFFFFu : 0u;
			m->div_res = (int64_t)(((uint64_t)hi << 32) | q);
		} else {
			m->div_res = num < 0 ? 1 : -1;
		}
		m->div_rem = num;
		return;
	}
	if (mode == 0 && num == INT32_MIN && den == -1) {
		m->div_res = (int64_t)(int32_t)INT32_MIN;
		m->div_rem = 0;
		return;
	}
	if (mode != 0 && num == INT64_MIN && den == -1) {
		m->div_res = INT64_MIN;
		m->div_rem = 0;
		return;
	}
	m->div_res = num / den;
	m->div_rem = num % den;
}

static uint32_t isqrt64(uint64_t n)
{
	uint64_t res = 0, bit = 1ULL << 62;
	while (bit > n) bit >>= 2;
	while (bit) {
		if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
		else res >>= 1;
		bit >>= 2;
	}
	return (uint32_t)res;
}

static void math_compute_sqrt(nds_math *m)
{
	uint64_t v = (m->sqrtcnt & 1u) ? m->sqrt_param : (uint32_t)m->sqrt_param;
	m->sqrt_res = isqrt64(v);
}

/* ---- Single-halfword / word helpers for clean byte/half/word IO ------------ */
static uint32_t read32_reg(bb_nds *nds, unsigned cpu, uint32_t off)
{
	/* PPU Engine A (0x000..0x06F) and Engine B (0x1000..0x106F), ARM9 only */
	if (cpu == 0 && off < 0x70u && off != 0x04u)
		return nds_ppu_read_reg(nds, 0, off, 4);
	if (cpu == 0 && off >= 0x1000u && off < 0x1070u)
		return nds_ppu_read_reg(nds, 1, off - 0x1000u, 4);
	if (off == 0x04u)
		return (uint32_t)nds->dispstat[cpu] | ((uint32_t)nds->vcount << 16);
	if (off >= 0xB0u && off < 0xE0u) {
		unsigned d = off - 0xB0u;
		return nds_dma_read(nds, cpu, d / 12u, (d % 12u) / 4u);
	}
	if (cpu == 0 && off >= 0xE0u && off < 0xF0u)
		return nds_dma_read(nds, 0, (off - 0xE0u) / 4u, 3);
	if (off >= 0x100u && off < 0x110u) {
		nds_sched_sync_devices(nds);
		nds_timers_flush(nds);
		unsigned ch = (off - 0x100u) / 4u;
		return (uint32_t)nds_timer_read(nds, cpu, ch, false)
		     | ((uint32_t)nds_timer_read(nds, cpu, ch, true) << 16);
	}
	switch (off) {
	case 0x130u: return (uint32_t)nds->keyinput | ((uint32_t)nds->keycnt[cpu] << 16);
	case 0x134u: return cpu == 1 ? ((uint32_t)nds->rcnt | ((uint32_t)nds->extkeyin << 16)) : 0;
	case 0x138u:
		if (cpu == 1) { nds_sched_sync_devices(nds); nds_rtc_flush(nds); return nds_rtc_read(nds); }
		return 0;
	case 0x180u: return nds_ipc_read_sync(nds, cpu);
	case 0x184u: return nds_ipc_read_fifocnt(nds, cpu);
	case 0x1A0u: case 0x1A4u: case 0x1A8u: case 0x1ACu:
		return nds_cart_read_io(nds, cpu, 0x04000000u + off, 4);
	case 0x1C0u: return cpu == 1 ? ((uint32_t)nds->spi.cnt | ((uint32_t)nds->spi.data << 16)) : 0;
	case 0x204u: return nds->exmemcnt;
	case 0x208u: return nds->ime[cpu];
	case 0x210u: return nds->ie[cpu];
	case 0x214u: return nds->if_reg[cpu];
	case 0x240u:
		if (cpu == 1) {
			uint8_t vstat = (((nds->vram.cnt[VRAM_C] & 0x87u) == 0x82u) ? 1u : 0u)
			              | (((nds->vram.cnt[VRAM_D] & 0x87u) == 0x82u) ? 2u : 0u);
			return (uint32_t)vstat | ((uint32_t)(nds->wramcnt & 3u) << 8);
		}
		return (uint32_t)nds->vram.cnt[VRAM_A]
		     | ((uint32_t)nds->vram.cnt[VRAM_B] << 8)
		     | ((uint32_t)nds->vram.cnt[VRAM_C] << 16)
		     | ((uint32_t)nds->vram.cnt[VRAM_D] << 24);
	case 0x244u:
		return cpu == 0 ? ((uint32_t)nds->vram.cnt[VRAM_E]
		                 | ((uint32_t)nds->vram.cnt[VRAM_F] << 8)
		                 | ((uint32_t)nds->vram.cnt[VRAM_G] << 16)
		                 | ((uint32_t)(nds->wramcnt & 3u) << 24)) : 0;
	case 0x248u:
		return cpu == 0 ? ((uint32_t)nds->vram.cnt[VRAM_H]
		                 | ((uint32_t)nds->vram.cnt[VRAM_I] << 8)) : 0;
	case 0x280u: return cpu == 0 ? nds->math.divcnt : 0;
	case 0x290u: return cpu == 0 ? (uint32_t)nds->math.div_num : 0;
	case 0x294u: return cpu == 0 ? (uint32_t)((uint64_t)nds->math.div_num >> 32) : 0;
	case 0x298u: return cpu == 0 ? (uint32_t)nds->math.div_den : 0;
	case 0x29Cu: return cpu == 0 ? (uint32_t)((uint64_t)nds->math.div_den >> 32) : 0;
	case 0x2A0u: return cpu == 0 ? (uint32_t)nds->math.div_res : 0;
	case 0x2A4u: return cpu == 0 ? (uint32_t)((uint64_t)nds->math.div_res >> 32) : 0;
	case 0x2A8u: return cpu == 0 ? (uint32_t)nds->math.div_rem : 0;
	case 0x2ACu: return cpu == 0 ? (uint32_t)((uint64_t)nds->math.div_rem >> 32) : 0;
	case 0x2B0u: return cpu == 0 ? nds->math.sqrtcnt : 0;
	case 0x2B4u: return cpu == 0 ? nds->math.sqrt_res : 0;
	case 0x2B8u: return cpu == 0 ? (uint32_t)nds->math.sqrt_param : 0;
	case 0x2BCu: return cpu == 0 ? (uint32_t)(nds->math.sqrt_param >> 32) : 0;
	case 0x300u: return nds->postflg[cpu];
	case 0x304u: return cpu == 0 ? nds->powcnt1 : nds->powcnt2;
	default: return 0;
	}
}

static bool spec_timer_read32(const bb_nds *nds, unsigned cpu, unsigned ch, uint32_t *out)
{
	static const uint8_t psh[4] = { 0u, 6u, 8u, 10u };
	const nds_timer *t = &nds->timer[cpu][ch];
	uint16_t cnt = t->cnt;
	uint16_t val = t->counter;
	if (cnt & 0x80u) {
		if (ch > 0u && (cnt & 0x04u)) return false;
		uint32_t el = nds_sched_spec_elapsed_m(nds, cpu);
		uint32_t ticks = (t->sub_cycles + nds->timer_pending_m + el) >> psh[cnt & 3u];
		if (ticks >= 0x10000u - (uint32_t)val) return false;
		val = (uint16_t)(val + ticks);
	}
	*out = (uint32_t)val | ((uint32_t)cnt << 16);
	return true;
}

uint32_t nds_io_read(bb_nds *nds, unsigned cpu, uint32_t addr, unsigned size)
{
	if (nds->spec_active) {
		/* Side-effect-free, span-invariant status/input/IPC-status/IRQ-mask/math/timer reads
		 * are safe during speculation (any non-private write or timer overflow still aborts). */
		uint32_t off_s = addr & 0x1FFFu;
		uint32_t base_s = off_s & ~3u;
		if (addr < 0x04002000u && base_s >= 0x100u && base_s < 0x110u) {
			uint32_t w = 0;
			if (spec_timer_read32(nds, cpu, (base_s - 0x100u) >> 2, &w)) {
				unsigned sh = (off_s & 3u) * 8u;
				uint32_t m = size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
				return (w >> sh) & m;
			}
		}
		if (cpu == 1u && addr < 0x04002000u && base_s >= 0x400u && base_s < 0x500u && (base_s & 0x0Fu) == 0u) {
			const nds_spu_ch *ch = &nds->spu.ch[(base_s - 0x400u) >> 4];
			/* Stopped or infinite-loop SPU channels cannot stop autonomously during a speculative slice. */
			if (!ch->running || ((ch->cnt >> 27) & 3u) == 1u) {
				unsigned sh = (off_s & 3u) * 8u;
				uint32_t m = size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
				return (ch->cnt >> sh) & m;
			}
		}
		bool safe = (addr < 0x04002000u)
			&& (base_s == 0x04u || base_s == 0x130u || (cpu == 1u && base_s == 0x134u)
			    || base_s == 0x180u || base_s == 0x184u
			    || base_s == 0x204u || base_s == 0x208u || base_s == 0x210u || base_s == 0x214u
			    || base_s == 0x240u || base_s == 0x244u || base_s == 0x248u
			    || base_s == 0x300u || base_s == 0x304u
			    || (cpu == 0u && base_s >= 0x280u && base_s < 0x2C0u));
		if (safe) {
			uint32_t w = read32_reg(nds, cpu, base_s);
			unsigned sh = (off_s & 3u) * 8u;
			uint32_t m = size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
			return (w >> sh) & m;
		}
		nds->spec_abort = true;
		(cpu == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
		return 0;
	}
	if (addr == 0x04100000u) return nds_ipc_fifo_recv(nds, cpu);
	if (addr == 0x04100010u) return nds_cart_read_data(nds, cpu);
	if (addr >= 0x04002000u) return 0;

	uint32_t off = addr & 0x1FFFu;
	if (cpu == 0 && ((off >= 0x060u && off < 0x064u) || (off >= 0x320u && off < 0x700u)))
		return nds_gpu3d_read_io(nds, off, size);
	if (off >= 0x1A0u && off < 0x1B0u)
		return nds_cart_read_io(nds, cpu, addr, size);
	if (cpu == 1 && off >= 0x400u && off < 0x520u) {
		nds_sched_sync_devices(nds);
		nds_spu_flush(nds);
		return nds_spu_read_reg(nds, off, size);
	}
	uint32_t word = read32_reg(nds, cpu, off & ~3u);
	unsigned shift = (off & 3u) * 8u;
	uint32_t mask = size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
	return (word >> shift) & mask;
}

static void write_dispstat(bb_nds *nds, unsigned cpu, uint16_t val)
{
	uint16_t ro = nds->dispstat[cpu] & 0x0007u;
	nds->dispstat[cpu] = (uint16_t)((val & 0xFFB8u) | ro);
	unsigned lyc = ((nds->dispstat[cpu] >> 8) & 0xFFu) | ((nds->dispstat[cpu] & 0x80u) << 1);
	if (nds->vcount == lyc) nds->dispstat[cpu] |= (1u << 2);
	else nds->dispstat[cpu] &= (uint16_t)~(1u << 2);
}

static void write_math(nds_math *m, uint32_t off, uint32_t val, unsigned size)
{
	uint64_t lo_mask = (size == 2) ? 0xFFFFu : (size == 1 ? 0xFFu : 0xFFFFFFFFu);
	uint32_t shift = (off & 3u) * 8u;
	uint32_t base = off & ~3u;
	if (base == 0x280u) {
		if ((off & 3u) == 0u)
			m->divcnt = (uint16_t)((m->divcnt & ~3u) | (val & 3u));
		math_compute_div(m);
		return;
	}
	if (base == 0x2B0u) {
		if ((off & 3u) == 0u)
			m->sqrtcnt = (uint16_t)(val & 1u);
		math_compute_sqrt(m);
		return;
	}
	uint64_t *target = NULL;
	bool hi = false;
	if (base == 0x290u || base == 0x294u) { target = (uint64_t *)&m->div_num; hi = (base == 0x294u); }
	else if (base == 0x298u || base == 0x29Cu) { target = (uint64_t *)&m->div_den; hi = (base == 0x29Cu); }
	else if (base == 0x2B8u || base == 0x2BCu) { target = &m->sqrt_param; hi = (base == 0x2BCu); }
	if (!target) return;
	unsigned s64 = shift + (hi ? 32u : 0u);
	*target = (*target & ~(lo_mask << s64)) | (((uint64_t)val & lo_mask) << s64);
	if (base < 0x2A0u) math_compute_div(m);
	else math_compute_sqrt(m);
}

static void write_vram_wram_byte(bb_nds *nds, uint32_t off, uint8_t val)
{
	if (off == 0x247u) {
		uint8_t next = val & 3u;
		if (nds->wramcnt != next) {
			nds_sched_sync_peer(nds);
			nds->wramcnt = next;
			nds_jit_on_wramcnt_change(nds);
			nds->arm9.yield_req = true;
		}
		return;
	}
	unsigned bank = VRAM_BANK_COUNT;
	if (off >= 0x240u && off <= 0x246u) bank = off - 0x240u;
	else if (off == 0x248u) bank = VRAM_H;
	else if (off == 0x249u) bank = VRAM_I;
	if (bank < VRAM_BANK_COUNT && nds->vram.cnt[bank] != val) {
		if (bank == VRAM_C || bank == VRAM_D) {
			nds_sched_sync_peer(nds);
			nds->arm9.yield_req = true;
		}
		if (nds->gpu2d_defer && nds->vcount > 0 && nds->vcount < NDS_SCANLINES_VIS && nds->gpu2d_on_midframe_write)
			nds->gpu2d_on_midframe_write(nds, 3u);
		nds_vram_write_cnt(&nds->vram, bank, val);
		nds_jit_on_vramcnt_change(nds);
	}
}

static inline uint16_t merge_sub16(uint16_t cur, uint32_t off, uint32_t val, unsigned size)
{
	if (size >= 2u) return (uint16_t)val;
	return (off & 1u) ? (uint16_t)((cur & 0x00FFu) | ((val & 0xFFu) << 8))
	                  : (uint16_t)((cur & 0xFF00u) | (val & 0xFFu));
}

static inline uint32_t merge_sub32(uint32_t cur, uint32_t off, uint32_t val, unsigned size)
{
	unsigned sh = (off & 3u) * 8u;
	uint32_t m = (size == 1u) ? 0xFFu : (size == 2u ? 0xFFFFu : 0xFFFFFFFFu);
	return (cur & ~(m << sh)) | ((val & m) << sh);
}

static void write_core_io(bb_nds *nds, unsigned cpu, uint32_t off, uint32_t val, unsigned size)
{
	if (off == 0x04u || off == 0x05u) {
		write_dispstat(nds, cpu, merge_sub16(nds->dispstat[cpu], off, val, size));
		return;
	}
	if (off >= 0xB0u && off < 0xE0u) {
		unsigned d = off - 0xB0u, ch = d / 12u, reg = (d % 12u) / 4u;
		uint32_t cur = nds_dma_read(nds, cpu, ch, reg);
		nds_dma_write(nds, cpu, ch, reg, merge_sub32(cur, d, val, size));
		return;
	}
	if (cpu == 0 && off >= 0xE0u && off < 0xF0u) {
		unsigned ch = (off - 0xE0u) >> 2;
		uint32_t cur = nds_dma_read(nds, 0, ch, 3);
		nds_dma_write(nds, 0, ch, 3, merge_sub32(cur, off, val, size));
		return;
	}
	if (off >= 0x100u && off < 0x110u) {
		unsigned ch = (off - 0x100u) >> 2;
		if (size == 4u) {
			nds_timer_write(nds, cpu, ch, false, (uint16_t)val);
			nds_timer_write(nds, cpu, ch, true, (uint16_t)(val >> 16));
		} else if ((off & 2u) == 0u) {
			nds_timer_write(nds, cpu, ch, false, merge_sub16(nds->timer[cpu][ch].reload, off, val, size));
		} else {
			nds_timer_write(nds, cpu, ch, true, merge_sub16(nds->timer[cpu][ch].cnt, off, val, size));
		}
		return;
	}
	if (off == 0x132u || off == 0x133u) {
		nds->keycnt[cpu] = merge_sub16(nds->keycnt[cpu], off, val, size);
		return;
	}
	if (cpu == 1 && (off == 0x134u || off == 0x135u)) {
		nds->rcnt = merge_sub16(nds->rcnt, off, val, size);
		return;
	}
	if (cpu == 1 && off == 0x138u) { nds_sched_sync_devices(nds); nds_rtc_flush(nds); nds_rtc_write(nds, (uint8_t)val); return; }
	if (off == 0x180u || off == 0x181u) {
		if (off == 0x180u && size == 1u) return; /* low byte of IPCSYNC is read-only */
		uint16_t v = (off == 0x181u) ? (uint16_t)((val & 0xFFu) << 8) : (uint16_t)val;
		nds_ipc_write_sync(nds, cpu, v);
		return;
	}
	if (off == 0x184u || off == 0x185u) {
		uint16_t cur = nds->ipc.fifocnt[cpu] & 0x8404u;
		uint16_t v = (size >= 2u) ? (uint16_t)val
		           : (off == 0x184u ? (uint16_t)((cur & 0x8400u) | (val & 0x00FFu))
		                            : (uint16_t)((cur & 0x0004u) | ((val & 0xFFu) << 8)));
		nds_ipc_write_fifocnt(nds, cpu, v);
		return;
	}
	if (off >= 0x188u && off < 0x18Cu) { nds_ipc_fifo_send(nds, cpu, val); return; }
	if (off >= 0x1A0u && off < 0x1B0u) { nds_cart_write_io(nds, cpu, 0x04000000u + off, val, size); return; }
	if (cpu == 1 && (off == 0x1C0u || off == 0x1C1u)) {
		nds->spi.cnt = (uint16_t)(merge_sub16(nds->spi.cnt, off, val, size) & 0xCF03u);
		if (off == 0x1C0u && size == 4u) nds_spi_transfer_byte(nds, (uint8_t)(val >> 16));
		return;
	}
	if (cpu == 1 && off == 0x1C2u) { nds_spi_transfer_byte(nds, (uint8_t)val); return; }
	if ((off == 0x204u || off == 0x205u) && cpu == 0) {
		uint16_t next = merge_sub16(nds->exmemcnt, off, val, size);
		if (nds->exmemcnt != next) {
			nds_sched_sync_peer(nds);
			nds->exmemcnt = next;
			nds->arm9.yield_req = true;
		}
		return;
	}
	if (off >= 0x208u && off < 0x20Cu) {
		if (off == 0x208u) {
			nds->ime[cpu] = val & 1u;
			nds_irq_update(nds, cpu);
			if (nds->ie[cpu] & (NDS_IRQ_IPCSYNC | NDS_IRQ_IPC_EMPTY | NDS_IRQ_IPC_RECV))
				(cpu == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
		}
		return;
	}
	if (off >= 0x210u && off < 0x214u) {
		nds->ie[cpu] = merge_sub32(nds->ie[cpu], off, val, size);
		if (cpu == 0u && (nds->ie[0] & NDS_IRQ_GXFIFO))
			nds_gpu3d_check_irq(nds);
		nds_irq_update(nds, cpu);
		if (nds->ie[cpu] & (NDS_IRQ_IPCSYNC | NDS_IRQ_IPC_EMPTY | NDS_IRQ_IPC_RECV))
			(cpu == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
		return;
	}
	if (off >= 0x214u && off < 0x218u) {
		unsigned sh = (off & 3u) * 8u;
		uint32_t m = (size == 1u) ? 0xFFu : (size == 2u ? 0xFFFFu : 0xFFFFFFFFu);
		nds->if_reg[cpu] &= ~((val & m) << sh);
		nds_irq_update(nds, cpu);
		return;
	}
	if (cpu == 0 && off >= 0x240u && off < 0x24Cu) {
		for (unsigned i = 0; i < size && off + i < 0x24Au; i++)
			write_vram_wram_byte(nds, off + i, (uint8_t)(val >> (i * 8u)));
		return;
	}
	if (cpu == 0 && off >= 0x280u && off < 0x2C0u) { write_math(&nds->math, off, val, size); return; }
	if (off == 0x300u) {
		nds->postflg[cpu] = (uint8_t)(val & (cpu == 0 ? 3u : 1u));
		if (cpu == 1 && size >= 2u && ((val >> 14) & 3u) == 2u && (nds->ie[1] & nds->if_reg[1]) == 0)
			nds->arm7.halted = true;
		return;
	}
	if (cpu == 1 && off == 0x301u) {
		if (((val >> 6) & 3u) == 2u && (nds->ie[1] & nds->if_reg[1]) == 0)
			nds->arm7.halted = true;
		return;
	}
	if (off == 0x304u || off == 0x305u) {
		if (cpu == 0) {
			nds->powcnt1 = (uint16_t)(merge_sub16(nds->powcnt1, off, val, size) & 0x820Fu);
			nds->ppu_ver[0]++;
			nds->ppu_ver[1]++;
		} else {
			nds->powcnt2 = (uint16_t)(merge_sub16(nds->powcnt2, off, val, size) & 0x0003u);
		}
	}
}

void nds_io_write(bb_nds *nds, unsigned cpu, uint32_t addr, uint32_t val, unsigned size)
{
	if (nds->spec_active) {
		if (addr < 0x04002000u) {
			uint32_t off_s = addr & 0x1FFFu;
			/* Private-CPU registers saved & restored on speculative rollback (zero peer effect). */
			if (cpu == 0u && off_s >= 0x280u && off_s < 0x2C0u) {
				write_math(&nds->math, off_s, val, size);
				return;
			}
			if (cpu == 1u && (off_s == 0x134u || off_s == 0x135u)) {
				nds->rcnt = merge_sub16(nds->rcnt, off_s, val, size);
				return;
			}
			if (off_s == 0x04u || off_s == 0x05u) {
				write_dispstat(nds, cpu, merge_sub16(nds->dispstat[cpu], off_s, val, size));
				return;
			}
			if (off_s >= 0x208u && off_s < 0x20Cu) {
				if (off_s == 0x208u) {
					uint32_t next_ime = val & 1u;
					if (next_ime && (nds->ie[cpu] & nds->if_reg[cpu]) != 0u) goto spec_io_abort;
					nds->ime[cpu] = next_ime;
				}
				return;
			}
			if (off_s >= 0x210u && off_s < 0x214u) {
				uint32_t next_ie = merge_sub32(nds->ie[cpu], off_s, val, size);
				if ((cpu == 0u && (next_ie & NDS_IRQ_GXFIFO)) || (next_ie & nds->if_reg[cpu]) != 0u)
					goto spec_io_abort;
				nds->ie[cpu] = next_ie;
				return;
			}
			if (off_s >= 0x214u && off_s < 0x218u) {
				unsigned sh = (off_s & 3u) * 8u;
				uint32_t m = (size == 1u) ? 0xFFu : (size == 2u ? 0xFFFFu : 0xFFFFFFFFu);
				nds->if_reg[cpu] &= ~((val & m) << sh);
				return;
			}
		}
spec_io_abort:
		nds->spec_abort = true;
		(cpu == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
		return;
	}
	if (addr >= 0x04002000u) return;
	uint32_t off = addr & 0x1FFFu;
	if (cpu == 0 && ((off >= 0x060u && off < 0x064u) || (off >= 0x320u && off < 0x700u))) {
		nds_gpu3d_write_io(nds, off, val, size);
		return;
	}
	if (cpu == 0 && off < 0x70u && (off & ~3u) != 0x04u) {
		nds_ppu_write_reg(nds, 0, off, val, size);
		return;
	}
	if (cpu == 0 && off >= 0x1000u && off < 0x1070u) {
		nds_ppu_write_reg(nds, 1, off - 0x1000u, val, size);
		return;
	}
	if (cpu == 1 && off >= 0x400u && off < 0x520u) {
		nds_sched_sync_devices(nds);
		nds_spu_flush(nds);
		nds_spu_write_reg(nds, off, val, size);
		nds_sched_yield_cpu(nds, 1u);
		return;
	}
	write_core_io(nds, cpu, off, val, size);
}
