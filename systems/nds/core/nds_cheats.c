/* Clean-room Action Replay DS (ARDS) cheat parser and per-frame interpreter.
 * GPL-2.0-or-later. Written cleanly from documented ARDS code-type specifications:
 *   0x0: 32-bit write [addr+off] = val
 *   0x1: 16-bit write [addr+off] = val
 *   0x2: 8-bit write  [addr+off] = val
 *   0x3..0x6: 32-bit conditionals (>, <, ==, !=) on [addr] (or [off] if addr==0)
 *   0x7..0xA: 16-bit masked conditionals (>, <, ==, !=) with mask=~(val>>16), cmp=val&0xFFFF
 *   0xB: pointer load: offset = read32(addr + offset)
 *   0xC: loop repeat count+1 times (ends at 0xD1 or 0xD2)
 *   0xD0: end-if, 0xD1: next loop, 0xD2: end all / clear regs, 0xD3: set offset = val
 *   0xD4: data_reg += val, 0xD5: data_reg = val
 *   0xD6/0xD7/0xD8: store 32/16/8-bit data_reg to [val+off] and increment off by 4/2/1
 *   0xD9/0xDA/0xDB: load 32/16/8-bit data_reg from [val+off]
 *   0xDC: offset += val
 *   0xE: multi-byte patch (writes `val` bytes from subsequent code words to [addr+off])
 *   0xF: memory copy (`val` bytes from [offset] to [addr]) */
#include <ctype.h>
#include <string.h>
#include "nds_cheats.h"
#include "nds_internal.h"

void bb_nds_cheats_reset(bb_nds_cheat_engine *eng)
{
	if (!eng) return;
	memset(eng, 0, sizeof(*eng));
}

static bool parse_hex8(const char **pp, uint32_t *out)
{
	const char *p = *pp;
	while (*p && (isspace((unsigned char)*p) || *p == '+' || *p == ',' || *p == ';'))
		p++;
	if (!*p) return false;
	uint32_t v = 0;
	unsigned digits = 0;
	while (digits < 8u && isxdigit((unsigned char)*p)) {
		unsigned d = (*p >= '0' && *p <= '9') ? (unsigned)(*p - '0')
		           : ((*p >= 'a' && *p <= 'f') ? (unsigned)(*p - 'a' + 10)
		                                       : (unsigned)(*p - 'A' + 10));
		v = (v << 4) | d;
		p++;
		digits++;
	}
	if (digits != 8u) return false;
	*pp = p;
	*out = v;
	return true;
}

bool bb_nds_cheats_set(bb_nds_cheat_engine *eng, unsigned index, bool enabled, const char *code)
{
	if (!eng || index >= BB_NDS_CHEATS_MAX_ENTRIES) return false;
	bb_nds_cheat_entry *e = &eng->entries[index];
	memset(e, 0, sizeof(*e));
	if (!code || !*code) return false;

	const char *p = code;
	while (e->count < BB_NDS_CHEATS_MAX_WORDS) {
		uint32_t w0 = 0, w1 = 0;
		const char *saved = p;
		if (!parse_hex8(&p, &w0)) {
			while (*saved && (isspace((unsigned char)*saved) || *saved == '+' || *saved == ',' || *saved == ';'))
				saved++;
			if (*saved == '\0') break;
			e->count = 0;
			return false;
		}
		if (!parse_hex8(&p, &w1)) {
			e->count = 0;
			return false;
		}
		e->op[e->count] = w0;
		e->val[e->count] = w1;
		e->count++;
	}
	e->enabled = enabled && (e->count > 0u);
	return e->count > 0u;
}

static uint32_t ar_read32(bb_nds *nds, uint32_t addr) { return nds_arm9_read32(nds, addr); }
static uint16_t ar_read16(bb_nds *nds, uint32_t addr) { return nds_arm9_read16(nds, addr); }
static uint8_t  ar_read8(bb_nds *nds, uint32_t addr)  { return nds_arm9_read8(nds, addr); }

static void exec_dtype_op(bb_nds *nds, unsigned sub, uint32_t val, uint32_t *offset, uint32_t *data_reg)
{
	switch (sub) {
	case 0x3u: *offset = val; break;
	case 0x4u: *data_reg += val; break;
	case 0x5u: *data_reg = val; break;
	case 0x6u: bb_nds_cheat_write(nds, val + *offset, *data_reg, 4u); *offset += 4u; break;
	case 0x7u: bb_nds_cheat_write(nds, val + *offset, *data_reg & 0xFFFFu, 2u); *offset += 2u; break;
	case 0x8u: bb_nds_cheat_write(nds, val + *offset, *data_reg & 0xFFu, 1u); *offset += 1u; break;
	case 0x9u: *data_reg = ar_read32(nds, val + *offset); break;
	case 0xAu: *data_reg = ar_read16(nds, val + *offset); break;
	case 0xBu: *data_reg = ar_read8(nds, val + *offset); break;
	case 0xCu: *offset += val; break;
	default: break;
	}
}

static void exec_etype_patch(const bb_nds_cheat_entry *e, bb_nds *nds, uint32_t dst, uint32_t val, unsigned *idx)
{
	uint32_t rem = val;
	unsigned lines = (val + 7u) / 8u;
	for (unsigned l = 0; l < lines && (*idx + 1u) < e->count; l++) {
		(*idx)++;
		uint32_t pair[2] = { e->op[*idx], e->val[*idx] };
		for (unsigned w = 0; w < 2u && rem > 0u; w++) {
			for (unsigned b = 0; b < 4u && rem > 0u; b++) {
				bb_nds_cheat_write(nds, dst++, (pair[w] >> (b * 8u)) & 0xFFu, 1u);
				rem--;
			}
		}
	}
}

static void exec_entry(const bb_nds_cheat_entry *e, bb_nds *nds)
{
	uint32_t offset = 0, data_reg = 0, cond_stack = 0;
	unsigned cond_depth = 0, loop_count = 0, loop_start = 0, steps = 0;
	bool in_loop = false;

	for (unsigned i = 0; i < e->count && steps < 4096u; i++, steps++) {
		uint32_t op = e->op[i], val = e->val[i];
		unsigned type = op >> 28;
		uint32_t addr = op & 0x0FFFFFFFu;

		if (type == 0xDu) {
			unsigned sub = (op >> 24) & 0xFu;
			if (sub == 0x0u) {
				if (cond_depth > 0u) { cond_depth--; cond_stack &= ~(1u << cond_depth); }
				continue;
			}
			if (sub == 0x1u) {
				if (in_loop && loop_count > 0u) { loop_count--; i = loop_start; }
				else in_loop = false;
				continue;
			}
			if (sub == 0x2u) {
				if (in_loop && loop_count > 0u) { loop_count--; i = loop_start; }
				else { in_loop = false; cond_depth = 0; cond_stack = 0; offset = 0; data_reg = 0; }
				continue;
			}
		}

		if (cond_stack != 0u) {
			if (type >= 0x3u && type <= 0xAu && cond_depth < 31u) {
				cond_stack |= (1u << cond_depth++);
			} else if (type == 0xEu) {
				i += (val + 7u) / 8u;
			}
			continue;
		}

		switch (type) {
		case 0x0u: bb_nds_cheat_write(nds, addr + offset, val, 4u); break;
		case 0x1u: bb_nds_cheat_write(nds, addr + offset, val & 0xFFFFu, 2u); break;
		case 0x2u: bb_nds_cheat_write(nds, addr + offset, val & 0xFFu, 1u); break;
		case 0x3u: case 0x4u: case 0x5u: case 0x6u: {
			uint32_t cur = ar_read32(nds, addr ? addr : offset);
			bool ok = (type == 0x3u) ? (val > cur) : (type == 0x4u) ? (val < cur)
			        : (type == 0x5u) ? (val == cur) : (val != cur);
			if (cond_depth < 31u) { if (!ok) cond_stack |= (1u << cond_depth); cond_depth++; }
			break;
		}
		case 0x7u: case 0x8u: case 0x9u: case 0xAu: {
			uint16_t mask = (uint16_t)(~(val >> 16)), cmp = (uint16_t)(val & 0xFFFFu);
			uint16_t cur = (uint16_t)(ar_read16(nds, addr ? addr : offset) & mask);
			bool ok = (type == 0x7u) ? (cmp > cur) : (type == 0x8u) ? (cmp < cur)
			        : (type == 0x9u) ? (cmp == cur) : (cmp != cur);
			if (cond_depth < 31u) { if (!ok) cond_stack |= (1u << cond_depth); cond_depth++; }
			break;
		}
		case 0xBu: offset = ar_read32(nds, addr + offset); break;
		case 0xCu: loop_count = val; loop_start = i; in_loop = true; break;
		case 0xDu: exec_dtype_op(nds, (op >> 24) & 0xFu, val, &offset, &data_reg); break;
		case 0xEu: exec_etype_patch(e, nds, addr + offset, val, &i); break;
		case 0xFu: {
			uint32_t len = val > 4096u ? 4096u : val;
			for (uint32_t k = 0; k < len; k++)
				bb_nds_cheat_write(nds, addr + k, ar_read8(nds, offset + k), 1u);
			break;
		}
		default: break;
		}
	}
}

void bb_nds_cheats_apply(const bb_nds_cheat_engine *eng, bb_nds *nds)
{
	if (!eng || !nds) return;
	for (unsigned i = 0; i < BB_NDS_CHEATS_MAX_ENTRIES; i++) {
		if (eng->entries[i].enabled && eng->entries[i].count > 0u)
			exec_entry(&eng->entries[i], nds);
	}
}
