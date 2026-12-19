/* GBA CodeBreaker cheat code validator (menu/pause/launch-prep cheat validation only).
 * Included directly in host builds; compiled standalone into modules/resident/resident.bbm on 3DS.
 * GPL-2.0-or-later. */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef BB_RESIDENT_MODULE_BUILD
#ifndef __arm__
#include <string.h>
#else
#include "mod_libc.h"
#endif
#define GC_FN
#else
#include <string.h>
#include "cold_code.h"
#define GC_FN BB_MENU_CODE
#endif

enum { GC_MAX_WORDS = 64, GC_CODE_MAX = 1024 };

static GC_FN bool gc_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static GC_FN unsigned gc_digit(char c) { return (unsigned)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); }

/* gba-core/cheats.c cheat_parse, step for step: every character that is not a hex digit is a space, and a word is
 * sscanf("%08x %04hx") at a position that moves on by exactly 13, then over spaces. What it would not parse is not valid. */
static GC_FN bool gc_words_of(const char *code, uint32_t *addr, uint16_t *val, unsigned *count)
{
 size_t len = strlen(code);
 char buf[GC_CODE_MAX];
 if (len >= GC_CODE_MAX) return false;
 for (size_t i = 0; i <= len; i++) buf[i] = gc_hex(code[i]) ? code[i] : (code[i] ? ' ' : 0);
 size_t pos = 0;
 unsigned n = 0;
 while (pos < len) {
  size_t p = pos;
  uint32_t x = 0;
  unsigned d = 0, y = 0, e = 0;
  while (buf[p] == ' ') p++;
  while (d < 8 && gc_hex(buf[p])) { x = x * 16 + gc_digit(buf[p]); p++; d++; }
  if (!d) break;
  while (buf[p] == ' ') p++;
  while (e < 4 && gc_hex(buf[p])) { y = y * 16 + gc_digit(buf[p]); p++; e++; }
  if (!e) break;
  addr[n] = x;
  val[n] = (uint16_t)y;
  n++;
  pos += 13;
  while (pos < len && buf[pos] == ' ') pos++;
  if (n >= GC_MAX_WORDS) break;
 }
 *count = n;
 return n && pos >= len;
}

/* the bytes a write may reach in each region (main RAM, I/O, palette, video RAM, object RAM, cartridge RAM); 0: not writable */
static GC_FN uint32_t gc_region_size(uint32_t addr)
{
 switch ((addr >> 24) & 15) {
 case 2: return 0x40000;
 case 3: return 0x8000;
 case 4: return 0x400;
 case 5: return 0x400;
 case 6: return 0x18000;
 case 7: return 0x400;
 case 14: return 0x10000;
 }
 return 0;
}
static GC_FN bool gc_can_read(uint32_t addr) { unsigned r = (addr >> 24) & 15; return r >= 2 && r <= 14; }
static GC_FN bool gc_fits(uint32_t addr, uint32_t first_offset_extra, uint32_t bytes)
{
 uint32_t size = gc_region_size(addr), off = (addr & 0xFFFFFF) + first_offset_extra;
 return size && (addr & 0xFFFFFF) < size && off + bytes <= size;
}
static GC_FN bool gc_conditional(uint32_t op) { return op == 7 || op == 10 || op == 11 || op == 12 || op == 13 || op == 15; }
static GC_FN bool gc_payload_word(uint32_t addr) { uint32_t op = addr >> 28; return op != 1 && op != 9; }

#ifdef BB_RESIDENT_MODULE_BUILD
bool mod_codebreaker_valid(const char *code)
#else
GC_FN bool gba_cheat_code_valid(const char *code)
#endif
{
 uint32_t addr[GC_MAX_WORDS];
 uint16_t val[GC_MAX_WORDS];
 unsigned n = 0;
 if (!code || !gc_words_of(code, addr, val, &n)) return false;
 for (unsigned i = 0; i < n; i++) {
  uint32_t op = addr[i] >> 28, a = addr[i] & 0x0FFFFFFF;
  if (op == 9) return false;
  if (op == 0 || op == 1) continue;
  if (op == 13) { if (addr[i] != 0xD0000020u || !val[i] || val[i] > 0x3FF || (val[i] & (val[i] - 1))) return false; continue; }
  if (op == 4 || op == 5) {
   if (i && gc_conditional(addr[i - 1] >> 28)) return false;
   if (!gc_region_size(a)) return false;
   if (op == 4) {
    if (i + 1 >= n || !gc_payload_word(addr[i + 1])) return false;
    uint32_t count = addr[i + 1] & 0xFFFF, step = val[i + 1];
    if (!count || count > 0x400 || !gc_fits(a, (count - 1) * step, 2)) return false;
    i++;
   } else {
    uint32_t bytes = (uint32_t)val[i] * 2, need = (bytes + 5) / 6;
    if (!val[i] || i + need > n - 1 || !gc_fits(a, 0, bytes)) return false;
    for (uint32_t k = 1; k <= need; k++) if (!gc_payload_word(addr[i + k])) return false;
    i += need;
   }
   continue;
  }
  if (gc_conditional(op)) { if (!gc_can_read(a)) return false; continue; }
  uint32_t width = op == 3 ? 1 : (op == 14 && (a & 1)) ? 4 : 2;
  uint32_t base = op == 14 ? (a & ~1u) : a;
  if (op != 2 && op != 3 && op != 6 && op != 8 && op != 14) return false;
  if (!gc_fits(base, 0, width)) return false;
 }
 return true;
}
