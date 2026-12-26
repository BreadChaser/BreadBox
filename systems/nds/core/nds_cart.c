/* Nintendo DS Slot-1 cartridge interface (unencrypted normal commands). GPL-2.0-or-later.
 * Written from GBATEK "DS Cartridge Interface" (AUXSPICNT, ROMCTRL, GAMECMD, CARDDATA). */
#include <string.h>
#include "nds_internal.h"

void nds_cart_reset(bb_nds *nds)
{
	memset(&nds->cart, 0, sizeof(nds->cart));
	nds->cart.chip_id = 0x00001FC2u;   /* standard Macronix 1T-ROM chip ID */
}

size_t nds_rom_read(const bb_nds *nds, uint32_t offset, void *dst, size_t len)
{
	uint8_t *out = dst;
	if (!nds->rom_loaded || len == 0) {
		memset(out, 0xFF, len);
		return 0;
	}
	if (nds->rom_src.read) {
		size_t got = (offset < nds->rom_src.size) ? nds->rom_src.read(nds->rom_src.ctx, offset, out, len) : 0;
		if (got < len) memset(out + got, 0xFF, len - got);
		return got;
	}
	if (offset >= nds->rom_size) {
		memset(out, 0xFF, len);
		return 0;
	}
	size_t avail = nds->rom_size - offset;
	size_t n = len < avail ? len : avail;
	memcpy(out, nds->rom_ptr + offset, n);
	if (n < len) memset(out + n, 0xFF, len - n);
	return n;
}

static bool cpu_owns_cart(const bb_nds *nds, unsigned cpu_idx)
{
	/* EXMEMCNT bit 11: 0 = ARM9 owns NDS slot, 1 = ARM7 owns NDS slot. */
	return ((nds->exmemcnt >> 11) & 1u) == cpu_idx;
}

static uint32_t block_size_bytes(uint32_t romctrl)
{
	unsigned code = (romctrl >> 24) & 7u;
	if (code == 0) return 0;
	if (code == 7) return 4;
	return 0x100u << code;   /* 1=512, 2=1024, 3=2048, 4=4096, 5=8192, 6=16384 */
}

static void fetch_next_word(bb_nds *nds, unsigned cpu_idx)
{
	nds_cart *c = &nds->cart;
	if (c->block_pos >= c->block_len) {
		c->word_ready = false;
		c->romctrl &= ~((1u << 31) | (1u << 23));
		if (c->auxspicnt & (1u << 14))
			nds_irq_raise(nds, cpu_idx, NDS_IRQ_CARD_DATA);
		return;
	}
	uint8_t op = c->cmd[0];
	if (op == 0x90u || op == 0xB8u) {
		c->cur_word = c->chip_id;
	} else if (op == 0x00u || op == 0xB7u) {
		uint32_t addr = c->read_addr + c->block_pos;
		if (op == 0x00u) addr &= 0xFFFu;
		uint8_t buf[4];
		nds_rom_read(nds, addr, buf, 4);
		c->cur_word = nds_rd32(buf);
	} else {
		c->cur_word = 0xFFFFFFFFu;
	}
	c->block_pos += 4;
	c->word_ready = true;
	c->romctrl |= (1u << 23);
}

static void start_command(bb_nds *nds, unsigned cpu_idx)
{
	nds_cart *c = &nds->cart;
	c->block_len = block_size_bytes(c->romctrl);
	c->block_pos = 0;
	c->word_ready = false;
	c->romctrl &= ~(1u << 23);

	uint8_t op = c->cmd[0];
	if (op == 0x00u) {
		c->read_addr = 0;
	} else if (op == 0xB7u) {
		/* Big-endian 32-bit address in cmd[1..4]; reads below 0x8000 redirect to 0x8000 + (addr & 0x1FF) on DS. */
		uint32_t addr = ((uint32_t)c->cmd[1] << 24) | ((uint32_t)c->cmd[2] << 16)
		              | ((uint32_t)c->cmd[3] << 8)  | (uint32_t)c->cmd[4];
		c->read_addr = addr;
	} else {
		c->read_addr = 0;
	}

	if (c->block_len == 0) {
		c->romctrl &= ~(1u << 31);
		if (c->auxspicnt & (1u << 14))
			nds_irq_raise(nds, cpu_idx, NDS_IRQ_CARD_DATA);
		return;
	}
	fetch_next_word(nds, cpu_idx);
	/* Trigger cartridge DMA channels waiting on word-ready. */
	nds_dma_trigger(nds, cpu_idx, NDS_DMA_TRIG_CARD);
}

uint32_t nds_cart_read_data(bb_nds *nds, unsigned cpu_idx)
{
	if (cpu_idx == 0) nds_sched_sync_peer(nds);
	if (!cpu_owns_cart(nds, cpu_idx)) return 0;
	nds_cart *c = &nds->cart;
	if (!c->word_ready) return c->cur_word;
	uint32_t val = c->cur_word;
	fetch_next_word(nds, cpu_idx);
	(cpu_idx == 0 ? &nds->arm9 : &nds->arm7)->yield_req = true;
	return val;
}

uint32_t nds_cart_read_io(bb_nds *nds, unsigned cpu_idx, uint32_t addr, unsigned size)
{
	if (!cpu_owns_cart(nds, cpu_idx)) return 0;
	nds_cart *c = &nds->cart;
	uint32_t off = addr & 0xFFu;
	uint32_t v = 0;
	if (off == 0xA0u) v = c->auxspicnt;
	else if (off == 0xA1u) v = c->auxspicnt >> 8;
	else if (off == 0xA2u) v = c->auxspidata;
	else if (off >= 0xA4u && off < 0xA8u) v = c->romctrl >> ((off - 0xA4u) * 8u);
	else if (off >= 0xA8u && off < 0xB0u) {
		for (unsigned i = 0; i < size && off + i < 0xB0u; i++)
			v |= (uint32_t)c->cmd[off - 0xA8u + i] << (i * 8u);
	}
	if (size == 1) return v & 0xFFu;
	if (size == 2) return v & 0xFFFFu;
	return v;
}

void nds_cart_write_io(bb_nds *nds, unsigned cpu_idx, uint32_t addr, uint32_t val, unsigned size)
{
	if (cpu_idx == 0) nds_sched_sync_peer(nds);
	if (!cpu_owns_cart(nds, cpu_idx)) return;
	nds_cart *c = &nds->cart;
	uint32_t off = addr & 0xFFu;
	if (off == 0xA0u) {
		if (size == 1) c->auxspicnt = (uint16_t)((c->auxspicnt & 0xFF00u) | (val & 0x43u));
		else c->auxspicnt = (uint16_t)(val & 0xE043u);
		if (size == 4) {
			uint8_t tx = (uint8_t)(val >> 16);
			if ((c->auxspicnt & 0xA000u) == 0xA000u)
				c->auxspidata = nds_backup_spi_transfer(nds, tx, (c->auxspicnt & (1u << 6)) != 0);
			else
				c->auxspidata = tx;
		}
	} else if (off == 0xA1u) {
		c->auxspicnt = (uint16_t)((c->auxspicnt & 0x00FFu) | ((val & 0xE0u) << 8));
	} else if (off == 0xA2u) {
		uint8_t tx = (uint8_t)val;
		if ((c->auxspicnt & 0xA000u) == 0xA000u)
			c->auxspidata = nds_backup_spi_transfer(nds, tx, (c->auxspicnt & (1u << 6)) != 0);
		else
			c->auxspidata = tx;
	} else if (off >= 0xA4u && off < 0xA8u) {
		uint32_t shift = (off - 0xA4u) * 8u;
		uint32_t mask = (size == 1) ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
		uint32_t keep = c->romctrl & (1u << 23);   /* bit 23 is read-only */
		c->romctrl = (c->romctrl & ~(mask << shift)) | ((val & mask) << shift);
		c->romctrl = (c->romctrl & ~(1u << 23)) | keep;
		if ((c->romctrl & (1u << 31)) && (c->auxspicnt & (1u << 15)))
			start_command(nds, cpu_idx);
	} else if (off >= 0xA8u && off < 0xB0u) {
		for (unsigned i = 0; i < size && off + i < 0xB0u; i++)
			c->cmd[off - 0xA8u + i] = (uint8_t)(val >> (i * 8u));
	}
}
