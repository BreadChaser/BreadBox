/* Nintendo DS ARM7 Real-Time Clock (Seiko S-3511A, 0x04000138) and ARM7 SPI devices
 * (dev 0: PMIC, dev 1: 256 KiB clean-room Firmware Flash, dev 2: TSC2046 touchscreen).
 * GPL-2.0-or-later. Written cleanly from GBATEK "DS Real Time Clock", "DS Power Management",
 * "DS Firmware", and "DS Touchscreen Controller". */
#include <string.h>
#include "nds_header.h"
#include "nds_internal.h"

#define NDS_MASTER_HZ 33513982u

/* ---- ARM7 Real-Time Clock (Seiko S-3511A, GBATEK DS Real Time Clock) ------- */
static uint8_t to_bcd(unsigned v) { return (uint8_t)(((v / 10u) << 4) | (v % 10u)); }
static unsigned from_bcd(uint8_t b) { return ((b >> 4) * 10u) + (b & 0xFu); }

static uint8_t bitrev8(uint8_t x)
{
	uint8_t r = 0;
	for (unsigned i = 0; i < 8u; i++)
		if (x & (1u << i)) r |= (uint8_t)(1u << (7u - i));
	return r;
}

static unsigned days_in_month(unsigned year, unsigned month)
{
	static const uint8_t tbl[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
	if (month < 1u || month > 12u) return 31u;
	if (month == 2u && (year % 4u) == 0u) return 29u;
	return tbl[month - 1u];
}

void nds_rtc_reset(bb_nds *nds)
{
	nds_rtc *r = &nds->rtc;
	memset(r, 0, sizeof(*r));
	r->status1 = 0x02u; /* 24-hour mode */
	/* Deterministic initial clock: 2026-11-26 12:00:00 (Thursday, dow=4) */
	r->year = 26u; r->month = 11u; r->day = 26u; r->dow = 4u;
	r->hour = 12u; r->min = 0u; r->sec = 0u;
	nds->rtc_pending_m = 0u;
}

void nds_rtc_flush(bb_nds *nds)
{
	uint32_t m = nds->rtc_pending_m;
	if (m == 0u) return;
	nds->rtc_pending_m = 0u;
	nds_rtc_step(nds, m);
}

void nds_rtc_step(bb_nds *nds, uint32_t master_cycles)
{
	nds_rtc *r = &nds->rtc;
	r->cyc_acc += master_cycles;
	while (r->cyc_acc >= NDS_MASTER_HZ) {
		r->cyc_acc -= NDS_MASTER_HZ;
		if (++r->sec >= 60u) {
			r->sec = 0;
			if (++r->min >= 60u) {
				r->min = 0;
				if (++r->hour >= 24u) {
					r->hour = 0;
					r->dow = (uint8_t)((r->dow + 1u) % 7u);
					if (++r->day > days_in_month(r->year, r->month)) {
						r->day = 1u;
						if (++r->month > 12u) {
							r->month = 1u;
							r->year = (uint8_t)((r->year + 1u) % 100u);
						}
					}
				}
			}
		}
	}
}

static void rtc_load_read_buf(nds_rtc *r)
{
	memset(r->buf, 0, sizeof(r->buf));
	unsigned idx = (r->cmd >> 1) & 7u;
	/* GBATEK DS RTC: status1 bit 1 selects 24-hour (1) vs 12-hour (0) encoding; bit 6 = PM. */
	unsigned enc_h = (r->status1 & 0x02u) ? r->hour : (r->hour % 12u);
	uint8_t h_bcd = to_bcd(enc_h);
	if (r->hour >= 12u) h_bcd |= 0x40u;
	switch (idx) {
	case 0u: r->buf[0] = r->status1; r->buf_len = 1u; break;
	case 1u: r->buf[0] = r->status2; r->buf_len = 1u; break;
	case 2u: /* Date + Time (7 bytes) */
		r->buf[0] = to_bcd(r->year); r->buf[1] = to_bcd(r->month);
		r->buf[2] = to_bcd(r->day);  r->buf[3] = (uint8_t)(r->dow & 7u);
		r->buf[4] = h_bcd;           r->buf[5] = to_bcd(r->min);
		r->buf[6] = to_bcd(r->sec);  r->buf_len = 7u;
		break;
	case 3u: /* Time only (3 bytes) */
		r->buf[0] = h_bcd; r->buf[1] = to_bcd(r->min); r->buf[2] = to_bcd(r->sec);
		r->buf_len = 3u;
		break;
	case 4u: memcpy(r->buf, r->alarm1, 3u); r->buf_len = 3u; break;
	case 5u: memcpy(r->buf, r->alarm2, 3u); r->buf_len = 3u; break;
	case 6u: r->buf[0] = r->adj; r->buf_len = 1u; break;
	case 7u: r->buf[0] = r->free_reg; r->buf_len = 1u; break;
	default: r->buf_len = 1u; break;
	}
}

static void rtc_commit_write_byte(nds_rtc *r, uint8_t b)
{
	unsigned idx = (r->cmd >> 1) & 7u;
	unsigned pos = r->byte_pos - 1u;
	switch (idx) {
	case 0u:
		if (b & 1u) {
			r->status1 = 0x02u; r->status2 = 0; r->adj = 0; r->free_reg = 0;
			r->year = 0; r->month = 1; r->day = 1; r->dow = 0;
			r->hour = 0; r->min = 0; r->sec = 0;
		} else {
			r->status1 = (uint8_t)((r->status1 & 0xF0u) | (b & 0x0Eu));
		}
		break;
	case 1u: r->status2 = b; break;
	case 2u:
		if (pos == 0u) r->year = (uint8_t)(from_bcd(b) % 100u);
		else if (pos == 1u) { unsigned m = from_bcd(b & 0x1Fu); r->month = (uint8_t)(m >= 1u && m <= 12u ? m : 1u); }
		else if (pos == 2u) { unsigned d = from_bcd(b & 0x3Fu); r->day = (uint8_t)(d >= 1u && d <= 31u ? d : 1u); }
		else if (pos == 3u) r->dow = (uint8_t)(b & 7u);
		else if (pos == 4u) {
			unsigned h = from_bcd(b & 0x3Fu);
			if (!(r->status1 & 0x02u)) h = (h % 12u) + ((b & 0x40u) ? 12u : 0u);
			r->hour = (uint8_t)(h % 24u);
		}
		else if (pos == 5u) r->min = (uint8_t)(from_bcd(b & 0x7Fu) % 60u);
		else if (pos == 6u) r->sec = (uint8_t)(from_bcd(b & 0x7Fu) % 60u);
		break;
	case 3u:
		if (pos == 0u) {
			unsigned h = from_bcd(b & 0x3Fu);
			if (!(r->status1 & 0x02u)) h = (h % 12u) + ((b & 0x40u) ? 12u : 0u);
			r->hour = (uint8_t)(h % 24u);
		}
		else if (pos == 1u) r->min = (uint8_t)(from_bcd(b & 0x7Fu) % 60u);
		else if (pos == 2u) r->sec = (uint8_t)(from_bcd(b & 0x7Fu) % 60u);
		break;
	case 4u: if (pos < 3u) r->alarm1[pos] = b; break;
	case 5u: if (pos < 3u) r->alarm2[pos] = b; break;
	case 6u: r->adj = b; break;
	case 7u: r->free_reg = b; break;
	default: break;
	}
}

uint8_t nds_rtc_read(const bb_nds *nds)
{
	const nds_rtc *r = &nds->rtc;
	uint8_t v = r->reg & 0xFEu;
	if (r->reg & 0x10u) v |= (r->reg & 1u); /* data pin configured as output */
	else v |= (r->out_bit & 1u);            /* data pin configured as input */
	return v;
}

void nds_rtc_write(bb_nds *nds, uint8_t val)
{
	nds_rtc *r = &nds->rtc;
	uint8_t old_cs = (r->reg >> 2) & 1u;
	uint8_t old_sck = (r->reg >> 1) & 1u;
	uint8_t new_cs = (val >> 2) & 1u;
	uint8_t new_sck = (val >> 1) & 1u;
	r->reg = val;

	if (!new_cs) {
		r->active = false;
		r->bit_pos = 0;
		r->byte_pos = 0;
		r->out_bit = 0;
		return;
	}
	if (!old_cs && new_cs) {
		r->active = true;
		r->bit_pos = 0;
		r->byte_pos = 0;
		r->cur_byte = 0;
		r->reading = false;
		r->out_bit = 0;
		return;
	}
	if (!r->active) return;

	if (old_sck && !new_sck) {
		/* Falling edge of SCK: prepare output bit when reading */
		if (r->reading && r->byte_pos >= 1u) {
			unsigned pos = r->byte_pos - 1u;
			uint8_t b = (pos < r->buf_len) ? r->buf[pos] : 0u;
			r->out_bit = (uint8_t)((b >> r->bit_pos) & 1u);
		}
	} else if (!old_sck && new_sck) {
		/* Rising edge of SCK: latch input bit or advance read bit */
		if (r->byte_pos == 0u) {
			r->cur_byte |= (uint8_t)((val & 1u) << r->bit_pos);
			if (++r->bit_pos == 8u) {
				uint8_t c = r->cur_byte;
				if ((c & 0xF0u) != 0x60u) c = bitrev8(c);
				r->cmd = c;
				r->reading = (c & 1u) != 0;
				r->byte_pos = 1u;
				r->bit_pos = 0;
				r->cur_byte = 0;
				if (r->reading) rtc_load_read_buf(r);
			}
		} else if (r->reading) {
			if (++r->bit_pos == 8u) {
				r->bit_pos = 0;
				r->byte_pos++;
			}
		} else {
			r->cur_byte |= (uint8_t)((val & 1u) << r->bit_pos);
			if (++r->bit_pos == 8u) {
				rtc_commit_write_byte(r, r->cur_byte);
				r->byte_pos++;
				r->bit_pos = 0;
				r->cur_byte = 0;
			}
		}
	}
}

/* ---- ARM7 SPI Bus: PMIC (dev 0), Clean-Room Firmware Flash (dev 1), TSC2046 (dev 2) ---- */
static void init_clean_firmware(nds_spi *s)
{
	memset(s->fw_header, 0xFF, sizeof(s->fw_header));
	memset(s->fw_user, 0xFF, sizeof(s->fw_user));

	/* Clean-room DS firmware header (GBATEK: DS Firmware Header, 0x000..0x1FF) */
	s->fw_header[0x01Du] = 0x20u;            /* DS Lite console type */
	nds_wr16(s->fw_header + 0x020u, 0x7FC0u);/* User settings offset >> 3 => 0x3FE00 */
	/* Synthetic BreadBox WiFi MAC address at 0x036..0x03B */
	static const uint8_t mac[6] = { 0x00, 0x09, 0xBF, 0xBB, 0x00, 0x01 };
	memcpy(s->fw_header + 0x036u, mac, 6u);
	nds_wr16(s->fw_header + 0x02Cu, 0x0018u);/* WiFi config length */
	nds_wr16(s->fw_header + 0x02Au, bb_nds_crc16(s->fw_header + 0x02Cu, 0x138u));

	/* User Settings Slot 0 (0x3FE00..0x3FEFF) and Slot 1 (0x3FF00..0x3FFFF) inside fw_user[0x600] (base 0x3FA00) */
	for (unsigned slot = 0; slot < 2u; slot++) {
		uint8_t *us = s->fw_user + 0x400u + slot * 0x100u;
		memset(us, 0, 0x74u);
		nds_wr16(us + 0x00u, 5u);         /* version 5 */
		us[0x02u] = 2u;                   /* favorite color */
		us[0x03u] = 1u; us[0x04u] = 1u;   /* Jan 1 */
		static const char name[] = "BreadBox";
		for (unsigned i = 0; i < 8u; i++) nds_wr16(us + 0x06u + i * 2u, (uint8_t)name[i]);
		nds_wr16(us + 0x1Au, 8u);         /* nickname len */
		/* 1:1 touch calibration matching TSC2046 ADC (adc = scr0 << 4), 1-based screen coords per GBATEK */
		nds_wr16(us + 0x58u, 0x0200u); nds_wr16(us + 0x5Au, 0x0200u);
		us[0x5Cu] = 33u; us[0x5Du] = 33u;
		nds_wr16(us + 0x5Eu, 0x0E00u); nds_wr16(us + 0x60u, 0x0A00u);
		us[0x62u] = 225u; us[0x63u] = 161u;
		nds_wr16(us + 0x64u, 0x0001u);    /* English */
		nds_wr16(us + 0x70u, (uint16_t)(slot + 1u)); /* update counter */
		nds_wr16(us + 0x72u, bb_nds_crc16(us, 0x70u));
	}
}

void nds_spi_reset(nds_spi *s)
{
	memset(s, 0, sizeof(*s));
	s->pmic_reg[0] = 0x0Du; /* sound amp + lower/upper backlights ON */
	s->pmic_reg[1] = 0x00u; /* battery good */
	s->pmic_reg[4] = 0x48u; /* DS Lite backlight + external power bit 3 */
	init_clean_firmware(s);
}

static uint8_t spi_pmic_byte(nds_spi *s, uint8_t tx, bool hold_cs)
{
	uint8_t rx = 0;
	if (!s->cs_active) {
		s->cs_active = true;
		s->pmic_cmd = tx;
		s->pmic_stage = 1u;
	} else {
		unsigned reg = s->pmic_cmd & 7u;
		if (reg > 4u) reg = 4u; /* DS Lite PMIC mirrors indices 5..7 to reg 4 */
		if (s->pmic_cmd & 0x80u) {
			rx = s->pmic_reg[reg];
		} else {
			if (reg == 0u) s->pmic_reg[0] = (uint8_t)(tx & 0x3Fu); /* ignore bit 6 power-off */
			else if (reg == 2u) s->pmic_reg[2] = (uint8_t)(tx & 0x01u);
			else if (reg == 3u) s->pmic_reg[3] = (uint8_t)(tx & 0x03u);
			else if (reg == 4u) s->pmic_reg[4] = (uint8_t)((s->pmic_reg[4] & 0xF8u) | (tx & 0x07u));
		}
	}
	if (!hold_cs) { s->cs_active = false; s->pmic_stage = 0; }
	return rx;
}

static uint8_t fw_read_byte(const nds_spi *s, uint32_t addr)
{
	addr &= 0x3FFFFu;
	if (addr < 0x200u) return s->fw_header[addr];
	if (addr >= 0x3FA00u) return s->fw_user[addr - 0x3FA00u];
	return 0xFFu;
}

static uint8_t spi_firmware_byte(nds_spi *s, uint8_t tx, bool hold_cs)
{
	uint8_t rx = 0xFFu;
	if (!s->cs_active) {
		s->cs_active = true;
		s->fw_cmd = tx;
		s->fw_stage = 1u;
		s->fw_addr = 0;
		if (tx == 0x06u) s->fw_status |= 0x02u;       /* WREN */
		else if (tx == 0x04u) s->fw_status &= ~0x02u; /* WRDI */
	} else {
		switch (s->fw_cmd) {
		case 0x05u: rx = s->fw_status; break;
		case 0x9Fu: /* JEDEC 256 KiB Flash ID */
			rx = (s->fw_stage == 1u) ? 0x20u : (s->fw_stage == 2u ? 0x40u : 0x12u);
			if (s->fw_stage < 4u) s->fw_stage++;
			break;
		case 0x03u: /* READ */
		case 0x0Bu: /* FAST_READ (+1 dummy byte) */
			if (s->fw_stage <= 3u) {
				s->fw_addr = (s->fw_addr << 8) | tx;
				s->fw_stage++;
			} else if (s->fw_cmd == 0x0Bu && s->fw_stage == 4u) {
				s->fw_stage++;
				rx = 0;
			} else {
				rx = fw_read_byte(s, s->fw_addr++);
			}
			break;
		case 0x02u: /* Page Program (AND bits) */
		case 0x0Au: /* Page Write (overwrite, WFC + user settings 0x3FA00..0x3FFFF) */
			if (s->fw_stage <= 3u) {
				s->fw_addr = (s->fw_addr << 8) | tx;
				s->fw_stage++;
			} else if (s->fw_status & 0x02u) {
				uint32_t a = s->fw_addr & 0x3FFFFu;
				if (a >= 0x3FA00u) {
					if (s->fw_cmd == 0x02u) s->fw_user[a - 0x3FA00u] &= tx;
					else s->fw_user[a - 0x3FA00u] = tx;
				}
				s->fw_addr = (s->fw_addr & ~0xFFu) | ((s->fw_addr + 1u) & 0xFFu);
			}
			break;
		case 0xDBu: /* Page Erase (256 bytes -> 0xFF) */
			if (s->fw_stage <= 3u) {
				s->fw_addr = (s->fw_addr << 8) | tx;
				s->fw_stage++;
				if (s->fw_stage == 4u && (s->fw_status & 0x02u)) {
					uint32_t base = s->fw_addr & 0x3FF00u;
					if (base >= 0x3FA00u)
						memset(s->fw_user + (base - 0x3FA00u), 0xFF, 0x100u);
				}
			}
			break;
		default: rx = 0; break;
		}
	}
	if (!hold_cs) {
		if (s->fw_cmd == 0x02u || s->fw_cmd == 0x0Au || s->fw_cmd == 0xDBu) s->fw_status &= ~0x02u;
		s->cs_active = false;
		s->fw_stage = 0;
	}
	return rx;
}

void nds_spi_transfer_byte(bb_nds *nds, uint8_t val)
{
	nds_spi *s = &nds->spi;
	if (!(s->cnt & (1u << 15))) { s->data = 0; return; }
	bool hold_cs = (s->cnt & (1u << 11)) != 0;
	unsigned dev = (s->cnt >> 8) & 3u;

	if (dev == 0u) {
		s->data = spi_pmic_byte(s, val, hold_cs);
	} else if (dev == 1u) {
		s->data = spi_firmware_byte(s, val, hold_cs);
	} else if (dev == 2u) {
		/* TSC2046 touchscreen controller (GBATEK: DS Touchscreen Controller). */
		uint8_t out = 0;
		if (s->tsc_byte == 0u) out = (uint8_t)((s->tsc_out >> 5) & 0x7Fu);
		else if (s->tsc_byte == 1u) out = (uint8_t)((s->tsc_out << 3) & 0xF8u);
		if (s->tsc_byte < 2u) s->tsc_byte++;
		if (val & 0x80u) {
			unsigned chan = (val >> 4) & 7u;
			s->tsc_cmd = val;
			s->tsc_byte = 0;
			switch (chan) {
			case 0u: s->tsc_out = 0x0700u; break; /* TEMP0 */
			case 1u: s->tsc_out = nds->touching ? (uint16_t)(nds->touch_y << 4) : 0x0FFFu; break; /* Y */
			case 2u: s->tsc_out = 0x0000u; break; /* VBAT (tied to GND on NDS) */
			case 3u: s->tsc_out = nds->touching ? 0x0400u : 0x0000u; break; /* Z1 pressure */
			case 4u: s->tsc_out = nds->touching ? 0x0B00u : 0x0FFFu; break; /* Z2 pressure */
			case 5u: s->tsc_out = nds->touching ? (uint16_t)(nds->touch_x << 4) : 0x0000u; break; /* X */
			case 6u: s->tsc_out = 0x0800u; break; /* AUX / Mic mid-scale */
			case 7u: s->tsc_out = 0x0740u; break; /* TEMP1 */
			default: s->tsc_out = 0u; break;
			}
			if (val & 0x08u) s->tsc_out &= 0x0FF0u; /* 8-bit conversion mode (bit 3) */
		}
		s->data = out;
		if (!hold_cs) s->tsc_byte = 2u;
	} else {
		s->data = 0;
	}
	if (s->cnt & (1u << 14))
		nds_irq_raise(nds, 1, NDS_IRQ_SPI);
}
