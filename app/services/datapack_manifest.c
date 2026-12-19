#include "datapack_internal.h"
#include "cold_code.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(BB_USE_RESIDENT_MODULE)
#include "resident_module.h"
#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

enum dp_kind dp_section_kind(const dp_section *s)
{
	const bb_resident_exports *api = bb_resident_exports_get();
	return api ? api->datapack_manifest->kind(s) : DP_UNKNOWN;
}

bool dp_parse(const char *json, size_t n, dp_manifest *m)
{
	const bb_resident_exports *api = bb_resident_exports_get();
	return api && api->datapack_manifest->parse(json, n, m);
}
#else
#ifdef BB_RESIDENT_MODULE_BUILD
#define dp_section_kind mod_dp_section_kind
#define dp_parse mod_dp_parse
#endif

typedef struct { const char *p, *end; } parser;
typedef struct {
	unsigned number;
	char string[81];
	char type;
} value;

static char peek(parser *r)
{
	while (r->p != r->end && strchr(" \r\n\t", *r->p)) r->p++;
	return r->p == r->end ? 0 : *r->p;
}

static bool take(parser *r, char c)
{
	if (peek(r) != c) return false;
	r->p++;
	return true;
}

static bool string(parser *r, char *out, size_t cap)
{
	if (!take(r, '"')) return false;
	for (size_t i = 0; r->p != r->end; i++) {
		unsigned char c = *r->p++;
		if (c == '"') { out[i] = 0; return true; }
		if (i + 1 == cap || c < 32 || c > 126 || c == '\\') return false;
		out[i] = c;
	}
	return false;
}

static bool digit(char c) { return c >= '0' && c <= '9'; }
static bool alnum_ascii(char c) { return digit(c) || (c >= 'a' && c <= 'z'); }

static bool scalar(parser *r, value *v)
{
	char c = peek(r);
	v->number = 0;
	v->type = c == '"' ? 's' : (c == 't' || c == 'f') ? 'b' : 'n';
	if (v->type == 's') return string(r, v->string, sizeof(v->string));
	if (v->type == 'b') {
		const char *word = c == 't' ? "true" : "false";
		size_t n = strlen(word);
		if ((size_t)(r->end - r->p) < n || memcmp(r->p, word, n)) return false;
		r->p += n;
		v->number = c == 't';
		return true;
	}
	if (!digit(c) || (c == '0' && r->end - r->p > 1 && digit(r->p[1]))) return false;
	for (unsigned n = 0; r->p != r->end && digit(*r->p); n++) {
		if (n == 9) return false;
		v->number = v->number * 10 + (*r->p++ - '0');
	}
	return true;
}

static int member(parser *r, const char *const *names, unsigned count, unsigned *seen)
{
	char key[32];
	if (!string(r, key, sizeof(key)) || !take(r, ':')) return -2;
	for (unsigned i = 0; i < count; i++) {
		if (strcmp(key, names[i])) continue;
		if (*seen & (1u << i)) return -2;
		*seen |= 1u << i;
		return i;
	}
	return -1;
}

enum dp_kind dp_section_kind(const dp_section *s)
{
	static const char *const names[] = {"cheats-ps1", "cheats-gba", "cheats-gb",
#ifdef BB_CHEAT_EXTENDED_KEY
 "cheats-nes",
#endif
 "game-settings"};
	for (unsigned i = 0; i < DP_UNKNOWN; i++)
		if (!strcmp(s->name, names[i])) return i;
	return DP_UNKNOWN;
}

static bool section_name(const char *p)
{
	if (!alnum_ascii(*p)) return false;
	for (; *p; p++)
		if (!alnum_ascii(*p) && (*p != '-' || !alnum_ascii(p[1]))) return false;
	return true;
}

static bool file_name(const char *p)
{
	if (!alnum_ascii(*p) || !strcmp(p, "manifest.json") || strstr(p, "..")) return false;
	for (; *p; p++)
		if (!alnum_ascii(*p) && !strchr("._-", *p)) return false;
	return true;
}

static bool sha256(const char *p)
{
	return strlen(p) == 64 && strspn(p, "0123456789abcdef") == 64;
}

static bool copy_string(char *dst, size_t cap, value *v)
{
	if (v->type != 's' || strlen(v->string) >= cap) return false;
	strcpy(dst, v->string);
	return true;
}

static bool section(parser *r, dp_section *s)
{
	static const char *const keys[] = {"name", "file", "sha256", "format", "size", "version", "schema", "defaults"};
	unsigned seen = 0;
	if (!take(r, '{')) return false;
	do {
		value v;
		int id = member(r, keys, sizeof(keys) / sizeof(*keys), &seen);
		if (id == -2 || !scalar(r, &v)) return false;
		switch (id) {
		case -1: break;
		case 0: if (!copy_string(s->name, sizeof(s->name), &v)) return false; break;
		case 1: if (!copy_string(s->file, sizeof(s->file), &v)) return false; break;
		case 2: if (!copy_string(s->sha, sizeof(s->sha), &v)) return false; break;
		default: {
			unsigned *fields[] = {&s->format, &s->size, &s->version, &s->schema, &s->defaults};
			if (v.type != 'n' || !v.number || (id >= 5 && v.number > DP_PACK_MAX)) return false;
			*fields[id - 3] = v.number;
		}
		}
	} while (take(r, ','));
	if (!take(r, '}') || !section_name(s->name) || !file_name(s->file) || !sha256(s->sha)) return false;
	enum dp_kind kind = dp_section_kind(s);
	unsigned cap = kind < DP_SETTINGS ? 4u << 20 : kind == DP_SETTINGS ? DP_SETTINGS_MAX : 1u << 20;
#ifdef BB_CHEAT_EXTENDED_KEY
 if(kind==DP_NES && (strcmp(s->file,"cheats-nes.bbc") || s->size > (1u<<20)))return false;
#endif
	return seen == (kind == DP_SETTINGS ? 0xff : 0x1f) && s->size <= cap;
}

static bool sections(parser *r, dp_manifest *m)
{
	if (!take(r, '[')) return false;
	if (take(r, ']')) return true;
	unsigned total = 0;
	do {
		if (m->count == DP_SECTIONS_MAX) return false;
		dp_section *s = &m->sections[m->count];
		if (!section(r, s)) return false;
		for (unsigned i = 0; i < m->count; i++)
			if (!strcmp(s->name, m->sections[i].name) || !strcmp(s->file, m->sections[i].file)) return false;
		m->count++;
		total += s->size;
	} while (take(r, ','));
	return total <= (8u << 20) && take(r, ']');
}

static unsigned decimal(const char *p, unsigned n)
{
	unsigned v = 0;
	while (n--) v = v * 10 + (*p++ - '0');
	return v;
}

static bool date_ok(const char *p)
{
	static const unsigned days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
	if (strlen(p) != 10) return false;
	for (unsigned i = 0; i < 10; i++)
		if (i == 4 || i == 7 ? p[i] != '-' : !digit(p[i])) return false;
	unsigned year = decimal(p, 4), month = decimal(p + 5, 2), day = decimal(p + 8, 2);
	bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
	return year && month >= 1 && month <= 12 && day >= 1 && day <= days[month - 1] + (month == 2 && leap);
}

bool dp_parse(const char *json, size_t n, dp_manifest *m)
{
	static const char *const keys[] = {"format", "pack", "date", "app_min", "builtin", "sections"};
	if (!json || n > DP_MANIFEST_MAX || memchr(json, 0, n)) return false;
	*m = (dp_manifest){0};
	parser r = {json, json + n};
	if (!take(&r, '{')) return false;
	unsigned seen = 0;
	do {
		value v;
		int id = member(&r, keys, sizeof(keys) / sizeof(*keys), &seen);
		if (id == -2) return false;
		if (id == 5) {
			if (!sections(&r, m)) return false;
			continue;
		}
		if (!scalar(&r, &v)) return false;
		switch (id) {
		case -1: break;
		case 0: if (v.type != 'n' || v.number != 1) return false; break;
		case 1: if (v.type != 'n' || !v.number || v.number > DP_PACK_MAX) return false; m->pack = v.number; break;
		case 2: if (!copy_string(m->date, sizeof(m->date), &v) || !date_ok(m->date)) return false; break;
		case 3: if (v.type != 'n' || v.number > 65535) return false; m->app_min = v.number; break;
		case 4: if (v.type != 'b') return false; m->builtin = v.number; break;
		}
	} while (take(&r, ','));
	return take(&r, '}') && !peek(&r) && seen == 0x3f && (!m->builtin || !m->count);
}

#ifdef BB_RESIDENT_MODULE_BUILD
const bb_datapack_manifest_api datapack_manifest_api = {
	.parse = dp_parse,
	.kind = dp_section_kind,
};
#endif
#endif

#ifndef BB_RESIDENT_MODULE_BUILD
bool dp_read(const char *path, dp_manifest *m)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	char *buf = malloc(DP_MANIFEST_MAX + 1);
	size_t len = buf ? fread(buf, 1, DP_MANIFEST_MAX + 1, f) : 0;
	bool ok = buf && !ferror(f) && dp_parse(buf, len, m);
	fclose(f);
	free(buf);
	return ok;
}
#endif
