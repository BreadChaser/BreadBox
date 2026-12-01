// Save names, this branch against trunk (B1B-OWNER-TABLE.md). Trunk 1b975a54's systems/ps1/saveid.c and this
// branch's are linked side by side (diff_side.c) and run on the same saves folders, launch after launch: the game
// twice, then each library twin once. After every launch the two folders must hold exactly the same files (every
// name, .id, .id.bak and .id.tmp told apart, with the same bytes) and the two launches must have decided the same
// (save name, "created"). The one allowed difference is a refusal by the branch where trunk consumed an incomplete
// record: the base record (it decides whose the base name is), the record of the family trunk chose, or one trunk
// changed, moved or removed (its recovery renames a .bak). One trunk only read and passed over is not consumed. A refused branch launch changes no file and opens no memory card. A failed listing of the saves
// folder (injected) may refuse too. A sequence stops at its first refusal.
// Folders: every reviewer sequence of ps1-owner-2..6, verbatim, and random ones, under varied game file names (the
// stem: G, empty, dots, spaces, long, brackets, case-only differences); dot files are part of every comparison.
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "3ds.h"
#include "app_paths.h"
#include "library.h"
#define TEST_TMPDIR_RMTREE
#include "../../common/test_tmpdir.h"

#define SAVES PSX3D_SAVE_DIR
#define ID_ALIASES 99
void trunk_saveid_begin(const char *path, const char *base, char *name, size_t len);
bool trunk_saveid_confirm(const char *serial, char *name, size_t len, bool *created);
void branch_saveid_begin(const char *path, const char *base, char *name, size_t len);
bool branch_saveid_confirm(const char *serial, char *name, size_t len, bool *created);
bool branch_saveid_preflight(const char *path, const char *base);
extern bool branch_saveid_unreadable;

static game_t lib[4];
static int nlib;
int library_count(void) { return nlib; }
const game_t *library_get(int i) { return i >= 0 && i < nlib ? &lib[i] : NULL; }
void log_printf(const char *fmt, ...) { if (!getenv("DIFF_LOG")) return; va_list a; va_start(a, fmt); vprintf(fmt, a); va_end(a); }
void clip_close(void) {}
void dev_game_refused(const char *why) { (void)why; }
void bb_continue_went_back(void) {}

static int card_opens, scans, fail_scan;
static bool scan_failed;
FILE *diff_fopen(const char *path, const char *mode)
{
	size_t n = strlen(path);
	if (n > 4 && !strcmp(path + n - 4, ".srm")) card_opens++;
	return fopen(path, mode);
}
DIR *diff_opendir(const char *path)
{
	if (fail_scan && ++scans == fail_scan) { scan_failed = true; errno = EIO; return NULL; }
	return opendir(path);
}

// ---------------------------------------------------------------- files

static void mkdirs(const char *path)
{
	char p[PATH_MAX];
	snprintf(p, sizeof(p), "%s", path);
	for (char *s = p + 1; *s; s++)
		if (*s == '/') { *s = 0; mkdir(p, 0777); *s = '/'; }
	mkdir(p, 0777);
}
static void put(const char *path, const void *data, size_t n)
{
	char dir[PATH_MAX];
	snprintf(dir, sizeof(dir), "%s", path);
	*strrchr(dir, '/') = 0;
	mkdirs(dir);
	FILE *f = fopen(path, "wb");
	if (!f) exit(2);
	fwrite(data, 1, n, f);
	fclose(f);
}
typedef struct { char name[400]; unsigned char *data; size_t n; } file_t;
typedef struct { file_t f[200]; int n; } folder_t;
static void folder_free(folder_t *s) { for (int i = 0; i < s->n; i++) free(s->f[i].data); s->n = 0; }
static void folder_read(folder_t *s)   // every file in the saves folder, by name
{
	s->n = 0;
	DIR *d = opendir(SAVES);
	struct dirent *de;
	while (d && (de = readdir(d)) && s->n < 200) {
		if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;   // dot files count (an empty stem's .id)
		file_t *e = &s->f[s->n++];
		snprintf(e->name, sizeof(e->name), "%s", de->d_name);
		char path[PATH_MAX];
		snprintf(path, sizeof(path), SAVES "/%s", de->d_name);
		FILE *f = fopen(path, "rb");
		e->data = malloc(256 * 1024);
		e->n = f ? fread(e->data, 1, 256 * 1024, f) : 0;
		if (f) fclose(f);
	}
	if (d) closedir(d);
}
static const file_t *folder_find(const folder_t *s, const char *name)
{
	for (int i = 0; i < s->n; i++) if (!strcmp(s->f[i].name, name)) return &s->f[i];
	return NULL;
}
static bool file_same(const file_t *a, const file_t *b) { return a && b ? a->n == b->n && !memcmp(a->data, b->data, a->n) : a == b; }
static bool folders_same(const folder_t *a, const folder_t *b, char *why, size_t len)
{
	for (int pass = 0; pass < 2; pass++) {
		const folder_t *x = pass ? b : a, *y = pass ? a : b;
		for (int i = 0; i < x->n; i++)
			if (!file_same(&x->f[i], folder_find(y, x->f[i].name))) {
				snprintf(why, len, "%s differs (trunk %s, branch %s)", x->f[i].name,
					folder_find(a, x->f[i].name) ? "has it" : "has none", folder_find(b, x->f[i].name) ? "has it" : "has none");
				return false;
			}
	}
	return true;
}
static bool ends(const char *s, const char *x);
static bool canonical(const unsigned char *d, size_t n);
/* after a refused launch: every file as before, except trunk's own recovery of a complete backup (X.id.bak renamed
 * to X.id with the same bytes, X.id.tmp removed), which the branch does exactly as trunk while it reads */
static bool only_promoted(const folder_t *before, const folder_t *now, char *why, size_t len)
{
	for (int i = 0; i < now->n; i++) {
		const file_t *f = &now->f[i], *was = folder_find(before, f->name);
		if (file_same(f, was)) continue;
		char bak[410];
		snprintf(bak, sizeof(bak), "%s.bak", f->name);
		const file_t *b = folder_find(before, bak);
		if (!was && ends(f->name, ".id") && b && file_same(f, b) && canonical(b->data, b->n) && !folder_find(now, bak)) continue;
		snprintf(why, len, "%s changed by the refused launch", f->name);
		return false;
	}
	for (int i = 0; i < before->n; i++) {
		const file_t *f = &before->f[i];
		if (folder_find(now, f->name)) continue;
		char stem[410];
		snprintf(stem, sizeof(stem), "%s", f->name);
		bool ok = false;
		if (ends(stem, ".id.bak")) { stem[strlen(stem) - 4] = 0; ok = folder_find(now, stem) && !folder_find(before, stem); }
		if (ends(stem, ".id.tmp")) { stem[strlen(stem) - 4] = 0; char bak[410]; snprintf(bak, sizeof(bak), "%s.bak", stem);
			ok = folder_find(now, stem) && !folder_find(before, stem) && folder_find(before, bak); }
		if (!ok) { snprintf(why, len, "%s removed by the refused launch", f->name); return false; }
	}
	return true;
}
static bool ends(const char *s, const char *x) { size_t a = strlen(s), b = strlen(x); return a >= b && !strcmp(s + a - b, x); }
/* exactly what the writer makes (rec_text): the stamp, version=1, size= without a leading zero, at most one first=,
 * serials (four capitals and five digits, no repeat), disc= last (a normalized path), each line ended; the writers' input
 * domain, so a stray carriage return or an upper-case path is not complete */
static bool canonical(const unsigned char *d, size_t n)
{
	char text[4096];
	if (n >= sizeof(text) || !n || d[n - 1] != '\n') return false;
	memcpy(text, d, n);
	text[n] = 0;
	char *line = text, *next;
	int at = 0, serials = 0;
	char seen[8][16];
	bool first = false;
	for (; *line; line = next) {
		next = strchr(line, '\n');
		*next++ = 0;
		if (at == 0) { if (strcmp(line, "# BreadBox: the game these saves belong to") && strcmp(line, "# PSX3D: the game these saves belong to")) return false; at++; continue; }
		if (at == 1) { if (strcmp(line, "version=1")) return false; at++; continue; }
		if (at == 2) {
			const char *v = line + 5;
			if (strncmp(line, "size=", 5) || !*v || strspn(v, "0123456789") != strlen(v) || (v[0] == '0' && v[1])) return false;
			at++;
			continue;
		}
		if (at == 3) {
			if (!strncmp(line, "disc=", 5)) {   // a path as the writer normalizes it: no sdmc:, no '\\', lower case, no control
				const char *d = line + 5;
				if (!strncasecmp(d, "sdmc:", 5)) return false;
				for (const char *c = d; *c; c++) if ((unsigned char)*c < 0x20 || *c == 0x7f || *c == '\\' || isupper((unsigned char)*c)) return false;
				at = 4;
				continue;
			}
			bool f = !strncmp(line, "first=", 6), s = !strncmp(line, "serial=", 7);
			const char *v = f ? line + 6 : s ? line + 7 : NULL;
			// a disc serial as the writer makes it: four capitals, five digits, not the core's SLUS99999 stand-in
			if (!v || strlen(v) != 9 || !strcmp(v, "SLUS99999")) return false;
			for (int c = 0; c < 9; c++) if (c < 4 ? !(v[c] >= 'A' && v[c] <= 'Z') : !(v[c] >= '0' && v[c] <= '9')) return false;
			if (f) { if (first || serials) return false; first = true; continue; }
			for (int i = 0; i < serials; i++) if (!strcmp(seen[i], v)) return false;
			if (serials == 8) return false;
			snprintf(seen[serials++], 16, "%s", v);
			continue;
		}
		return false;   // a line after disc=
	}
	return at == 4;
}
/* a record file a reader takes (.id or .id.bak; trunk never reads a .id.tmp) that is not complete and valid */
static bool incomplete(const file_t *f) { return (ends(f->name, ".id") || ends(f->name, ".id.bak")) && !canonical(f->data, f->n); }

// ---------------------------------------------------------------- a folder and its launches

#define DISCS 3
typedef struct { int disc; const char *serial; } launch_spec;
typedef struct {
	const char *what;
	int size[DISCS];     // disc data sizes: sdmc:/d/a/<stem>.bin, d/b, d/c (0: none)
	bool library;        // the discs are library games named <stem> (else the folder browser starts d/a alone)
	const char *stem;    // the game's file name without .bin (NULL: G)
	launch_spec go[5];   // launches in order (disc -1 ends)
	int fail_scan;       // the branch's nth listing of the saves folder fails in its first launch
	struct { const char *name, *text; size_t n; } file[110];
	int nfile;
} fixture_t;
static char S[256] = "G";   // this folder's stem
static char disc_path[DISCS][300];
static void set_stem(const fixture_t *fx)
{
	snprintf(S, sizeof(S), "%s", fx->stem ? fx->stem : "G");
	for (int d = 0; d < DISCS; d++) snprintf(disc_path[d], sizeof(disc_path[d]), "sdmc:/d/%c/%s.bin", 'a' + d, S);
}
static void build(const fixture_t *fx)
{
	mkdirs(SAVES);
	for (int d = 0; d < DISCS; d++)
		if (fx->size[d]) { char *b = calloc(1, fx->size[d]); put(disc_path[d], b, fx->size[d]); free(b); }
	for (int i = 0; i < fx->nfile; i++) {
		char path[PATH_MAX];
		snprintf(path, sizeof(path), SAVES "/%s", fx->file[i].name);
		put(path, fx->file[i].text, fx->file[i].n ? fx->file[i].n : strlen(fx->file[i].text));
	}
}
typedef struct { char name[PATH_MAX]; bool created, refused; int cards; bool listing_failed; } outcome_t;
static void set_library(const fixture_t *fx)
{
	nlib = 0;
	if (!fx->library) return;
	for (int d = 0; d < DISCS; d++)
		if (fx->size[d]) {
			lib[nlib] = (game_t){ .title = S, .cover_key = S, .ndiscs = 1 };
			lib[nlib].discs[0] = disc_path[d];
			nlib++;
		}
}
static void run(bool branch, const fixture_t *fx, const launch_spec *l, int fail, outcome_t *o)
{
	const char *path = disc_path[l->disc], *base = fx->library ? S : NULL;
	char begun[PATH_MAX];
	set_library(fx);
	card_opens = scans = 0;
	scan_failed = false;
	fail_scan = fail;
	o->created = o->refused = false;
	if (branch) {
		if (!branch_saveid_preflight(path, base)) o->refused = true;
		else {
			branch_saveid_begin(path, base, begun, sizeof(begun));
			snprintf(o->name, sizeof(o->name), "%s", begun);
			branch_saveid_confirm(l->serial, o->name, sizeof(o->name), &o->created);
			o->refused = branch_saveid_unreadable;
		}
	} else {
		trunk_saveid_begin(path, base, begun, sizeof(begun));
		snprintf(o->name, sizeof(o->name), "%s", begun);
		trunk_saveid_confirm(l->serial, o->name, sizeof(o->name), &o->created);
	}
	o->cards = card_opens;
	o->listing_failed = scan_failed;
	fail_scan = 0;
}

static int folders, launches, same_launches, refusals, refusals_listing, card_reads_before_refusal, failures;
static char root[PATH_MAX];
static void in(const char *dir) { if (chdir(root) || chdir(dir)) exit(2); }
static void compare(const fixture_t *fx)
{
	char dir[64], t[80], b[80], why[400];
	snprintf(dir, sizeof(dir), "f%d", folders++);
	set_stem(fx);
	if (chdir(root)) exit(2);
	mkdir(dir, 0700);
	snprintf(t, sizeof(t), "%s/t", dir); snprintf(b, sizeof(b), "%s/b", dir);
	mkdir(t, 0700); mkdir(b, 0700);
	in(t); build(fx);
	in(b); build(fx);
	for (int step = 0; step < 5 && fx->go[step].disc >= 0; step++) {
		const launch_spec *l = &fx->go[step];
		folder_t before, ft, fb;
		outcome_t ot, ob;
		in(t); folder_read(&before); run(false, fx, l, 0, &ot); folder_read(&ft);
		in(b); run(true, fx, l, step ? 0 : fx->fail_scan, &ob); folder_read(&fb);
		launches++;
		why[0] = 0;
		bool ok, stop = false;
		if (ob.refused) {
			refusals++;
			stop = true;
			bool unchanged = only_promoted(&before, &fb, why, sizeof(why));
			bool consumed = false;
			if (!ob.listing_failed) {
				/* trunk consumed an incomplete record: the base record (it decides whose the base name is), the record
				 * of the family trunk chose, or one trunk changed, moved or removed. Read and passed over (a cut alias
				 * of another size, a cut own name another game's) is not consumed: the branch must start there. */
				for (int i = 0; i < before.n && !consumed; i++) {
					const file_t *f = &before.f[i];
					if (!incomplete(f)) continue;
					char fam[400];
					snprintf(fam, sizeof(fam), "%.*s", (int)(strlen(f->name) - (ends(f->name, ".id") ? 3 : 7)), f->name);
					consumed = !strcmp(fam, S) || !strcmp(fam, ot.name) || !file_same(f, folder_find(&ft, f->name));
				}
				for (int i = 0; i < ft.n && !consumed; i++)
					if (incomplete(&ft.f[i]) && !file_same(&ft.f[i], folder_find(&before, ft.f[i].name))) consumed = true;
			} else
				refusals_listing++;
			/* A refused start opens no memory card, with one exception it cannot avoid while it chooses as trunk does:
			 * trunk's legacy twin rule reads the base card's directory before it reaches the incomplete own name
			 * (ps1-owner-6 A). Refusing before that card would refuse where trunk, with the card saying "this game's",
			 * consumes nothing. Each such launch is listed (CARD FIRST) and counted, never hidden. */
			bool cards_ok = !ob.cards || (!getenv("DIFF_STRICT_CARDS") && !ob.listing_failed && consumed && ot.cards >= ob.cards);
			if (ob.cards && cards_ok) {
				card_reads_before_refusal++;
				printf("CARD FIRST %s, launch %d: refused after reading the base card's directory, as trunk reads it\n", fx->what, step + 1);
			}
			ok = unchanged && (consumed || ob.listing_failed) && cards_ok;
			if (!ok && unchanged) snprintf(why, sizeof(why), "branch refused: trunk consumed an incomplete record %d, a listing "
				"failed %d, cards opened by the branch %d (trunk %d)", consumed, ob.listing_failed, ob.cards, ot.cards);
		} else {
			ok = !strcmp(ot.name, ob.name) && ot.created == ob.created && folders_same(&ft, &fb, why, sizeof(why));
			if (ok) same_launches++;
			else if (!why[0]) snprintf(why, sizeof(why), "trunk %s%s, branch %s%s", ot.name, ot.created ? " (new)" : "", ob.name, ob.created ? " (new)" : "");
		}
		if (!ok) {
			printf("DIFFERS %s [stem \"%s\"], launch %d (disc %c, %s): %s\n", fx->what, S, step + 1, 'a' + l->disc, l->serial, why);
			if (getenv("DIFF_VERBOSE")) {
				printf("  discs %d/%d/%d%s; before:\n", fx->size[0], fx->size[1], fx->size[2], fx->library ? ", library" : "");
				for (int i = 0; i < before.n; i++) {
					const file_t *f = &before.f[i];
					printf("    %-28s %5zu %s%.*s\n", f->name, f->n, incomplete(f) ? "INCOMPLETE " : "",
						ends(f->name, ".srm") ? 0 : (int)(f->n > 120 ? 120 : f->n), (const char *)f->data);
				}
				printf("  trunk %s%s cards %d; branch %s%s refused %d cards %d\n", ot.name, ot.created ? " (new)" : "", ot.cards,
					ob.name, ob.created ? " (new)" : "", ob.refused, ob.cards);
			}
			failures++;
			stop = true;
		}
		folder_free(&before); folder_free(&ft); folder_free(&fb);
		if (stop) break;
	}
	if (chdir(root)) exit(2);
}

// ---------------------------------------------------------------- record texts

static char texts[4096][640];
static int ntexts;
static const char *rec(const char *stamp, long long size, const char *first, const char *serial, const char *disc)
{
	char *o = texts[ntexts++ % 4096];
	int n = snprintf(o, 640, "# %s: the game these saves belong to\nversion=1\nsize=%lld\n", stamp, size);
	if (first) n += snprintf(o + n, 640 - n, "first=%s\n", first);
	if (serial) n += snprintf(o + n, 640 - n, "serial=%s\n", serial);
	snprintf(o + n, 640 - n, "disc=%s\n", disc);
	return o;
}
#define BB "BreadBox"
static const char *const CUT = "# BreadBox: the game these saves belong to\nversion=1\n";
static unsigned char card_buf[16][128 * 1024];
static int ncards;
static const char *card(int ncodes, const char *const *codes, size_t *n)   // a memory card holding saves of these codes
{
	unsigned char *c = card_buf[ncards++ % 16];
	memset(c, 0, 128 * 1024);
	memcpy(c, "MC", 2);
	for (int i = 1; i < 16; i++) c[128 * i] = 0xA0;
	for (int i = 0; i < ncodes; i++) {
		unsigned char *e = c + 128 * (i + 1);
		e[0] = 0x51;
		snprintf((char *)e + 10, 21, "BA%sGAMEDATA", codes[i]);
	}
	*n = 128 * 1024;
	return (const char *)c;
}
static void add(fixture_t *fx, const char *name, const char *text, size_t n)
{
	fx->file[fx->nfile].name = name;
	fx->file[fx->nfile].text = text;
	fx->file[fx->nfile].n = n;
	fx->nfile++;
}
static void add_card(fixture_t *fx, const char *name, int ncodes, const char *const *codes)
{
	size_t n;
	const char *c = card(ncodes, codes, &n);
	add(fx, name, c, n);
}

// ---------------------------------------------------------------- the reviewers' sequences, verbatim

static const char *const ONLY92[] = { "SLUS-00092" };
static const char *const MIXED[] = { "SLUS-00091", "SLUS-00092" };
static void named(void)
{
	fixture_t fx;
#define NEW(label, a, b, c, lib_) do { memset(&fx, 0, sizeof(fx)); fx.what = label; fx.size[0] = a; fx.size[1] = b; fx.size[2] = c; fx.library = lib_; } while (0)
#define GO(...) do { launch_spec g_[] = { __VA_ARGS__, { -1, NULL } }; memcpy(fx.go, g_, sizeof(g_)); } while (0)
	// ps1-owner-7 A: a carriage return in the disc field of an otherwise complete G.id (a reader that copies it
	// verbatim would take it as written by us); 90-byte d/a/G.bin from the folder browser, SLUS00091
	NEW("owner-7 A (CR in disc)", 90, 0, 0, false);
	add(&fx, "G.id", "# BreadBox: the game these saves belong to\nversion=1\nsize=90\ndisc=\r\n", 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	// ps1-owner-7 B: an empty stem, sdmc:/d/a/.bin (its record is the dot file .id), empty saves folder, SLUS00091
	NEW("owner-7 B (empty stem)", 90, 0, 0, false);
	fx.stem = "";
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	NEW("owner-7 B (empty stem, library twin)", 90, 120, 0, true);
	fx.stem = "";
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" });
	compare(&fx);
	// ps1-owner-6 A: one twin, no G.id, G.srm holding only SLUS00092, a cut G [SLUS00091].id.bak; launch SLUS00091
	NEW("owner-6 A", 90, 120, 0, true);
	add_card(&fx, "G.srm", 1, ONLY92);
	add(&fx, "G [SLUS00091].id.bak", CUT, 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" });
	compare(&fx);
	// ps1-owner-6 B: three games named G, G.srm with only SLUS00092, a complete 90-byte G [SLUS00091].id.bak owned
	// by SLUS00090, no primary or temporary; launch SLUS00091 twice
	NEW("owner-6 B", 90, 120, 130, true);
	add_card(&fx, "G.srm", 1, ONLY92);
	add(&fx, "G [SLUS00091].id.bak", rec(BB, 90, "SLUS00090", "SLUS00090", "d/x/g.bin"), 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" }, { 2, "SLUS00093" });
	compare(&fx);
	// ps1-owner-6 C: a healthy G.id (SLUS00091, 90 bytes); its 80-byte re-rip beside a cut G [SLUS00093].id
	NEW("owner-6 C", 80, 0, 0, false);
	add(&fx, "G.id", rec(BB, 90, "SLUS00091", "SLUS00091", "d/a/g.bin"), 0);
	add(&fx, "G [SLUS00093].id", CUT, 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	NEW("owner-6 C, disc of the record's size", 90, 0, 0, false);
	add(&fx, "G.id", rec(BB, 90, "SLUS00091", "SLUS00091", "d/a/g.bin"), 0);
	add(&fx, "G [SLUS00093].id", CUT, 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	// ps1-owner-5: two twins, no Twin.id, a card with only SLUS00092, the only unrelated alias a valid .bak (or .tmp)
	for (int k = 0; k < 2; k++) {
		NEW(k ? "owner-5 unrelated alias .tmp only" : "owner-5 unrelated alias .bak only", 90, 120, 0, true);
		add_card(&fx, "G.srm", 1, ONLY92);
		add(&fx, k ? "G [SLUS00093].id.tmp" : "G [SLUS00093].id.bak", rec(BB, 100, "SLUS00093", "SLUS00093", "unrelated"), 0);
		GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" });
		compare(&fx);
	}
	// ps1-owner-5: foreign 80-byte base, a 90-byte disc, a 90-byte backup-only alias of another game (serial=SLUS00093)
	NEW("owner-5 same-sized foreign backup-only alias", 90, 0, 0, false);
	add(&fx, "G.id", rec(BB, 80, "SLUS00090", "SLUS00090", "d/x/g.bin"), 0);
	add(&fx, "G [SLUS00093].id.bak", rec(BB, 90, NULL, "SLUS00093", "d/y/g.bin"), 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	// ps1-owner-5: a same-size foreign base, a healthy unnumbered own record and a healthy -2 of an older rip
	NEW("owner-5 two own names, -2 made first", 90, 0, 0, false);
	add(&fx, "G.id", rec(BB, 90, "SLUS00090", "SLUS00090", "d/x/g.bin"), 0);
	add(&fx, "G [SLUS00091]-2.id", rec(BB, 91, "SLUS00091", "SLUS00091", "d/old/g.bin"), 0);
	add(&fx, "G [SLUS00091].id", rec(BB, 90, "SLUS00091", "SLUS00091", "d/a/g.bin"), 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	// ps1-owner-5: no base owner, two twins, a foreign-only card; the second, third listing fails
	for (int k = 2; k <= 3; k++) {
		NEW(k == 2 ? "owner-5 second listing fails" : "owner-5 third listing fails", 90, 120, 0, true);
		add_card(&fx, "G.srm", 1, ONLY92);
		fx.fail_scan = k;
		GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
		compare(&fx);
	}
	// ps1-owner-5: every numbered own name a healthy foreign SLUS00090 record, a same-sized SLUS00090 base with
	// first=SLUS00090, the disc-place name a same-sized owner of another game (serial=SLUS00092, no first) and its card
	{
		NEW("owner-5 99 taken, same-sized fallback", 90, 0, 0, false);
		add(&fx, "G.id", rec(BB, 80, "SLUS00090", "SLUS00090", "d/x/g.bin"), 0);
		static char names[ID_ALIASES][64];
		for (int k = 1; k <= ID_ALIASES; k++) {
			if (k == 1) snprintf(names[k - 1], 64, "G [SLUS00091].id");
			else snprintf(names[k - 1], 64, "G [SLUS00091]-%d.id", k);
			add(&fx, names[k - 1], rec(BB, 90, "SLUS00090", "SLUS00090", "d/x/g.bin"), 0);
		}
		unsigned h = 2166136261u;
		for (const char *p = "d/a/g.bin"; *p; p++) h = (h ^ (unsigned char)*p) * 16777619u;
		static char fb[64], fbc[64];
		snprintf(fb, sizeof(fb), "G [SLUS00091-%08X].id", h);
		snprintf(fbc, sizeof(fbc), "G [SLUS00091-%08X].srm", h);
		add(&fx, fb, rec(BB, 90, NULL, "SLUS00092", "d/b/g.bin"), 0);
		add_card(&fx, fbc, 1, ONLY92);
		GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
		compare(&fx);
	}
	// ps1-owner-4: a mixed card; an unrelated alias; a listing error with a cut alias; a damaged earlier own name with
	// a healthy -2; the cut removed; a valid primary missing its serial beside a cut .tmp; a .tmp-only record
	NEW("owner-4 mixed card", 90, 120, 0, true);
	add_card(&fx, "G.srm", 2, MIXED);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" });
	compare(&fx);
	NEW("owner-4 unrelated alias", 90, 120, 0, true);
	add_card(&fx, "G.srm", 1, ONLY92);
	add(&fx, "G [SLUS00093].id", rec(BB, 100, "SLUS00093", "SLUS00093", "unrelated"), 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" });
	compare(&fx);
	NEW("owner-4 listing error, cut alias", 90, 120, 0, true);
	add_card(&fx, "G.srm", 1, ONLY92);
	add(&fx, "G [SLUS00092].id.tmp", CUT, 0);
	fx.fail_scan = 1;
	GO({ 0, "SLUS00091" });
	compare(&fx);
	NEW("owner-4 earlier cut own name, healthy -2 of an older rip", 90, 0, 0, false);
	add(&fx, "G.id", rec(BB, 80, "SLUS00090", "SLUS00090", "d/x/g.bin"), 0);
	add(&fx, "G [SLUS00091].id.tmp", CUT, 0);
	add(&fx, "G [SLUS00091]-2.id", rec(BB, 91, "SLUS00091", "SLUS00091", "d/old/g.bin"), 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	NEW("owner-4 healthy -2 only", 90, 0, 0, false);
	add(&fx, "G.id", rec(BB, 80, "SLUS00090", "SLUS00090", "d/x/g.bin"), 0);
	add(&fx, "G [SLUS00091]-2.id", rec(BB, 91, "SLUS00091", "SLUS00091", "d/old/g.bin"), 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	NEW("owner-4 primary without its serial, cut .tmp", 90, 0, 0, false);
	add(&fx, "G.id", rec(BB, 90, NULL, NULL, "d/a/g.bin"), 0);
	add(&fx, "G.id.tmp", CUT, 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	NEW("owner-4 .tmp-only record", 90, 0, 0, false);
	add(&fx, "G.id.tmp", rec(BB, 90, "SLUS00091", "SLUS00091", "d/a/g.bin"), 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	// ps1-owner-3: names whose 32-bit hashes collide, a healthy and a cut one (two twins, the legacy rule); the
	// healthy re-rip of another size with an unrelated cut temporary; size=0300
	NEW("owner-3 hash-colliding names", 90, 91, 0, true);
	add_card(&fx, "G.srm", 1, (const char *const[]){ "SLUS-00039" });
	add(&fx, "G [AHND50409].id", rec(BB, 91, "AHND50409", "AHND50409", "d/b/g.bin"), 0);
	add(&fx, "G [CVLJ37626].id", CUT, 0);
	GO({ 0, "SLUS00031" }, { 0, "SLUS00031" }, { 1, "AHND50409" });
	compare(&fx);
	NEW("owner-3 re-rip, unrelated cut temporary", 80, 0, 0, false);
	add(&fx, "G.id", rec(BB, 90, "SLUS00091", "SLUS00091", "d/a/g.bin"), 0);
	add(&fx, "G [SLUS00093].id.tmp", CUT, 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" });
	compare(&fx);
	NEW("owner-3 size=0300", 90, 0, 0, false);
	add(&fx, "G.id", "# BreadBox: the game these saves belong to\nversion=1\nsize=0300\nfirst=SLUS00091\nserial=SLUS00091\ndisc=d/a/g.bin\n", 0);
	GO({ 0, "SLUS00091" });
	compare(&fx);
	// ps1-owner-2: the legacy twin rule with a cut serial .id.tmp, then the same renamed to .id; the "# Fake" record
	NEW("owner-2 legacy twin, cut serial .id.tmp", 90, 91, 0, true);
	add_card(&fx, "G.srm", 1, ONLY92);
	add(&fx, "G [SLUS00091].id.tmp", CUT, 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" });
	compare(&fx);
	NEW("owner-2 legacy twin, cut serial .id", 90, 91, 0, true);
	add_card(&fx, "G.srm", 1, ONLY92);
	add(&fx, "G [SLUS00091].id", CUT, 0);
	GO({ 0, "SLUS00091" }, { 0, "SLUS00091" }, { 1, "SLUS00092" });
	compare(&fx);
	NEW("owner-2 # Fake record", 90, 0, 0, false);
	add(&fx, "G.id", "# Fake: the game these saves belong to\nversion=garbage\ndisc=\n", 0);
	GO({ 0, "SLUS00091" });
	compare(&fx);
}

// ---------------------------------------------------------------- random folders

static unsigned rng = 12345;
static unsigned rnd(unsigned n) { rng = rng * 1103515245u + 12345u; return (rng >> 16) % n; }
/* the game file names: G, an empty stem (".bin": its records are dot files), dots, spaces, a long name, brackets
 * (the stem itself looks like an alias), case-only differences from the files already there, a leading dot */
static const char *const stems[] = { "G", "", "a.b.c", "G.", "My Game (USA)", "G [x]", "G [SLUS00091]", "Game [Disc1of3]",
	"gAmE", ".hidden",
	"A Very Long Game Name That Goes On And On For Quite A While (USA) (Rev 1) (Disc 1) [Some Tag] [Another] - Part One Two" };
static const char *const alias_tail[] = { "", " [SLUS00091]", " [SLUS00091]-2", " [SLUS00093]", " [SLUS00092]", " [SLUS00090]" };
static const char *const copies[] = { ".id", ".id.bak", ".id.tmp" };
static char random_names[64][400], other_case[256], disc_text[3][320];
static const char *random_text(int size)
{
	switch (rnd(12)) {
	case 0: return rec(BB, size, "SLUS00091", "SLUS00091", disc_text[0]);          // this game
	case 1: return rec(BB, size + 10, NULL, "SLUS00091", disc_text[2]);            // this game, another rip
	case 2: return rec(BB, 70, "SLUS00090", "SLUS00090", "d/x/g.bin");            // another game
	case 3: return rec(BB, size, NULL, "SLUS00093", "d/y/g.bin");                  // same size, no first
	case 4: return rec(BB, size, "SLUS00090", "SLUS00090", "d/x/g.bin");          // same size, a conflicting first
	case 5: return rec("PSX3D", size, "SLUS00091", "SLUS00091", disc_text[0]);     // PSX3D's own stamp
	case 6: return CUT;
	case 7: { char *o = texts[ntexts++ % 4096]; snprintf(o, 640, "# BreadBox: the game these saves belong to\nversion=1\nsize=%d\n", size); return o; }
	case 8: { char *o = texts[ntexts++ % 4096]; snprintf(o, 640, "# BreadBox: the game these saves belong to\nversion=1\nsize=%d\nfirst=SLUS00091\n", size + 10); return o; }
	case 9: { char *o = texts[ntexts++ % 4096]; snprintf(o, 640, "# BreadBox: the game these saves belong to\nversion=1\nsize=0%d\nfirst=SLUS00091\nserial=SLUS00091\ndisc=%s\n", size, disc_text[0]); return o; }
	case 10: switch (rnd(4)) {   // outside the writers' domain: a carriage return, an upper-case disc, a lower-case serial
		case 0: return "# Fake: the game these saves belong to\nversion=garbage\ndisc=\n";
		case 1: { char *o = texts[ntexts++ % 4096]; snprintf(o, 640, "# BreadBox: the game these saves belong to\nversion=1\nsize=%d\ndisc=\r\n", size); return o; }
		case 2: return rec(BB, size, "SLUS00091", "SLUS00091", "D/A/G.BIN");
		default: return rec(BB, size, "slus00091", "slus00091", disc_text[0]);
		}
	default: return rec(BB, size, NULL, NULL, disc_text[0]);                         // no serial yet
	}
}
static void random_folders(int count)
{
	static const char *const serials[] = { "SLUS00091", "SLUS00092", "SLUS99999" };
	for (int i = 0; i < count; i++) {
		fixture_t fx;
		memset(&fx, 0, sizeof(fx));
		fx.what = "random";
		fx.stem = stems[rnd(4) ? rnd(sizeof(stems) / sizeof(stems[0])) : 0];
		set_stem(&fx);
		for (int d = 0; d < 3; d++) {   // the disc as the writer records it (norm: no sdmc:, lower case)
			snprintf(disc_text[d], sizeof(disc_text[d]), "d/%c/%s.bin", d == 2 ? 'o' : 'a' + d, S);
			for (char *c = disc_text[d]; *c; c++) *c = (char)tolower((unsigned char)*c);
		}
		snprintf(other_case, sizeof(other_case), "%s", S);   // the same name in other letters (FAT does not tell)
		for (char *c = other_case; *c; c++) *c = (char)(isupper((unsigned char)*c) ? tolower((unsigned char)*c) : toupper((unsigned char)*c));
		bool cased = strcmp(other_case, S) && rnd(3) == 0;
		int twins = rnd(4) == 0 ? 2 : rnd(3) == 0 ? 1 : 0;
		fx.size[0] = rnd(3) ? 90 : 80;
		fx.size[1] = twins >= 1 ? 120 : 0;
		fx.size[2] = twins >= 2 ? 130 : 0;
		fx.library = twins > 0;
		int nnames = 0;
		for (int f = 0; f < 6; f++)
			for (int c = 0; c < 3; c++)
				if (!rnd(f ? 5 : 2)) {
					snprintf(random_names[nnames], sizeof(random_names[0]), "%s%s%s", cased && rnd(2) ? other_case : S, alias_tail[f], copies[c]);
					add(&fx, random_names[nnames++], random_text(fx.size[0]), 0);
				}
		int k = rnd(5);
		static char card_name[300];
		snprintf(card_name, sizeof(card_name), "%s.srm", S);
		if (k == 1) add_card(&fx, card_name, 1, ONLY92);
		if (k == 2) add_card(&fx, card_name, 1, (const char *const[]){ "SLUS-00091" });
		if (k == 3) add_card(&fx, card_name, 2, MIXED);
		fx.fail_scan = rnd(10) == 0 ? 1 + (int)rnd(3) : 0;
		const char *serial = serials[rnd(3)];
		fx.go[0] = (launch_spec){ 0, serial };
		fx.go[1] = (launch_spec){ 0, serial };
		int g = 2;
		if (twins >= 1) fx.go[g++] = (launch_spec){ 1, "SLUS00092" };
		if (twins >= 2) fx.go[g++] = (launch_spec){ 2, "SLUS00093" };
		fx.go[g] = (launch_spec){ -1, NULL };
		compare(&fx);
	}
}

int main(void)
{
	if (!test_mkdtemp(root, sizeof(root), "saveid-diff") || chdir(root)) return 2;
	named();
	int named_folders = folders, named_failures = failures;
	random_folders(6000);
	if (chdir("/")) return 2;
	test_rmtree(root);
	printf("save names, branch against trunk: %d folders (%d named), %d launches: %d the same, %d refused (%d by a failed "
		"listing; %d after reading the base card first, as trunk), %d differ (%d named)\n", folders, named_folders, launches,
		same_launches, refusals, refusals_listing, card_reads_before_refusal, failures, named_failures);
	return failures != 0;
}
