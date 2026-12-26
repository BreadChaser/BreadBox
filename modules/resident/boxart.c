// Box art matching and the memory of what the server does not have.
// See boxart.h. Mirrors tools/boxart/make_table.py (title_key, rank).
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "boxart.h"
#include "bb_names.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#include "boxart_io.h"

static const bb_boxart_io *boxart_io;
void mod_boxart_bind(const bb_boxart_io *io)
{
	boxart_io = io &&
		io->fopen && io->fclose && io->fgetc && io->fgets &&
		io->fprintf && io->fread && io->fseek && io->ftell &&
		io->free && io->malloc && io->boot_alloc && io->realloc && io->lists_full && io->safe_begin && io->safe_finish &&
		io->safe_recover && io->safe_worker_note && io->snprintf && io->strcspn &&
		io->strdup && io->strtol ? io : NULL;
}
#define BOXART_REQUIRE_IO(result) do { if (!boxart_io) return result; } while (0)

static int ascii_upper(int c) { return c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c; }
static int ascii_lower(int c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; }
static bool ascii_space(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

#define fopen(...) boxart_io->fopen(__VA_ARGS__)
#define fclose(...) boxart_io->fclose(__VA_ARGS__)
#define fgetc(...) boxart_io->fgetc(__VA_ARGS__)
#define fgets(...) boxart_io->fgets(__VA_ARGS__)
#define fprintf(...) boxart_io->fprintf(__VA_ARGS__)
#define fread(...) boxart_io->fread(__VA_ARGS__)
#define fseek(...) boxart_io->fseek(__VA_ARGS__)
#define ftell(...) boxart_io->ftell(__VA_ARGS__)
#define free(...) boxart_io->free(__VA_ARGS__)
#define malloc(...) boxart_io->malloc(__VA_ARGS__)
#define realloc(...) boxart_io->realloc(__VA_ARGS__)
#define safe_begin(...) boxart_io->safe_begin(__VA_ARGS__)
#define safe_finish(...) boxart_io->safe_finish(__VA_ARGS__)
#define safe_recover(...) boxart_io->safe_recover(__VA_ARGS__)
#define safe_worker_note(...) boxart_io->safe_worker_note(__VA_ARGS__)
#define snprintf(...) boxart_io->snprintf(__VA_ARGS__)
#define strcspn(...) boxart_io->strcspn(__VA_ARGS__)
#define strdup(...) boxart_io->strdup(__VA_ARGS__)
#define strtol(...) boxart_io->strtol(__VA_ARGS__)
#undef toupper
#undef tolower
#undef isspace
#define toupper ascii_upper
#define tolower ascii_lower
#define isspace ascii_space
#define boxart_serial_norm mod_boxart_serial_norm
#define boxart_serial_from_cnf mod_boxart_serial_from_cnf
#define boxart_disc_serial mod_boxart_disc_serial
#define boxart_title_key mod_boxart_title_key
#define boxart_sanitize mod_boxart_sanitize
#define boxart_name_known mod_boxart_name_known
#define boxart_candidates mod_boxart_candidates
#define boxart_misses_load mod_boxart_misses_load
#define boxart_miss_known mod_boxart_miss_known
#define boxart_miss_add mod_boxart_miss_add
#define boxart_miss_remove mod_boxart_miss_remove
#define boxart_misses_clear mod_boxart_misses_clear
#define boxart_misses_save mod_boxart_misses_save
#define boxart_misses_free mod_boxart_misses_free
#define boxart_stat_get mod_boxart_stat_get
#define boxart_stat_set mod_boxart_stat_set
void mod_boxart_stat_set(const char *name, uint32_t a, uint32_t b);
#define boxart_user_get mod_boxart_user_get
#define boxart_user_set mod_boxart_user_set
#define boxart_user_clear mod_boxart_user_clear
#else
#include "safefile.h"
#define BOXART_REQUIRE_IO(result) ((void)0)
#endif

// ---------------------------------------------------------------- serials

static bool is_alpha(int c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'); }
static bool is_digit(int c) { return c >= '0' && c <= '9'; }

// A serial at the start of s: letters, an optional separator, digits (a '.'
// may sit inside them: "SLUS_006.94"). strict: the 4 + 5 shape of a normal
// disc, for text that merely contains a serial (a file name).
static bool serial_at(const char *s, bool strict, char out[10])
{
	int nl = 0, nd = 0;
	char l[5], d[6];
	int skip;
	while (is_alpha(s[nl]) && nl < 5)
		nl++;
	skip = nl;
	if (nl == 5 && (s[4] == 'P' || s[4] == 'p'))   // boot file "SLUSP012.06" is serial SLUS-01206 (Dragon Warrior VII)
		nl = 4;
	if (nl < (strict ? 4 : 2) || nl > 4)
		return false;
	for (int i = 0; i < nl; i++)
		l[i] = toupper((unsigned char)s[i]);
	s += skip;
	if (*s == '-' || *s == '_' || *s == ' ')
		s++;
	while (nd < 5 && (is_digit(*s) || (*s == '.' && nd == 3 && is_digit(s[1])))) {
		if (*s != '.')
			d[nd++] = *s;
		s++;
	}
	if (is_digit(*s) || nd < (strict ? 5 : 3))
		return false;
	memcpy(out, l, nl);
	memcpy(out + nl, d, nd);
	out[nl + nd] = 0;
	return true;
}

bool boxart_serial_norm(const char *in, char out[10])
{
	while (*in == ' ' || *in == '\t')
		in++;
	return serial_at(in, false, out);
}

// the first serial inside text (a file name), not in the middle of a word
static bool serial_in_text(const char *text, char out[10])
{
	for (const char *p = text; *p; p++)
		if (is_alpha(*p) && (p == text || !is_alpha(p[-1])) && serial_at(p, true, out))
			return true;
	return false;
}

bool boxart_serial_from_cnf(const char *cnf, char out[10])
{
	for (const char *p = cnf; *p; p++) {
		if (p != cnf && p[-1] != '\n' && p[-1] != '\r')
			continue;
		if (strncasecmp(p, "BOOT", 4))
			continue;
		const char *q = p + 4;
		while (*q == ' ' || *q == '\t')
			q++;
		if (*q++ != '=')
			continue;   // BOOT2, BOOTSTRAP ...
		while (*q == ' ' || *q == '\t')
			q++;
		const char *end = q;
		while (*end && *end != '\r' && *end != '\n' && *end != ';' && *end != ' ' && *end != '\t')
			end++;
		const char *name = q;
		for (const char *c = q; c < end; c++)
			if (*c == '\\' || *c == '/' || *c == ':')
				name = c + 1;
		char tok[32];
		size_t n = (size_t)(end - name);
		if (n >= sizeof(tok))
			return false;
		memcpy(tok, name, n);
		tok[n] = 0;
		return boxart_serial_norm(tok, out);
	}
	return false;
}

// ---------------------------------------------------------------- disc images

static bool read_sector(FILE *f, int ss, int off, uint32_t lba, uint8_t buf[2048])
{
	return fseek(f, (long)lba * ss + off, SEEK_SET) == 0 && fread(buf, 1, 2048, f) == 2048;
}

static uint32_t le32(const uint8_t *p)
{
	return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool image_serial(FILE *f, char out[10])
{
	static const int layouts[][2] = { { 2352, 16 }, { 2352, 24 }, { 2048, 0 }, { 2336, 8 } };
	uint8_t buf[2048];
	for (size_t l = 0; l < sizeof(layouts) / sizeof(layouts[0]); l++) {
		int ss = layouts[l][0], off = layouts[l][1];
		if (!read_sector(f, ss, off, 16, buf) || buf[0] != 1 || memcmp(buf + 1, "CD001", 5))
			continue;
		uint32_t dir = le32(buf + 158), dsize = le32(buf + 166);
		for (uint32_t s = 0; s < (dsize + 2047) / 2048 && s < 8; s++) {
			uint8_t d[2048];
			if (!read_sector(f, ss, off, dir + s, d))
				return false;
			for (int pos = 0; pos < 2048 && d[pos];) {
				int rl = d[pos], nl = pos + 32 < 2048 ? d[pos + 32] : 0;
				if (pos + 33 + nl > 2048)
					break;
				if (nl >= 10 && !strncasecmp((const char *)d + pos + 33, "SYSTEM.CNF", 10)) {
					uint32_t ext = le32(d + pos + 2), size = le32(d + pos + 10);
					uint8_t c[2049];
					if (size > 2048)
						size = 2048;
					if (!size || !read_sector(f, ss, off, ext, c))
						return false;
					c[size] = 0;
					return boxart_serial_from_cnf((const char *)c, out);
				}
				pos += rl;
			}
		}
		return false;
	}
	return false;
}

static const char *ext_of(const char *name)
{
	const char *dot = strrchr(name, '.');
	return dot ? dot : "";
}

// the first FILE of a cue sheet, next to the cue
static bool cue_first_file(const char *cue, char *out, size_t len)
{
	FILE *f = fopen(cue, "r");
	if (!f)
		return false;
	char line[512];
	bool ok = false;
	while (!ok && fgets(line, sizeof(line), f)) {
		const char *p = line;
		while (*p == ' ' || *p == '\t')
			p++;
		if (strncasecmp(p, "FILE", 4) || !isspace((unsigned char)p[4]))
			continue;
		p += 4;
		while (*p == ' ' || *p == '\t')
			p++;
		const char *e;
		if (*p == '"') {
			p++;
			e = strchr(p, '"');
		} else {
			e = p + strcspn(p, " \t\r\n");
		}
		if (!e || e == p)
			continue;
		const char *slash = strrchr(cue, '/');
		size_t dir = slash ? (size_t)(slash - cue) + 1 : 0;
		if (dir + (size_t)(e - p) >= len)
			continue;
		memcpy(out, cue, dir);
		memcpy(out + dir, p, (size_t)(e - p));
		out[dir + (size_t)(e - p)] = 0;
		ok = true;
	}
	fclose(f);
	return ok;
}

bool boxart_disc_serial(const char *path, char out[10])
{
	BOXART_REQUIRE_IO(false);
	const char *ext = ext_of(path);
	char bin[512];
	if (!strcasecmp(ext, ".cue")) {
		if (!cue_first_file(path, bin, sizeof(bin)))
			return false;
		path = bin;
	} else if (strcasecmp(ext, ".bin") && strcasecmp(ext, ".img") && strcasecmp(ext, ".iso") &&
	           strcasecmp(ext, ".mdf")) {
		return false;
	}
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	bool ok = image_serial(f, out);
	fclose(f);
	return ok;
}

// ---------------------------------------------------------------- names

void boxart_sanitize(const char *name, char *out, size_t len)
{
	size_t n = 0;
	for (const char *p = name; *p && n + 1 < len; p++)
		out[n++] = strchr("&*/:`<>?\\|\"", *p) ? '_' : *p;
	out[n] = 0;
}

static bool is_article(const char *w, size_t n)
{
	return (n == 3 && !memcmp(w, "the", 3)) || (n == 1 && w[0] == 'a') || (n == 2 && !memcmp(w, "an", 2));
}

void boxart_title_key(const char *name, char *out, size_t len)
{
	size_t n = 0;
	int depth = 0;
	char word[64];
	size_t wl = 0;
	for (const char *p = name;; p++) {
		int c = *p;
		bool alnum = c && depth == 0 && (is_alpha(c) || is_digit(c));
		if (alnum) {
			if (wl < sizeof(word))
				word[wl++] = tolower(c);
			continue;
		}
		if (wl && wl <= sizeof(word) && !is_article(word, wl)) {
			if (wl == 2 && word[0] == 'i' && word[1] == 'i') { word[0] = '2'; wl = 1; }
			else if (wl == 3 && word[0] == 'i' && word[1] == 'i' && word[2] == 'i') { word[0] = '3'; wl = 1; }
			else if (wl == 2 && word[0] == 'i' && word[1] == 'v') { word[0] = '4'; wl = 1; }
			for (size_t i = 0; i < wl && n + 1 < len; i++)
				out[n++] = word[i];
		}
		wl = 0;
		if (c == '(' || c == '[')
			depth++;
		else if ((c == ')' || c == ']') && depth)
			depth--;
		if (!c)
			break;
	}
	out[n] = 0;
}

// binary search of a sorted text file, one name per line
static bool names_find(FILE *f, const char *key, long *at)
{
	if (fseek(f, 0, SEEK_END))
		return false;
	long lo = 0, hi = ftell(f);
	char line[BOXART_NAME + 8];
	while (lo < hi) {
		long mid = lo + (hi - lo) / 2, ls = mid;
		if (mid > lo) {   // the first line that starts at or after mid
			if (fseek(f, mid - 1, SEEK_SET))
				return false;
			int c;
			while ((c = fgetc(f)) != EOF && c != '\n')
				;
			ls = ftell(f);
		}
		if (ls >= hi) {
			hi = mid;
			continue;
		}
		if (fseek(f, ls, SEEK_SET) || !fgets(line, sizeof(line), f))
			return false;
		size_t l = strlen(line);
		bool full = l && line[l - 1] == '\n';
		if (full)
			line[--l] = 0;
		int cmp = strcmp(key, line);
		if (!cmp) {
			if (at)
				*at = ls;
			return true;
		}
		if (cmp < 0)
			hi = ls;
		else
			lo = ls + (long)l + 1;
	}
	return false;
}

bool boxart_name_known(const char *names_path, const char *key)
{
	BOXART_REQUIRE_IO(false);
	FILE *f = fopen(names_path, "rb");
	if (!f)
		return false;
	bool ok = names_find(f, key, NULL);
	fclose(f);
	return ok;
}

// the picture a serial points at
static bool serial_name(const char *idx_path, const char *names_path, const char *serial, char *out, size_t len)
{
	char want[10];
	snprintf(want, sizeof(want), "%-9s", serial);
	FILE *f = fopen(idx_path, "rb");
	if (!f)
		return false;
	bool ok = false;
	long off = -1;
	if (!fseek(f, 0, SEEK_END)) {
		long lo = 0, hi = ftell(f) / 18;
		while (lo < hi && off < 0) {
			long mid = lo + (hi - lo) / 2;
			char rec[18];
			if (fseek(f, mid * 18, SEEK_SET) || fread(rec, 1, 18, f) != 18)
				break;
			int cmp = memcmp(want, rec, 9);
			if (!cmp)
				off = strtol(rec + 10, NULL, 10);
			else if (cmp < 0)
				hi = mid;
			else
				lo = mid + 1;
		}
	}
	fclose(f);
	if (off >= 0 && (f = fopen(names_path, "rb"))) {
		char line[BOXART_NAME];
		if (!fseek(f, off, SEEK_SET) && fgets(line, sizeof(line), f)) {
			line[strcspn(line, "\r\n")] = 0;
			snprintf(out, len, "%s", line);
			ok = line[0] != 0;
		}
		fclose(f);
	}
	return ok;
}

// ---------------------------------------------------------------- fuzzy

static const char *const regions[] = { "USA", "Europe", "World", "Japan", "Asia", "Australia", "Korea",
	"Germany", "France", "Spain", "Italy", "Netherlands", "Sweden", "Brazil" };
#define NREGIONS ((int)(sizeof(regions) / sizeof(regions[0])))

// the "(...)" groups of a name
typedef struct { char t[16][48]; int n; } tags_t;

static void get_tags(const char *name, tags_t *out)
{
	out->n = 0;
	for (const char *p = name; (p = strchr(p, '(')) && out->n < 16;) {
		const char *q = strchr(p, ')');
		if (!q)
			break;
		size_t n = (size_t)(q - p - 1);
		if (n >= sizeof(out->t[0]))
			n = sizeof(out->t[0]) - 1;
		memcpy(out->t[out->n], p + 1, n);
		out->t[out->n++][n] = 0;
		p = q + 1;
	}
}

// the region a group of tags names, as an index into regions (-1: none)
static int tag_region(const tags_t *t)
{
	for (int r = 0; r < NREGIONS; r++)
		for (int i = 0; i < t->n; i++) {
			size_t rl = strlen(regions[r]);
			for (const char *p = t->t[i]; *p;) {
				const char *e = strstr(p, ", ");
				size_t l = e ? (size_t)(e - p) : strlen(p);
				if (l == rl && !strncasecmp(p, regions[r], rl))
					return r;
				if (!e)
					break;
				p = e + 2;
			}
		}
	return -1;
}

static const char *tag_disc(const tags_t *t)
{
	for (int i = 0; i < t->n; i++)
		if (!strncasecmp(t->t[i], "Disc ", 5))
			return t->t[i];
	return NULL;
}

// smaller is better, in hundredths (same rules as make_table.py rank())
static long rank_name(const char *cand, const tags_t *want)
{
	tags_t t;
	get_tags(cand, &t);
	long score = 0;
	int region = tag_region(&t), want_region = tag_region(want);
	if (want_region >= 0)
		score += region == want_region ? 0 : 1000;
	score += (region >= 0 ? region : NREGIONS) * 100;
	const char *wd = tag_disc(want), *d = tag_disc(&t);
	if (wd)
		score += d && !strcasecmp(wd, d) ? 0 : 10000;
	else
		score += !d || !strcasecmp(d, "Disc 1") ? 0 : 10000;
	static const char *const odd[] = { "Beta", "Demo", "Proto", "Sample", "Promo", "Kiosk", "Preview" };
	bool rev = false;
	for (int i = 0; i < t.n; i++) {
		for (size_t k = 0; k < sizeof(odd) / sizeof(odd[0]); k++)
			if (!strncasecmp(t.t[i], odd[k], strlen(odd[k])))
				score += 100000;
		rev |= !strncasecmp(t.t[i], "Rev", 3);
	}
	return score + (rev ? 100 : 0) + (long)strlen(cand);
}

// the two best pictures of the same title (other region, revision ...)
static int fuzzy_pick(const char *names_path, const char *key, char out[][BOXART_NAME], int max)
{
	char want_key[BOXART_NAME];
	boxart_title_key(key, want_key, sizeof(want_key));
	if (strlen(want_key) < 2 || max <= 0)
		return 0;
	FILE *f = fopen(names_path, "rb");
	if (!f)
		return 0;
	tags_t want;
	get_tags(key, &want);
	long best[2] = { -1, -1 }, sub_best[2] = { -1, -1 };
	char name[2][BOXART_NAME], sub_name[2][BOXART_NAME];
	char line[BOXART_NAME], lk[BOXART_NAME];
	size_t want_len = strlen(want_key);
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		boxart_title_key(line, lk, sizeof(lk));
		bool exact = !strcmp(lk, want_key);
		bool sub = false;
		if (!exact && best[0] < 0 && want_len >= 4) {
			const char *dash = strstr(line, " - ");
			if (dash) {
				char main_title[BOXART_NAME];
				size_t ml = (size_t)(dash - line);
				if (ml >= sizeof(main_title)) ml = sizeof(main_title) - 1;
				memcpy(main_title, line, ml);
				main_title[ml] = 0;
				boxart_title_key(main_title, lk, sizeof(lk));
				sub = !strcmp(lk, want_key);
			}
		}
		if (!exact && !sub)
			continue;
		long r = rank_name(line, &want);
		long *b = exact ? best : sub_best;
		char (*nm)[BOXART_NAME] = exact ? name : sub_name;
		if (b[0] < 0 || r < b[0]) {
			b[1] = b[0];
			memcpy(nm[1], nm[0], BOXART_NAME);
			b[0] = r;
			snprintf(nm[0], BOXART_NAME, "%s", line);
		} else if (b[1] < 0 || r < b[1]) {
			b[1] = r;
			snprintf(nm[1], BOXART_NAME, "%s", line);
		}
	}
	fclose(f);
	const long *b = best[0] >= 0 ? best : sub_best;
	char (*nm)[BOXART_NAME] = best[0] >= 0 ? name : sub_name;
	int n = 0;
	for (int i = 0; i < 2 && n < max; i++)
		if (b[i] >= 0)
			memcpy(out[n++], nm[i], BOXART_NAME);   // both are NUL terminated: filled by snprintf
	return n;
}

static void add_candidate(char out[][BOXART_NAME], int *n, int max, const char *name)
{
	for (int i = 0; i < *n; i++)
		if (!strcmp(out[i], name))
			return;
	if (*n < max)
		snprintf(out[(*n)++], BOXART_NAME, "%s", name);
}

int boxart_candidates(const char *names_path, const char *idx_path, const char *key, const char *serial,
                      char out[][BOXART_NAME], int max)
{
	BOXART_REQUIRE_IO(0);
	int n = 0;
	char own[BOXART_NAME];
	boxart_sanitize(key, own, sizeof(own));
	if (boxart_name_known(names_path, own)) {
		add_candidate(out, &n, max, own);
		return n;
	}
	char ser[10] = "", pic[BOXART_NAME];
	if (!(serial && boxart_serial_norm(serial, ser)) && !serial_in_text(key, ser))
		ser[0] = 0;
	if (ser[0] && serial_name(idx_path, names_path, ser, pic, sizeof(pic)))
		add_candidate(out, &n, max, pic);
	char fz[2][BOXART_NAME];
	int nf = fuzzy_pick(names_path, key, fz, 2);
	for (int i = 0; i < nf; i++)
		add_candidate(out, &n, max, fz[i]);
	if (!n)
		add_candidate(out, &n, max, own);   // the table may be older than the server
	return n;
}

// ---------------------------------------------------------------- memory

typedef struct { char *key; uint64_t ms; } miss_t;
typedef struct { char *key; long size, mtime; } user_t;
typedef struct { char *name; uint32_t a, b; } stat_t;
#define MISS_CAP 1024
#define USER_CAP 256
#define STAT_CAP 32
#define MISS_NAMES_BYTES (40u * 1024)
#define OWN_NAMES_BYTES (12u * 1024)
static miss_t *misses;
static int nmiss;
static stat_t *stats;      // small named pairs (how often each thumbnail source had the picture)
static int nstats;
static user_t *users;      // covers made from the player's own picture
static int nusers;
static bb_names *miss_names, *own_names;
static unsigned char full_logged;
static bool dirty;

#ifndef BB_RESIDENT_MODULE_BUILD
static void *boot_alloc(size_t n) { return calloc(1, n); }
#else
static void *boot_alloc(size_t n) { return boxart_io ? boxart_io->boot_alloc(n) : NULL; }
#endif

#ifndef BB_RESIDENT_MODULE_BUILD
static void host_lists_cleanup(void)
{
	free(misses);
	free(miss_names ? miss_names->base : NULL);
	free(own_names ? own_names->base : NULL);
	free(miss_names);
	free(own_names);
	misses = NULL;
	miss_names = own_names = NULL;
}
#endif

static bool name_area_init(bb_names *area, size_t cap)
{
	if (area->base) return true;
	area->base = boot_alloc(cap);
	if (!area->base) return false;
	area->cap = cap;
	area->used = area->live = 0;
	area->what = NULL;
	area->full_logged = false;
	return true;
}

static char *name_area_copy(bb_names *area, const char *s)
{
	if (!area || !area->base || !s) return NULL;
	size_t n = strlen(s) + 1;
	if (n > area->cap - area->used) return NULL;
	char *at = area->base + area->used;
	memcpy(at, s, n);
	area->used += n;
	area->live += n;
	return at;
}

static void name_area_reset(bb_names *area)
{
	if (!area) return;
	area->used = area->live = 0;
	area->full_logged = false;
}

static size_t name_area_free(const bb_names *area)
{
	return area && area->base ? area->cap - area->used : 0;
}

bool mod_boxart_lists_boot(void)
{
#ifndef BB_RESIDENT_MODULE_BUILD
	static bool cleanup_registered;
	if (!cleanup_registered) {
		atexit(host_lists_cleanup);
		cleanup_registered = true;
	}
#endif
	if (!misses) {
		char *tables = boot_alloc(MISS_CAP * sizeof(miss_t) + USER_CAP * sizeof(user_t) + STAT_CAP * sizeof(stat_t));
		if (!tables)
			return false;
		memset(tables, 0, MISS_CAP * sizeof(miss_t) + USER_CAP * sizeof(user_t) + STAT_CAP * sizeof(stat_t));
		misses = (miss_t *)tables;
		users = (user_t *)(tables + MISS_CAP * sizeof(miss_t));
		stats = (stat_t *)(tables + MISS_CAP * sizeof(miss_t) + USER_CAP * sizeof(user_t));
	}
	if (!miss_names && (miss_names = boot_alloc(sizeof *miss_names))) memset(miss_names, 0, sizeof *miss_names);
	if (!own_names && (own_names = boot_alloc(sizeof *own_names))) memset(own_names, 0, sizeof *own_names);
	if (miss_names) name_area_init(miss_names, MISS_NAMES_BYTES);
	if (own_names) name_area_init(own_names, OWN_NAMES_BYTES);
	return miss_names && own_names && miss_names->base && own_names->base;
}

static char *keep(bb_names *area, const char *key)
{
	if (!area || !area->base)
		return NULL;
	if (name_area_free(area) >= strlen(key) + 1)
		return name_area_copy(area, key);
	bool own = area == own_names;
	int nm = own ? 0 : nmiss, nu = own ? nusers : 0, ns = own ? nstats : 0;
	size_t live = 0;
	for (int i = 0; i < nm; i++) live += strlen(misses[i].key) + 1;
	for (int i = 0; i < nu; i++) live += strlen(users[i].key) + 1;
	for (int i = 0; i < ns; i++) live += strlen(stats[i].name) + 1;
	char *copy = live + strlen(key) + 1 <= area->cap ? malloc(live ? live : 1) : NULL;
	char *at = copy;
	if (!copy)
		return NULL;
#define PACK(s) do { size_t n_ = strlen(s) + 1; memcpy(at, s, n_); at += n_; } while (0)
	for (int i = 0; i < nm; i++) PACK(misses[i].key);
	for (int i = 0; i < nu; i++) PACK(users[i].key);
	for (int i = 0; i < ns; i++) PACK(stats[i].name);
#undef PACK
	name_area_reset(area);
	at = copy;
	for (int i = 0; i < nm; i++) { misses[i].key = name_area_copy(area, at); at += strlen(at) + 1; }
	for (int i = 0; i < nu; i++) { users[i].key = name_area_copy(area, at); at += strlen(at) + 1; }
	for (int i = 0; i < ns; i++) { stats[i].name = name_area_copy(area, at); at += strlen(at) + 1; }
	free(copy);
	return name_area_copy(area, key);
}

static void not_kept(int list, const char *what, int cap, const bb_names *area)
{
	if (full_logged & (1u << list)) return;
	full_logged |= 1u << list;
#ifdef BB_RESIDENT_MODULE_BUILD
	if (boxart_io) boxart_io->lists_full(what, cap, area ? area->cap : 0);
#else
	fprintf(stderr, "covers: %s full (%d entries, %u B of names): not kept\n", what, cap,
		(unsigned)(area ? area->cap : 0));
#endif
}

static bool push_miss(const char *key, uint64_t ms)
{
	for (int i = 0; i < nmiss; i++)
		if (!strcmp(misses[i].key, key)) {
			misses[i].ms = ms;
			return true;
		}
	char *k = nmiss < MISS_CAP && mod_boxart_lists_boot() ? keep(miss_names, key) : NULL;
	if (!k)
	{
		not_kept(0, "cover misses", MISS_CAP, miss_names);
		return false;
	}
	misses[nmiss].key = k;
	misses[nmiss++].ms = ms;
	return true;
}

static bool push_user(const char *key, long size, long mtime)
{
	for (int i = 0; i < nusers; i++)
		if (!strcmp(users[i].key, key)) {
			users[i].size = size;
			users[i].mtime = mtime;
			return true;
		}
	char *k = nusers < USER_CAP && mod_boxart_lists_boot() ? keep(own_names, key) : NULL;
	if (!k)
	{
		not_kept(1, "player's pictures", USER_CAP, own_names);
		return false;
	}
	users[nusers++] = (user_t){ k, size, mtime };
	return true;
}

void boxart_misses_free(void)
{
	BOXART_REQUIRE_IO();
	nmiss = nusers = nstats = 0;
	name_area_reset(miss_names);
	name_area_reset(own_names);
	full_logged = 0;
	dirty = false;
}

// state file:  "#boxart <stamp>", then "M <ms> <key>" and "U <size> <mtime> <key>" lines
void boxart_misses_load(const char *path, const char *stamp)
{
	BOXART_REQUIRE_IO();
	boxart_misses_free();
	mod_boxart_lists_boot();
	safe_recover(path);
	FILE *f = fopen(path, "r");
	if (!f)
		return;
	char line[BOXART_NAME + 64];
	bool same = false;
	if (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		same = !strncmp(line, "#boxart ", 8) && !strcmp(line + 8, stamp);
	}
	// a state written by another version: the table or the server list may
	// have changed, so ask again. The player's own pictures stay.
	while (fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *end;
		if (line[0] == 'M' && line[1] == ' ' && same) {
			uint64_t ms = 0;   // by hand: strtoull would link a new library function
			end = line + 2;
			while (*end >= '0' && *end <= '9')
				ms = ms * 10 + (uint64_t)(*end++ - '0');
			if (end > line + 2 && *end == ' ' && end[1])
				push_miss(end + 1, ms);
		} else if (line[0] == 'S' && line[1] == ' ') {   // "S <a> <b> <name>": kept across versions
			long a = strtol(line + 2, &end, 10);
			char *e2;
			long b = strtol(end, &e2, 10);
			if (e2 > end && *e2 == ' ' && e2[1] && a >= 0 && b >= 0)
				boxart_stat_set(e2 + 1, (uint32_t)a, (uint32_t)b);
		} else if (line[0] == 'U' && line[1] == ' ') {
			long size = strtol(line + 2, &end, 10);
			char *e2;
			long mtime = strtol(end, &e2, 10);
			if (e2 > end && *e2 == ' ' && e2[1])
				push_user(e2 + 1, size, mtime);
		}
	}
	fclose(f);
	dirty = !same;
}

bool boxart_stat_get(const char *name, uint32_t *a, uint32_t *b)
{
	for (int i = 0; i < nstats; i++)
		if (!strcmp(stats[i].name, name)) {
			*a = stats[i].a;
			*b = stats[i].b;
			return true;
		}
	return false;
}

void boxart_stat_set(const char *name, uint32_t a, uint32_t b)
{
	BOXART_REQUIRE_IO();
	for (int i = 0; i < nstats; i++)
		if (!strcmp(stats[i].name, name)) {
			if (stats[i].a != a || stats[i].b != b)
				dirty = true;
			stats[i].a = a;
			stats[i].b = b;
			return;
		}
	char *k = nstats < STAT_CAP && mod_boxart_lists_boot() ? keep(own_names, name) : NULL;
	if (!k) {
		not_kept(2, "cover sources", STAT_CAP, own_names);
		return;
	}
	stats[nstats++] = (stat_t){ k, a, b };
	dirty = true;
}

bool boxart_miss_known(const char *key, uint64_t now_ms)
{
	for (int i = 0; i < nmiss; i++)
		if (!strcmp(misses[i].key, key))
			return now_ms >= misses[i].ms && now_ms - misses[i].ms < BOXART_MISS_RETRY_MS;
	return false;
}

void boxart_miss_add(const char *key, uint64_t now_ms)
{
	BOXART_REQUIRE_IO();
	if (push_miss(key, now_ms))
		dirty = true;
}

void boxart_miss_remove(const char *key)
{
	BOXART_REQUIRE_IO();
	for (int i = 0; i < nmiss; i++)
		if (!strcmp(misses[i].key, key)) {
			misses[i] = misses[--nmiss];
			dirty = true;
			return;
		}
}

void boxart_misses_clear(void)
{
	BOXART_REQUIRE_IO();
	if (nmiss)
		dirty = true;
	nmiss = 0;
	name_area_reset(miss_names);
	full_logged &= ~1u;
}

bool boxart_user_get(const char *key, long *size, long *mtime)
{
	for (int i = 0; i < nusers; i++)
		if (!strcmp(users[i].key, key)) {
			*size = users[i].size;
			*mtime = users[i].mtime;
			return true;
		}
	return false;
}

void boxart_user_set(const char *key, long size, long mtime)
{
	BOXART_REQUIRE_IO();
	long s, m;
	if (boxart_user_get(key, &s, &m) && s == size && m == mtime)
		return;
	if (push_user(key, size, mtime))
		dirty = true;
}

void boxart_user_clear(const char *key)
{
	BOXART_REQUIRE_IO();
	for (int i = 0; i < nusers; i++)
		if (!strcmp(users[i].key, key)) {
			users[i] = users[--nusers];
			dirty = true;
			return;
		}
}

static void cache_write_progress(int bytes)
{
	if (bytes > 0)
		safe_worker_note((size_t)bytes);
}

bool boxart_misses_save(const char *path, const char *stamp)
{
	BOXART_REQUIRE_IO(false);
	if (!dirty)
		return true;
	FILE *f = safe_begin(path);
	if (!f)
		return false;
	fprintf(f, "#boxart %s\n", stamp);
	for (int i = 0; i < nmiss; i++)
		cache_write_progress(fprintf(f, "M %llu %s\n", (unsigned long long)misses[i].ms, misses[i].key));
	for (int i = 0; i < nusers; i++)
		cache_write_progress(fprintf(f, "U %ld %ld %s\n", users[i].size, users[i].mtime, users[i].key));
	for (int i = 0; i < nstats; i++)
		cache_write_progress(fprintf(f, "S %lu %lu %s\n", (unsigned long)stats[i].a, (unsigned long)stats[i].b, stats[i].name));
	bool ok = safe_finish(f, path, true);
	if (ok)
		dirty = false;
	return ok;
}
