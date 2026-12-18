/* PlayStation cheat undo tracker (menu/pause/launch-prep cheat sync only).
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
extern void *mod_calloc(size_t n, size_t size);
extern void *mod_realloc(void *p, size_t size);
extern void mod_free(void *p);
extern char *mod_strdup(const char *s);
#define CU_CALLOC mod_calloc
#define CU_REALLOC mod_realloc
#define CU_FREE mod_free
#define CU_STRDUP mod_strdup
#define CU_FN
typedef struct cheat_undo cheat_undo;
#else
#include <stdlib.h>
#include <string.h>
#include "cold_code.h"
#define CU_CALLOC calloc
#define CU_REALLOC realloc
#define CU_FREE free
#define CU_STRDUP strdup
#define CU_FN BB_MENU_CODE
#endif

typedef struct { uint32_t off; uint16_t old, wrote; uint8_t width; } cu_undo_t;
typedef struct { char *code; cu_undo_t *undo; int n; } cu_applied_t;
struct cheat_undo { cu_applied_t *applied; int napplied; };

static CU_FN bool cu_isxdigit(unsigned char c)
{
 return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

#ifdef BB_RESIDENT_MODULE_BUILD
void mod_cheat_undo_forget(cheat_undo **state)
#else
CU_FN void cheat_undo_forget(cheat_undo **state)
#endif
{
 cheat_undo *u = *state;
 for (int i = 0; u && i < u->napplied; i++) {
  CU_FREE(u->applied[i].code);
  CU_FREE(u->applied[i].undo);
 }
 if (u)
  CU_FREE(u->applied);
 CU_FREE(u);
 *state = NULL;
}

#ifdef BB_RESIDENT_MODULE_BUILD
void mod_cheat_undo_clear_saved(cheat_undo *u)
#else
CU_FN void cheat_undo_clear_saved(cheat_undo *u)
#endif
{
 for (int i = 0; u && i < u->napplied; i++) {
  CU_FREE(u->applied[i].undo);
  u->applied[i].undo = NULL;
  u->applied[i].n = 0;
 }
}

static CU_FN uint16_t cu_ram_read(const uint8_t *ram, uint32_t off, unsigned width)
{
 return width == 2 ? (uint16_t)(ram[off] | ram[off + 1] << 8) : ram[off];
}

static CU_FN void cu_ram_write(uint8_t *ram, uint32_t off, unsigned width, uint16_t v, void (*invalidate)(uint32_t, unsigned))
{
 ram[off] = (uint8_t)v;
 if (width == 2)
  ram[off + 1] = (uint8_t)(v >> 8);
 if (invalidate)
  invalidate(off & ~3u, ((off & 3) + width + 3) & ~3u);
}

static CU_FN unsigned cu_hexval(const char *s, unsigned n)
{
 unsigned v = 0;
 while (n--) {
  char c = *s++;
  v = v * 16 + (unsigned)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
 }
 return v;
}

static CU_FN void cu_note(cheat_undo *st, const char *code, uint8_t *ram)
{
 cu_undo_t *u = NULL;
 int n = 0, cap = 0;
 for (const char *p = code; ram && *p; ) {
  while (*p && !cu_isxdigit((unsigned char)*p))
   p++;
  const char *a = p;
  while (cu_isxdigit((unsigned char)*p))
   p++;
  size_t la = (size_t)(p - a);
  const char *v;
  if (la == 12) { v = a + 8; la = 8; }
  else {
   while (*p && !cu_isxdigit((unsigned char)*p))
    p++;
   v = p;
   while (cu_isxdigit((unsigned char)*p))
    p++;
   if (la != 8 || p - v != 4)
    continue;
  }
  unsigned addr = cu_hexval(a, 8), val = cu_hexval(v, 4);
  unsigned width = (addr >> 24) == 0x80 ? 2 : (addr >> 24) == 0x30 ? 1 : 0;
  uint32_t off = addr & 0x1FFFFF;
  if (!width || off + width > 0x200000)
   continue;
  if (n == cap) {
   cu_undo_t *grown = CU_REALLOC(u, (size_t)(cap = cap ? cap * 2 : 4) * sizeof(*u));
   if (!grown) {
    CU_FREE(u);
    return;
   }
   u = grown;
  }
  u[n++] = (cu_undo_t){ off, cu_ram_read(ram, off, width), (uint16_t)(width == 2 ? val : (val & 0xFF)), (uint8_t)width };
 }
 cu_applied_t *grown = CU_REALLOC(st->applied, (size_t)(st->napplied + 1) * sizeof(*st->applied));
 if (grown)
  st->applied = grown;
 char *copy = grown ? CU_STRDUP(code) : NULL;
 if (!grown || !copy) {
  CU_FREE(u);
  CU_FREE(copy);
  return;
 }
 st->applied[st->napplied++] = (cu_applied_t){ copy, u, n };
}

static CU_FN bool cu_listed(const char *const *codes, int n, const char *code)
{
 for (int i = 0; i < n; i++)
  if (!strcmp(codes[i], code))
   return true;
 return false;
}

#ifdef BB_RESIDENT_MODULE_BUILD
void mod_cheat_undo_sync(cheat_undo **state, const char *const *codes, int n, uint8_t *ram, void (*invalidate)(uint32_t, unsigned))
#else
CU_FN void cheat_undo_sync(cheat_undo **state, const char *const *codes, int n, uint8_t *ram, void (*invalidate)(uint32_t, unsigned))
#endif
{
 if (!*state)
  *state = CU_CALLOC(1, sizeof(**state));
 cheat_undo *st = *state;
 if (!st)
  return;
 for (int i = 0; i < st->napplied; ) {
  cu_applied_t *a = &st->applied[i];
  if (cu_listed(codes, n, a->code)) {
   i++;
   continue;
  }
  for (int j = a->n - 1; ram && j >= 0; j--)
   if (cu_ram_read(ram, a->undo[j].off, a->undo[j].width) == a->undo[j].wrote)
    cu_ram_write(ram, a->undo[j].off, a->undo[j].width, a->undo[j].old, invalidate);
  CU_FREE(a->code);
  CU_FREE(a->undo);
  memmove(a, a + 1, (size_t)(st->napplied - i - 1) * sizeof(*a));
  st->napplied--;
 }
 for (int i = 0; i < n; i++) {
  bool known = false;
  for (int j = 0; j < st->napplied && !known; j++)
   known = !strcmp(st->applied[j].code, codes[i]);
  if (!known)
   cu_note(st, codes[i], ram);
 }
}
