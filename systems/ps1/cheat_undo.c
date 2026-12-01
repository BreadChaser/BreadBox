#include "cheat_undo.h"
#include "cold_code.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
BB_MENU_OBJECT;   /* menu code: its strings and tables go to the linker gaps */
typedef struct { uint32_t off; uint16_t old, wrote; uint8_t width; } undo_t;
typedef struct { char *code; undo_t *undo; int n; } applied_t;
struct cheat_undo { applied_t *applied; int napplied; };

BB_MENU_CODE void cheat_undo_forget(cheat_undo **state)
{
	cheat_undo *u = *state;
	for (int i = 0; u && i < u->napplied; i++) {
		free(u->applied[i].code);
		free(u->applied[i].undo);
	}
	if (u)
		free(u->applied);
	free(u);
	*state = NULL;
}

BB_MENU_CODE void cheat_undo_clear_saved(cheat_undo *u)
{
	for (int i = 0; u && i < u->napplied; i++) {
		free(u->applied[i].undo);
		u->applied[i].undo = NULL;
		u->applied[i].n = 0;
	}
}

static BB_MENU_CODE uint16_t ram_read(const uint8_t *ram, uint32_t off, unsigned width)
{
	return width == 2 ? (uint16_t)(ram[off] | ram[off + 1] << 8) : ram[off];
}

static BB_MENU_CODE void ram_write(uint8_t *ram, uint32_t off, unsigned width, uint16_t v, void (*invalidate)(uint32_t, unsigned))
{
	ram[off] = (uint8_t)v;
	if (width == 2)
		ram[off + 1] = (uint8_t)(v >> 8);
	if (invalidate)
		invalidate(off & ~3u, ((off & 3) + width + 3) & ~3u);   // code that was patched is translated again
}

static BB_MENU_CODE unsigned hexval(const char *s, unsigned n)
{
	unsigned v = 0;
	while (n--) {
		char c = *s++;
		v = v * 16 + (unsigned)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10);
	}
	return v;
}

// the fixed writes of a code ("AAAAAAAA VVVV" lines, any separators), with the bytes now at their places
static BB_MENU_CODE void note(cheat_undo *st, const char *code, uint8_t *ram)
{
	undo_t *u = NULL;
	int n = 0, cap = 0;
	for (const char *p = code; ram && *p; ) {   // no RAM (the game is only starting): the old bytes are not there yet, nothing is remembered
		while (*p && !isxdigit((unsigned char)*p))
			p++;
		const char *a = p;
		while (isxdigit((unsigned char)*p))
			p++;
		size_t la = (size_t)(p - a);
		const char *v;
		if (la == 12) { v = a + 8; la = 8; }
		else {
			while (*p && !isxdigit((unsigned char)*p))
				p++;
			v = p;
			while (isxdigit((unsigned char)*p))
				p++;
			if (la != 8 || p - v != 4)
				continue;
		}
		unsigned addr = hexval(a, 8), val = hexval(v, 4);
		unsigned width = (addr >> 24) == 0x80 ? 2 : (addr >> 24) == 0x30 ? 1 : 0;
		uint32_t off = addr & 0x1FFFFF;
		if (!width || off + width > 0x200000)
			continue;
		if (n == cap) {
			undo_t *grown = realloc(u, (size_t)(cap = cap ? cap * 2 : 4) * sizeof(*u));
			if (!grown) {
				free(u);
				return;   // no room to remember: this code will not be put back
			}
			u = grown;
		}
		u[n++] = (undo_t){ off, ram_read(ram, off, width), (uint16_t)(width == 2 ? val : (val & 0xFF)), (uint8_t)width };
	}
	applied_t *grown = realloc(st->applied, (size_t)(st->napplied + 1) * sizeof(*st->applied));
	if (grown)
		st->applied = grown;   // the old block is gone either way
	char *copy = grown ? strdup(code) : NULL;
	if (!grown || !copy) {
		free(u);
		free(copy);
		return;
	}
	st->applied[st->napplied++] = (applied_t){ copy, u, n };
}

static BB_MENU_CODE bool listed(const char *const *codes, int n, const char *code)
{
	for (int i = 0; i < n; i++)
		if (!strcmp(codes[i], code))
			return true;
	return false;
}

BB_MENU_CODE void cheat_undo_sync(cheat_undo **state, const char *const *codes, int n, uint8_t *ram, void (*invalidate)(uint32_t, unsigned))
{
	if (!*state)
		*state = calloc(1, sizeof(**state));
	cheat_undo *st = *state;
	if (!st)
		return;   // no memory to remember with: nothing is put back
	for (int i = 0; i < st->napplied; ) {
		applied_t *a = &st->applied[i];
		if (listed(codes, n, a->code)) {
			i++;
			continue;
		}
		for (int j = a->n - 1; ram && j >= 0; j--)
			if (ram_read(ram, a->undo[j].off, a->undo[j].width) == a->undo[j].wrote)
				ram_write(ram, a->undo[j].off, a->undo[j].width, a->undo[j].old, invalidate);
		free(a->code);
		free(a->undo);
		memmove(a, a + 1, (size_t)(st->napplied - i - 1) * sizeof(*a));
		st->napplied--;
	}
	for (int i = 0; i < n; i++) {
		bool known = false;
		for (int j = 0; j < st->napplied && !known; j++)
			known = !strcmp(st->applied[j].code, codes[i]);
		if (!known)
			note(st, codes[i], ram);
	}
}
