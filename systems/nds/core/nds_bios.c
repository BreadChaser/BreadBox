/* Nintendo DS HLE BIOS (SWI calls, BIOS IRQ/IntrWait vector stubs, and direct boot).
 * GPL-2.0-or-later. Written from GBATEK "DS BIOS Functions" and "DS Cartridge Header / Direct Boot". */
#include <string.h>
#include "nds_header.h"
#include "nds_internal.h"

/* ---- Memory access dispatch for BIOS routines ------------------------------ */
static uint8_t  b_rd8(bb_nds *n, unsigned c, uint32_t a)  { return c == 0 ? nds_arm9_read8(n, a)  : nds_arm7_read8(n, a); }
static uint16_t b_rd16(bb_nds *n, unsigned c, uint32_t a) { return c == 0 ? nds_arm9_read16(n, a) : nds_arm7_read16(n, a); }
static uint32_t b_rd32(bb_nds *n, unsigned c, uint32_t a) { return c == 0 ? nds_arm9_read32(n, a) : nds_arm7_read32(n, a); }
static void b_wr8(bb_nds *n, unsigned c, uint32_t a, uint8_t v)   { if (c == 0) nds_arm9_write8(n, a, v);  else nds_arm7_write8(n, a, v); }
static void b_wr16(bb_nds *n, unsigned c, uint32_t a, uint16_t v) { if (c == 0) nds_arm9_write16(n, a, v); else nds_arm7_write16(n, a, v); }
static void b_wr32(bb_nds *n, unsigned c, uint32_t a, uint32_t v) { if (c == 0) nds_arm9_write32(n, a, v); else nds_arm7_write32(n, a, v); }

/* ---- HLE BIOS vector stubs (ARM9 at 0xFFFF0000, ARM7 at 0x00000000) -------- */
void nds_bios_install_stubs(bb_nds *nds)
{
	memset(nds->bios9, 0, sizeof(nds->bios9));
	memset(nds->bios7, 0, sizeof(nds->bios7));

	/* ARM9 IRQ vector (0xFFFF0018) -> handler at 0xFFFF0040: reads user handler at DTCM_base + 0x3FFC. */
	nds_wr32(nds->bios9 + 0x18, 0xEA000008u);   /* b 0x40 */
	nds_wr32(nds->bios9 + 0x40, 0xE92D500Fu);   /* stmdb sp!, {r0-r3, r12, lr} */
	nds_wr32(nds->bios9 + 0x44, 0xEE190F11u);   /* mrc p15, 0, r0, c9, c1, 0 */
	nds_wr32(nds->bios9 + 0x48, 0xE1A00620u);   /* mov r0, r0, lsr #12 */
	nds_wr32(nds->bios9 + 0x4C, 0xE1A00600u);   /* mov r0, r0, lsl #12 */
	nds_wr32(nds->bios9 + 0x50, 0xE2800B10u);   /* add r0, r0, #0x4000 */
	nds_wr32(nds->bios9 + 0x54, 0xE5101004u);   /* ldr r1, [r0, #-4] */
	nds_wr32(nds->bios9 + 0x58, 0xE3510000u);   /* cmp r1, #0 */
	nds_wr32(nds->bios9 + 0x5C, 0xE28FE000u);   /* add lr, pc, #0 (-> 0x64) */
	nds_wr32(nds->bios9 + 0x60, 0x112FFF11u);   /* bxne r1 */
	nds_wr32(nds->bios9 + 0x64, 0xE8BD500Fu);   /* ldmia sp!, {r0-r3, r12, lr} */
	nds_wr32(nds->bios9 + 0x68, 0xE25EF004u);   /* subs pc, lr, #4 */
	/* HLE IntrWait poll loop at 0xFFFF0080 */
	nds_wr32(nds->bios9 + 0x80, 0xEFFE0000u);   /* swi 0xFE0000 */
	nds_wr32(nds->bios9 + 0x84, 0xEAFFFFFDu);   /* b 0x80 */

	/* ARM7 IRQ vector (0x00000018) -> handler at 0x00000040: reads user handler at 0x03FFFFFC (0x0380FFFC). */
	nds_wr32(nds->bios7 + 0x18, 0xEA000008u);   /* b 0x40 */
	nds_wr32(nds->bios7 + 0x40, 0xE92D500Fu);   /* stmdb sp!, {r0-r3, r12, lr} */
	nds_wr32(nds->bios7 + 0x44, 0xE3A00301u);   /* mov r0, #0x04000000 */
	nds_wr32(nds->bios7 + 0x48, 0xE5101004u);   /* ldr r1, [r0, #-4] */
	nds_wr32(nds->bios7 + 0x4C, 0xE3510000u);   /* cmp r1, #0 */
	nds_wr32(nds->bios7 + 0x50, 0xE28FE000u);   /* add lr, pc, #0 (-> 0x58) */
	nds_wr32(nds->bios7 + 0x54, 0x112FFF11u);   /* bxne r1 */
	nds_wr32(nds->bios7 + 0x58, 0xE8BD500Fu);   /* ldmia sp!, {r0-r3, r12, lr} */
	nds_wr32(nds->bios7 + 0x5C, 0xE25EF004u);   /* subs pc, lr, #4 */
	/* HLE IntrWait poll loop at 0x00000080 */
	nds_wr32(nds->bios7 + 0x80, 0xEFFE0000u);   /* swi 0xFE0000 */
	nds_wr32(nds->bios7 + 0x84, 0xEAFFFFFDu);   /* b 0x80 */
}

/* ---- Direct boot (GBATEK: DS Cartridge Header & Post-Boot State) ----------- */
static void write_user_settings(bb_nds *nds)
{
	/* Firmware User Settings at 0x027FFC80 (offset 0x3FFC80 in 4 MiB Main RAM): 0x70 bytes + CRC16 at +0x72. */
	uint8_t *us = nds->main_ram + 0x3FFC80u;
	memset(us, 0, 0x74);
	nds_wr16(us + 0x00, 5);            /* version 5 */
	us[0x02] = 2;                      /* favorite color */
	us[0x03] = 1; us[0x04] = 1;        /* birthday Jan 1 */
	static const char name[] = "BreadBox";
	for (unsigned i = 0; i < 8; i++) nds_wr16(us + 0x06 + i * 2, (uint8_t)name[i]);
	nds_wr16(us + 0x1A, 8);            /* nickname length */
	/* 1:1 synthetic touch calibration matching TSC2046 SPI ADC (adc = scr0 << 4).
	 * Per GBATEK DS Firmware User Settings, scr.x1,y1,x2,y2 are 1-based (origin 1,1) so
	 * scr0 = (adc - adc1) * (scr2 - scr1) / (adc2 - adc1) + (scr1 - 1) recovers exact 0-based pixels. */
	nds_wr16(us + 0x58, 0x0200u);      /* adc_x1 (32 << 4) */
	nds_wr16(us + 0x5A, 0x0200u);      /* adc_y1 (32 << 4) */
	us[0x5C] = 33; us[0x5D] = 33;      /* scr_x1, scr_y1 (1-based for pixel 32,32) */
	nds_wr16(us + 0x5E, 0x0E00u);      /* adc_x2 (224 << 4) */
	nds_wr16(us + 0x60, 0x0A00u);      /* adc_y2 (160 << 4) */
	us[0x62] = 225; us[0x63] = 161;    /* scr_x2, scr_y2 (1-based for pixel 224,160) */
	nds_wr16(us + 0x64, 0x0001u);      /* English */
	nds_wr16(us + 0x70, 1u);           /* update counter */
	nds_wr16(us + 0x72, bb_nds_crc16(us, 0x70));
}

void nds_bios_direct_boot(bb_nds *nds)
{
	const uint8_t *h = nds->header_copy;
	uint32_t a9_off   = nds_rd32(h + 0x20), a9_entry = nds_rd32(h + 0x24);
	uint32_t a9_ram   = nds_rd32(h + 0x28), a9_size  = nds_rd32(h + 0x2C);
	uint32_t a7_off   = nds_rd32(h + 0x30), a7_entry = nds_rd32(h + 0x34);
	uint32_t a7_ram   = nds_rd32(h + 0x38), a7_size  = nds_rd32(h + 0x3C);

	/* Post-boot CP15 state on ARM9: high vectors, ITCM 32 MiB at 0x00000000, DTCM 16 KiB at 0x03000000. */
	nds_cp15_write(nds, 15, 0, 9, 1, 1, 0x00000020u);   /* ITCM 32 MiB */
	nds_cp15_write(nds, 15, 0, 9, 1, 0, 0x0300000Au);   /* DTCM 16 KiB at 0x03000000 */
	nds_cp15_write(nds, 15, 0, 1, 0, 0, 0x0005707Du);   /* enable ITCM, DTCM, high vectors */
	nds->wramcnt = 3;
	nds->postflg[0] = 1;
	nds->postflg[1] = 1;

	/* Load ARM9 and ARM7 binaries through their respective memory maps. */
	uint8_t chunk[512];
	for (uint32_t pos = 0; pos < a9_size; pos += sizeof(chunk)) {
		uint32_t n = (a9_size - pos < sizeof(chunk)) ? (a9_size - pos) : (uint32_t)sizeof(chunk);
		nds_rom_read(nds, a9_off + pos, chunk, n);
		for (uint32_t i = 0; i < n; i++) nds_arm9_write8(nds, a9_ram + pos + i, chunk[i]);
	}
	for (uint32_t pos = 0; pos < a7_size; pos += sizeof(chunk)) {
		uint32_t n = (a7_size - pos < sizeof(chunk)) ? (a7_size - pos) : (uint32_t)sizeof(chunk);
		nds_rom_read(nds, a7_off + pos, chunk, n);
		for (uint32_t i = 0; i < n; i++) nds_arm7_write8(nds, a7_ram + pos + i, chunk[i]);
	}

	/* Copy cartridge header (0x170 bytes) to 0x027FFE00 and populate BIOS info block. */
	memcpy(nds->main_ram + 0x3FFE00u, h, 0x170u);
	uint16_t hcrc = nds_rd16(h + 0x15E);
	uint16_t scrc = nds_rd16(h + 0x06C);
	nds_wr32(nds->main_ram + 0x3FF800u, nds->cart.chip_id);
	nds_wr32(nds->main_ram + 0x3FF804u, nds->cart.chip_id);
	nds_wr16(nds->main_ram + 0x3FF808u, hcrc);
	nds_wr16(nds->main_ram + 0x3FF80Au, scrc);
	nds_wr16(nds->main_ram + 0x3FF850u, 0x5835u);
	nds_wr16(nds->main_ram + 0x3FF874u, hcrc);
	nds_wr16(nds->main_ram + 0x3FF876u, scrc);
	nds_wr32(nds->main_ram + 0x3FFC00u, nds->cart.chip_id);
	nds_wr32(nds->main_ram + 0x3FFC04u, nds->cart.chip_id);
	nds_wr16(nds->main_ram + 0x3FFC08u, hcrc);
	nds_wr16(nds->main_ram + 0x3FFC0Au, scrc);
	nds_wr16(nds->main_ram + 0x3FFC10u, 0x5835u);
	nds_wr16(nds->main_ram + 0x3FFC40u, 0x0001u);
	write_user_settings(nds);

	/* Post-boot CPU modes, stack pointers and entry addresses (GBATEK). */
	bb_arm_set_cpsr(&nds->arm9, BB_MODE_SVC); nds->arm9.r[13] = 0x03003FC0u;
	bb_arm_set_cpsr(&nds->arm9, BB_MODE_IRQ); nds->arm9.r[13] = 0x03003FA0u;
	bb_arm_set_cpsr(&nds->arm9, BB_MODE_SYS | ((a9_entry & 1u) ? BB_PSR_T : 0u));
	nds->arm9.r[13] = 0x03002F7Cu;
	nds->arm9.r[12] = nds->arm9.r[14] = a9_entry;
	bb_arm_set_pc(&nds->arm9, a9_entry);

	bb_arm_set_cpsr(&nds->arm7, BB_MODE_SVC); nds->arm7.r[13] = 0x0380FFDCu;
	bb_arm_set_cpsr(&nds->arm7, BB_MODE_IRQ); nds->arm7.r[13] = 0x0380FFB0u;
	bb_arm_set_cpsr(&nds->arm7, BB_MODE_SYS | ((a7_entry & 1u) ? BB_PSR_T : 0u));
	nds->arm7.r[13] = 0x0380FD80u;
	nds->arm7.r[12] = nds->arm7.r[14] = a7_entry;
	bb_arm_set_pc(&nds->arm7, a7_entry);
}

/* ---- HLE SWI implementations ----------------------------------------------- */
static uint32_t intr_flags_addr(const bb_nds *nds, unsigned cpu_idx)
{
	return cpu_idx == 0 ? (nds->cp15.dtcm_base + 0x3FF8u) : 0x0380FFF8u;
}

static void swi_intr_wait(bb_nds *nds, unsigned cpu_idx, bb_arm *cpu, bool discard, uint32_t mask)
{
	uint32_t addr = intr_flags_addr(nds, cpu_idx);
	nds->ime[cpu_idx] = 1;
	nds_irq_update(nds, cpu_idx);
	uint32_t flags = b_rd32(nds, cpu_idx, addr);
	if (discard) {
		flags &= ~mask;
		b_wr32(nds, cpu_idx, addr, flags);
	}
	if (flags & mask) {
		b_wr32(nds, cpu_idx, addr, flags & ~mask);
		return;
	}
	/* Park the CPU on the 2-instruction BIOS wait loop so guest IRQ handlers execute normally. */
	nds_intr_wait *iw = &nds->intr_wait[cpu_idx];
	iw->active = true;
	iw->mask = mask;
	iw->saved_cpsr = cpu->cpsr;
	iw->ret_pc = (cpu->cpsr & BB_PSR_T) ? (cpu->r[15] - 2u) : (cpu->r[15] - 4u);
	cpu->cpsr &= ~(BB_PSR_T | BB_PSR_I);
	cpu->r[15] = (cpu_idx == 0 ? 0xFFFF0080u : 0x00000080u);
	cpu->branched = true;
	if ((nds->ie[cpu_idx] & nds->if_reg[cpu_idx]) == 0)
		cpu->halted = true;
}

static void swi_intr_wait_poll(bb_nds *nds, unsigned cpu_idx, bb_arm *cpu)
{
	nds_intr_wait *iw = &nds->intr_wait[cpu_idx];
	if (!iw->active) return;
	uint32_t addr = intr_flags_addr(nds, cpu_idx);
	uint32_t flags = b_rd32(nds, cpu_idx, addr);
	if (flags & iw->mask) {
		b_wr32(nds, cpu_idx, addr, flags & ~iw->mask);
		iw->active = false;
		bb_arm_set_cpsr(cpu, iw->saved_cpsr);
		bb_arm_set_pc(cpu, iw->ret_pc);
		cpu->branched = true;
		return;
	}
	if ((nds->ie[cpu_idx] & nds->if_reg[cpu_idx]) == 0)
		cpu->halted = true;
}

static void swi_div(bb_arm *cpu)
{
	int32_t num = (int32_t)cpu->r[0], den = (int32_t)cpu->r[1];
	if (den == 0) {
		cpu->r[0] = (num < 0) ? 1u : 0xFFFFFFFFu;
		cpu->r[1] = (uint32_t)num;
		cpu->r[3] = 1u;
		return;
	}
	if (num == INT32_MIN && den == -1) {
		cpu->r[0] = (uint32_t)INT32_MIN;
		cpu->r[1] = 0;
		cpu->r[3] = (uint32_t)INT32_MIN;
		return;
	}
	int32_t q = num / den, r = num % den;
	cpu->r[0] = (uint32_t)q;
	cpu->r[1] = (uint32_t)r;
	cpu->r[3] = (uint32_t)(q < 0 ? -q : q);
}

static void swi_sqrt(bb_arm *cpu)
{
	uint32_t n = cpu->r[0], res = 0, bit = 1u << 30;
	while (bit > n) bit >>= 2;
	while (bit) {
		if (n >= res + bit) { n -= res + bit; res = (res >> 1) + bit; }
		else res >>= 1;
		bit >>= 2;
	}
	cpu->r[0] = res;
}

static void swi_cpuset(bb_nds *nds, unsigned c, bb_arm *cpu, bool fast)
{
	uint32_t src = cpu->r[0], dst = cpu->r[1], mode = cpu->r[2];
	uint32_t count = mode & 0x1FFFFFu;
	bool fill = (mode & (1u << 24)) != 0;
	bool wide = fast || ((mode & (1u << 26)) != 0);
	if (fast) count = (count + 7u) & ~7u;
	if (wide) {
		src &= ~3u; dst &= ~3u;
		uint32_t v = fill ? b_rd32(nds, c, src) : 0;
		for (uint32_t i = 0; i < count; i++, dst += 4) {
			if (!fill) { v = b_rd32(nds, c, src); src += 4; }
			b_wr32(nds, c, dst, v);
		}
	} else {
		src &= ~1u; dst &= ~1u;
		uint16_t v = fill ? b_rd16(nds, c, src) : 0;
		for (uint32_t i = 0; i < count; i++, dst += 2) {
			if (!fill) { v = b_rd16(nds, c, src); src += 2; }
			b_wr16(nds, c, dst, v);
		}
	}
}

static void swi_crc16(bb_nds *nds, unsigned c, bb_arm *cpu)
{
	uint16_t crc = (uint16_t)cpu->r[0];
	uint32_t addr = cpu->r[1], len = cpu->r[2];
	for (uint32_t i = 0; i < len; i++) {
		crc ^= b_rd8(nds, c, addr + i);
		for (int b = 0; b < 8; b++)
			crc = (crc & 1u) ? (uint16_t)((crc >> 1) ^ 0xA001u) : (uint16_t)(crc >> 1);
	}
	cpu->r[0] = crc;
}

static void swi_bitunpack(bb_nds *nds, unsigned c, bb_arm *cpu)
{
	uint32_t src = cpu->r[0], dst = cpu->r[1], info = cpu->r[2];
	uint16_t slen = b_rd16(nds, c, info);
	unsigned sw = b_rd8(nds, c, info + 2), dw = b_rd8(nds, c, info + 3);
	uint32_t ofs_flags = b_rd32(nds, c, info + 4);
	uint32_t ofs = ofs_flags & 0x7FFFFFFFu;
	bool zflag = (ofs_flags >> 31) != 0;
	if (!sw || !dw || sw > 8 || dw > 32) return;
	uint32_t smask = (1u << sw) - 1u, out = 0, out_bits = 0;
	for (uint32_t i = 0; i < slen; i++) {
		uint8_t byte = b_rd8(nds, c, src + i);
		for (unsigned b = 0; b < 8; b += sw) {
			uint32_t v = (byte >> b) & smask;
			if (v != 0 || zflag) v += ofs;
			out |= v << out_bits;
			out_bits += dw;
			if (out_bits >= 32) {
				b_wr32(nds, c, dst, out);
				dst += 4; out = 0; out_bits = 0;
			}
		}
	}
}

static uint32_t b_rd32_le(bb_nds *n, unsigned c, uint32_t a)
{
	return (uint32_t)b_rd8(n, c, a) | ((uint32_t)b_rd8(n, c, a + 1) << 8)
	     | ((uint32_t)b_rd8(n, c, a + 2) << 16) | ((uint32_t)b_rd8(n, c, a + 3) << 24);
}

static void swi_lz77(bb_nds *nds, unsigned c, bb_arm *cpu, bool vram)
{
	uint32_t src = cpu->r[0], dst = cpu->r[1];
	uint32_t hdr = b_rd32_le(nds, c, src); src += 4;
	uint32_t rem = hdr >> 8, written = 0;
	uint16_t half = 0;
	while (rem > 0) {
		uint8_t flags = b_rd8(nds, c, src++);
		for (int bit = 7; bit >= 0 && rem > 0; bit--) {
			if (!(flags & (1u << bit))) {
				uint8_t byte = b_rd8(nds, c, src++);
				if (!vram) b_wr8(nds, c, dst + written, byte);
				else if ((written & 1u) == 0) half = byte;
				else b_wr16(nds, c, dst + (written & ~1u), (uint16_t)(half | ((uint16_t)byte << 8)));
				written++; rem--;
			} else {
				uint8_t b0 = b_rd8(nds, c, src++), b1 = b_rd8(nds, c, src++);
				unsigned len = ((b0 >> 4) & 0xFu) + 3u;
				unsigned disp = (((unsigned)(b0 & 0xFu) << 8) | b1) + 1u;
				for (unsigned i = 0; i < len && rem > 0; i++) {
					uint8_t byte;
					if (vram && disp == 1u && (written & 1u) != 0) byte = (uint8_t)half;
					else byte = (written >= disp) ? b_rd8(nds, c, dst + written - disp) : 0;
					if (!vram) b_wr8(nds, c, dst + written, byte);
					else if ((written & 1u) == 0) half = byte;
					else b_wr16(nds, c, dst + (written & ~1u), (uint16_t)(half | ((uint16_t)byte << 8)));
					written++; rem--;
				}
			}
		}
	}
	if (vram && (written & 1u) != 0)
		b_wr16(nds, c, dst + (written & ~1u), half);
}

static void swi_rl(bb_nds *nds, unsigned c, bb_arm *cpu, bool vram)
{
	uint32_t src = cpu->r[0], dst = cpu->r[1];
	uint32_t hdr = b_rd32_le(nds, c, src); src += 4;
	uint32_t rem = hdr >> 8, written = 0;
	uint16_t half = 0;
	while (rem > 0) {
		uint8_t flag = b_rd8(nds, c, src++);
		bool comp = (flag & 0x80u) != 0;
		unsigned len = (flag & 0x7Fu) + (comp ? 3u : 1u);
		uint8_t val = comp ? b_rd8(nds, c, src++) : 0;
		for (unsigned i = 0; i < len && rem > 0; i++) {
			uint8_t byte = comp ? val : b_rd8(nds, c, src++);
			if (!vram) b_wr8(nds, c, dst + written, byte);
			else if ((written & 1u) == 0) half = byte;
			else b_wr16(nds, c, dst + (written & ~1u), (uint16_t)(half | ((uint16_t)byte << 8)));
			written++; rem--;
		}
	}
	if (vram && (written & 1u) != 0)
		b_wr16(nds, c, dst + (written & ~1u), half);
}

static void swi_huff(bb_nds *nds, unsigned c, bb_arm *cpu)
{
	uint32_t src = cpu->r[0], dst = cpu->r[1];
	uint32_t hdr = b_rd32_le(nds, c, src);
	unsigned data_bits = hdr & 0xFu;
	if (data_bits != 4u && data_bits != 8u) return;
	uint32_t rem = hdr >> 8;
	uint32_t tree_base = src + 4u;
	uint32_t tree_size = ((uint32_t)b_rd8(nds, c, tree_base) + 1u) * 2u;
	uint32_t data_pos = tree_base + tree_size;
	uint32_t node_addr = tree_base + 1u;
	uint32_t out_word = 0, out_bits = 0;
	while (rem > 0) {
		uint32_t bits = b_rd32_le(nds, c, data_pos); data_pos += 4;
		for (int i = 31; i >= 0 && rem > 0; i--) {
			uint8_t node = b_rd8(nds, c, node_addr);
			unsigned right = (bits >> i) & 1u;
			uint32_t next_addr = (node_addr & ~1u) + ((uint32_t)(node & 0x3Fu) + 1u) * 2u + right;
			bool is_leaf = (node & (right ? 0x40u : 0x80u)) != 0;
			if (is_leaf) {
				uint8_t sym = b_rd8(nds, c, next_addr);
				out_word |= ((uint32_t)sym & ((1u << data_bits) - 1u)) << out_bits;
				out_bits += data_bits;
				if (out_bits >= 32) {
					b_wr32(nds, c, dst, out_word);
					dst += 4; out_word = 0; out_bits = 0;
					rem = rem > 4 ? rem - 4 : 0;
				}
				node_addr = tree_base + 1u;
			} else {
				node_addr = next_addr;
			}
		}
	}
}

static void swi_diff_unfilter(bb_nds *nds, unsigned c, bb_arm *cpu, bool is16)
{
	uint32_t src = cpu->r[0], dst = cpu->r[1];
	uint32_t hdr = b_rd32_le(nds, c, src); src += 4;
	uint32_t rem = hdr >> 8;
	if (!is16) {
		uint8_t acc = 0;
		for (uint32_t i = 0; i < rem; i++) {
			acc = (uint8_t)(acc + b_rd8(nds, c, src + i));
			b_wr8(nds, c, dst + i, acc);
		}
	} else {
		uint16_t acc = 0;
		for (uint32_t i = 0; i + 1 < rem; i += 2) {
			acc = (uint16_t)(acc + b_rd16(nds, c, src + i));
			b_wr16(nds, c, dst + i, acc);
		}
	}
}

/* Pure-C deterministic math helpers for ARM7 BIOS sound tables (GBATEK SWI 1Ah/1Bh/1Ch). */
static double bios_exp(double x)
{
	/* Range-reduce by 1/16 so |r| <= 0.6 across all BIOS inputs, avoiding cancellation for x < 0. */
	double r = x * 0.0625;
	double term = 1.0, sum = 1.0;
	for (unsigned k = 1u; k <= 16u; k++) {
		term *= r / (double)k;
		sum += term;
	}
	for (unsigned i = 0; i < 4u; i++) sum *= sum;
	return sum;
}

static uint32_t swi_sound_table(unsigned num, uint32_t idx)
{
	if (num == 0x1Au) { /* GetSineTable: sin(idx * pi / 128) * 0x7FFF for idx in 0..63 */
		double x = (double)(idx & 63u) * 3.14159265358979323846 / 128.0;
		double x2 = x * x, term = x, s = x;
		for (unsigned k = 1u; k <= 10u; k++) {
			term = -term * x2 / (double)((2u * k) * (2u * k + 1u));
			s += term;
		}
		int32_t v = (int32_t)(s * 32767.0 + 0.5);
		return (uint32_t)(v > 0x7FFF ? 0x7FFF : (v < 0 ? 0 : v));
	}
	if (num == 0x1Bu) { /* GetPitchTable: round(0x10000 * (2^(idx/768) - 1)) for idx in 0..767 */
		if (idx >= 768u) idx = 767u;
		double p = bios_exp((double)idx * 0.69314718055994530942 / 768.0) - 1.0;
		int32_t v = (int32_t)(p * 65536.0 + 0.5);
		return (uint32_t)(v > 0xFFFF ? 0xFFFF : (v < 0 ? 0 : v));
	}
	/* 0x1C: GetVolumeTable: round(127 * 10^((idx - 723) / 200)) for idx in 0..723 */
	if (idx > 723u) idx = 723u;
	double v = 127.0 * bios_exp(((double)idx - 723.0) * 2.30258509299404568402 / 200.0);
	int32_t r = (int32_t)(v + 0.5);
	return (uint32_t)(r > 127 ? 127 : (r < 0 ? 0 : r));
}

static bool handle_swi(bb_nds *nds, unsigned cpu_idx, bb_arm *cpu, uint32_t comment)
{
	unsigned num = (cpu->cpsr & BB_PSR_T) ? (comment & 0xFFu) : ((comment >> 16) & 0xFFu);
	switch (num) {
	case 0x03u: cpu->cycles += (uint64_t)cpu->r[0] * 4u; return true;   /* WaitByLoop */
	case 0x04u: swi_intr_wait(nds, cpu_idx, cpu, cpu->r[0] != 0, cpu->r[1]); return true;
	case 0x05u: swi_intr_wait(nds, cpu_idx, cpu, true, NDS_IRQ_VBLANK); return true;
	case 0x06u:
	case 0x07u:
		if ((nds->ie[cpu_idx] & nds->if_reg[cpu_idx]) == 0) cpu->halted = true;
		return true;
	case 0x08u: return true;                                             /* SoundBias */
	case 0x09u: swi_div(cpu); return true;
	case 0x0Bu: swi_cpuset(nds, cpu_idx, cpu, false); return true;
	case 0x0Cu: swi_cpuset(nds, cpu_idx, cpu, true); return true;
	case 0x0Du: swi_sqrt(cpu); return true;
	case 0x0Eu: swi_crc16(nds, cpu_idx, cpu); return true;
	case 0x0Fu: cpu->r[0] = 0; return true;                              /* IsDebugger */
	case 0x10u: swi_bitunpack(nds, cpu_idx, cpu); return true;
	case 0x11u: swi_lz77(nds, cpu_idx, cpu, false); return true;
	case 0x12u: swi_lz77(nds, cpu_idx, cpu, true); return true;
	case 0x13u: swi_huff(nds, cpu_idx, cpu); return true;
	case 0x14u: swi_rl(nds, cpu_idx, cpu, false); return true;
	case 0x15u: swi_rl(nds, cpu_idx, cpu, true); return true;
	case 0x16u: swi_diff_unfilter(nds, cpu_idx, cpu, false); return true;
	case 0x18u: swi_diff_unfilter(nds, cpu_idx, cpu, true); return true;
	case 0x1Au:
	case 0x1Bu:
	case 0x1Cu:
		if (cpu_idx == 1u) cpu->r[0] = swi_sound_table(num, cpu->r[0]);
		return true;
	case 0x1Fu: if (cpu_idx == 0) nds->postflg[0] = (uint8_t)(cpu->r[0] & 3u); return true;
	case 0xFEu: swi_intr_wait_poll(nds, cpu_idx, cpu); return true;      /* internal HLE poll */
	default: return true;
	}
}

bool nds_bios_swi9(void *ctx, bb_arm *cpu, uint32_t comment)
{
	bb_nds *nds = ctx;
	if (nds->spec_active) { nds->spec_abort = true; cpu->yield_req = true; return true; }
	return handle_swi(ctx, 0, cpu, comment);
}
bool nds_bios_swi7(void *ctx, bb_arm *cpu, uint32_t comment)
{
	bb_nds *nds = ctx;
	if (nds->spec_active) { nds->spec_abort = true; cpu->yield_req = true; return true; }
	return handle_swi(ctx, 1, cpu, comment);
}
