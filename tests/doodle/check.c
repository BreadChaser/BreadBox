/* Host test of the page drawings' model and files (app/ui/doodle_model.c) with the real crash-safe file code:
 * stroke list round trip, damaged files, undo, a full page, the layer drawing, the folder listing, clear all,
 * the memory floor, and a power cut at every step of a save: the drawing is the old or the new one, whole, and
 * every other file of the player's data is untouched. */
#include "doodle.h"
#include "safefile.h"
#include "ui_style.h"
#include "r15_chrome.h"

_Static_assert(UI_CARD_Z_RULE < UI_CARD_Z_SELECT && UI_CARD_Z_SELECT + UI_Z_STEP < UI_CARD_Z_DOODLE &&
               UI_CARD_Z_DOODLE < UI_Z_TEXT, "card ink must clear both marker and edge");
_Static_assert(UI_LIST_EDGE_Z < UI_LIST_Z_DOODLE && UI_LIST_Z_DOODLE < UI_Z_TEXT, "list ink");
_Static_assert(R15_Z_FRAME < R15_Z_ROW_MARK && R15_Z_ROW_MARK < UI_CARD_Z_DOODLE_R15 &&
               UI_CARD_Z_DOODLE_R15 < R15_Z_RAIL && UI_CARD_Z_DOODLE_R15 < R15_Z_TEXT, "notebook ink");
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <math.h>

#define CHECK(e) do { if (!(e)) { fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #e); exit(1); } } while (0)

// ---------------------------------------------------------------- the SD card: FAT renames, power cuts
static jmp_buf power_off;
static int io_left = -1;            // >= 0: the power goes off at this many writes/renames from now
static long torn_at = -1;           // the write the power cut lands in keeps this many bytes
static long card_room = -1;         // >= 0: the card is full after this many more bytes (ENOSPC)
static int ios;
static void io_step(void) { ios++; if (io_left >= 0 && io_left-- == 0) longjmp(power_off, 1); }
int safe_test_rename(const char *from, const char *to)
{
	io_step();
	if (access(to, F_OK) == 0) return -1;   // FAT: never over a file
	return rename(from, to);
}
size_t safe_test_fwrite(const void *p, size_t size, size_t n, FILE *f)
{
	if (io_left == 0 && torn_at >= 0) {     // the cut lands in this write: part of it reaches the card
		size_t part = (size_t)torn_at < size * n ? (size_t)torn_at : size * n;
		fwrite(p, 1, part, f);
		fflush(f);
	}
	io_step();
	if (card_room >= 0 && (long)(size * n) > card_room) {
		size_t part = (size_t)card_room;
		card_room = 0;
		fwrite(p, 1, part, f);
		errno = ENOSPC;
		return part / size;
	}
	if (card_room >= 0) card_room -= (long)(size * n);
	return fwrite(p, size, n, f);
}
size_t safe_test_fread(void *p, size_t size, size_t n, FILE *f) { return fread(p, size, n, f); }
int safe_test_fclose(FILE *f) { io_step(); return fclose(f); }
void log_printf(const char *fmt, ...) { (void)fmt; }

// ---------------------------------------------------------------- a layer in memory
static uint8_t layer[DOODLE_H][DOODLE_W];
static uint8_t lget(void *c, int x, int y) { (void)c; CHECK(x >= 0 && y >= 0 && x < DOODLE_W && y < DOODLE_H); return layer[y][x]; }
static void lset(void *c, int x, int y, uint8_t v) { (void)c; CHECK(x >= 0 && y >= 0 && x < DOODLE_W && y < DOODLE_H); layer[y][x] = v; }
static doodle_raster raster(void) { return (doodle_raster){ lget, lset, NULL, DOODLE_W, DOODLE_H, -1, -1, 0 }; }
static void render(const doodle_t *d) { memset(layer, 0, sizeof(layer)); doodle_raster r = raster(); doodle_render(&r, d); }

// a stroke of the stylus through these points, each sampled as a frame
static void stroke(doodle_t *d, int tool, const float (*p)[2], int n, doodle_raster *r)
{
	doodle_seg s;
	for (int i = 0; i < n; i++)
		if (doodle_pen(d, tool, p[i][0], p[i][1], i == 0, &s) && r) doodle_stamp(r, &s);
	doodle_pen_up(d);
}
static void circle(doodle_t *d, int tool, float cx, float cy, float rad, doodle_raster *r)
{
	float p[40][2];
	for (int i = 0; i < 40; i++) { p[i][0] = cx + rad * cosf(i * .16f); p[i][1] = cy + rad * sinf(i * .16f); }
	stroke(d, tool, (const float (*)[2])p, 40, r);
}

static char dir[400], others[440], root[480];
static void put(const char *path, const char *text) { FILE *f = fopen(path, "wb"); CHECK(f); fputs(text, f); fclose(f); }
static size_t slurp(const char *path, char *out, size_t cap)
{
	FILE *f = fopen(path, "rb");
	if (!f) return (size_t)-1;
	size_t n = fread(out, 1, cap, f);
	fclose(f);
	return n;
}
static int files_in(const char *d)
{
	int n = 0;
	DIR *h = opendir(d);
	if (!h) return 0;
	for (struct dirent *e; (e = readdir(h)); ) n += e->d_name[0] != '.';
	closedir(h);
	return n;
}
static void wipe(const char *d)
{
	DIR *h = opendir(d);
	char p[1200];
	if (!h) return;
	for (struct dirent *e; (e = readdir(h)); )
		if (e->d_name[0] != '.') { snprintf(p, sizeof(p), "%s/%s", d, e->d_name); remove(p); }
	closedir(h);
}

// ---------------------------------------------------------------- the checks
static void round_trip(void)
{
	static doodle_t a, b;
	doodle_init(&a, "game/0123abcd");
	CHECK(doodle_empty(&a) && !a.changed);
	circle(&a, DOODLE_SOFT, 100, 100, 20, NULL);
	circle(&a, DOODLE_SHARP, 200, 60, 10, NULL);
	const float line[][2] = { { 10, 190 }, { 310, 190 }, { 319, 199 } };
	stroke(&a, DOODLE_ERASER, line, 3, NULL);   // a step over 127 px is stored as two
	CHECK(a.strokes == 3 && a.changed);
	CHECK(doodle_valid(a.file, DOODLE_FILE_BYTES));
	CHECK(doodle_save(&a) && !a.changed);
	char path[SAFE_PATH_CAP];
	doodle_path(path, sizeof(path), "game/0123abcd");
	struct stat st;
	CHECK(stat(path, &st) == 0 && st.st_size == DOODLE_FILE_BYTES);
	CHECK(doodle_load(&b, "game/0123abcd"));
	CHECK(!memcmp(a.file, b.file, DOODLE_FILE_BYTES) && a.used == b.used && b.strokes == 3);
	static uint8_t first[DOODLE_H][DOODLE_W];
	render(&a); memcpy(first, layer, sizeof(layer));
	render(&b); CHECK(!memcmp(first, layer, sizeof(layer)));
	// another page whose name has the same file name: never shown as this one
	CHECK(!doodle_load(&b, "settings/none") && doodle_empty(&b));
	char other[SAFE_PATH_CAP];
	doodle_path(other, sizeof(other), "settings/none");
	CHECK(rename(path, other) == 0);
	CHECK(!doodle_load(&b, "settings/none") && doodle_empty(&b));
	CHECK(stat(other, &st) == 0);   // left alone, not removed
	CHECK(rename(other, path) == 0);
	// an empty drawing removes its file
	doodle_clear(&b);
	CHECK(doodle_load(&b, "game/0123abcd"));
	doodle_clear(&b);
	CHECK(b.changed && doodle_save(&b) && stat(path, &st) != 0);
}

static uint32_t crc(const uint8_t *p, size_t n)   /* the file's check, from its specification */
{
	uint32_t c = UINT32_MAX;
	while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (c & 1 ? UINT32_C(0xedb88320) : 0); }
	return ~c;
}
static void reseal(uint8_t *f)
{
	unsigned used = f[8] | f[9] << 8;
	if (used < 8 || used > DOODLE_FILE_BYTES) used = DOODLE_FILE_BYTES;   // a lying length: check what is there
	const uint32_t c = crc(f + 8, used - 8);
	for (int i = 0; i < 4; i++) f[4 + i] = (uint8_t)(c >> (8 * i));
}

static void damaged(void)
{
	static doodle_t a, b;
	doodle_init(&a, "settings/customize");
	circle(&a, DOODLE_SOFT, 50, 50, 8, NULL);
	static uint8_t f[DOODLE_FILE_BYTES];
	memcpy(f, a.file, sizeof(f));
	CHECK(doodle_valid(f, sizeof(f)));
	CHECK(!doodle_valid(f, sizeof(f) - 1));
	f[a.used - 1] ^= 1; CHECK(!doodle_valid(f, sizeof(f))); f[a.used - 1] ^= 1;          // the check
	f[0] = 'X'; CHECK(!doodle_valid(f, sizeof(f)) && !doodle_head_ok(f)); f[0] = 'B';
	f[8] = 0xff; f[9] = 0xff; CHECK(!doodle_valid(f, sizeof(f)));                         // longer than the file
	memcpy(f, a.file, sizeof(f));
	f[a.used + 0] = 1;   // bytes after the strokes are ignored (only zeros are written, but junk is harmless)
	CHECK(doodle_valid(f, sizeof(f)));
	// a point walking off the canvas, with a correct check: refused
	static doodle_t c;
	doodle_init(&c, "x");
	const float off[][2] = { { 315, 10 }, { 319, 10 } };
	stroke(&c, DOODLE_SOFT, off, 2, NULL);
	memcpy(f, c.file, sizeof(f));
	const unsigned at = DOODLE_HEAD + 1 + 1;   // the stroke after the one-letter key
	f[at + DOODLE_STROKE_HEAD] = 100;           // +100 in x from 315: off the canvas
	reseal(f);
	CHECK(!doodle_valid(f, sizeof(f)));
	f[at + DOODLE_STROKE_HEAD] = 4;             // +4: still on it
	reseal(f);
	CHECK(doodle_valid(f, sizeof(f)));
	// a damaged file on the card: shown as no drawing, kept (never deleted)
	char path[SAFE_PATH_CAP];
	doodle_path(path, sizeof(path), "settings/customize");
	FILE *w = fopen(path, "wb"); CHECK(w);
	memcpy(f, a.file, sizeof(f)); f[20] ^= 0x55;
	fwrite(f, 1, sizeof(f), w); fclose(w);
	CHECK(!doodle_load(&b, "settings/customize") && doodle_empty(&b));
	struct stat st;
	CHECK(!b.blocked && stat(path, &st) != 0);
	char bad[SAFE_PATH_CAP + 5];
	snprintf(bad, sizeof(bad), "%s.bad", path);
	CHECK(slurp(bad, (char *)b.file, sizeof(b.file)) == sizeof(f) && !memcmp(b.file, f, sizeof(f)));
	remove(bad);
}

static void undo_and_full(void)
{
	static doodle_t a, two;
	doodle_init(&a, "game/undo");
	circle(&a, DOODLE_SOFT, 60, 60, 10, NULL);
	circle(&a, DOODLE_SHARP, 120, 60, 10, NULL);
	two = a;
	circle(&a, DOODLE_ERASER, 90, 60, 30, NULL);
	CHECK(doodle_undo(&a));
	CHECK(a.used == two.used && a.strokes == 2 && !memcmp(a.file, two.file, DOODLE_FILE_BYTES));
	CHECK(doodle_undo(&a) && doodle_undo(&a) && !doodle_undo(&a) && doodle_empty(&a));
	// fill the page: the file never grows past its size, the pencil stops, undo makes room again
	doodle_init(&a, "game/full");
	doodle_seg s;
	int strokes = 0;
	for (int i = 0; i < 4000 && !a.full; i++) {
		doodle_pen(&a, DOODLE_SOFT, 5, 5, true, &s);
		for (int k = 0; k < 60 && !a.full; k++) doodle_pen(&a, DOODLE_SOFT, (float)(5 + (k * 37) % 300), (float)(5 + (k * 53) % 190), false, &s);
		doodle_pen_up(&a);
		strokes++;
	}
	CHECK(a.full && a.used <= DOODLE_FILE_BYTES && doodle_valid(a.file, DOODLE_FILE_BYTES));
	CHECK(!doodle_pen(&a, DOODLE_SOFT, 10, 10, true, &s) || a.used <= DOODLE_FILE_BYTES);
	CHECK(doodle_undo(&a) && !a.full);
	CHECK(doodle_pen(&a, DOODLE_SOFT, 10, 10, true, &s));
	CHECK(doodle_save(&a));
	static doodle_t b;
	CHECK(doodle_load(&b, "game/full") && b.used == a.used);
	doodle_clear(&b); CHECK(doodle_save(&b));
	(void)strokes;
}

static void drawing(void)
{
	memset(layer, 0, sizeof(layer));
	doodle_raster r = raster();
	doodle_seg dot = { 100, 100, 100, 100, DOODLE_SOFT };
	doodle_stamp(&r, &dot);
	CHECK(layer[100][100] == 255 && layer[100][101] == 255 && layer[100][103] == 0);
	CHECK(r.x0 == 99 && r.x1 == 101 && r.y0 == 99 && r.y1 == 101);
	doodle_seg rub = { 100, 100, 100, 100, DOODLE_ERASER };
	doodle_stamp(&r, &rub);
	CHECK(layer[100][100] == 0 && layer[100][102] == 0);
	// corners and edges: nothing outside the canvas is touched (lset checks)
	doodle_seg edges[] = { { 0, 0, 0, 0, DOODLE_ERASER }, { 319, 199, 319, 199, DOODLE_SOFT }, { 0, 199, 319, 0, DOODLE_SOFT } };
	for (int i = 0; i < 3; i++) doodle_stamp(&r, &edges[i]);
	CHECK(layer[199][319] == 255 && layer[100][160] > 0);
	// what the pen draws while drawing is what the file draws when the page opens again
	static doodle_t a;
	static uint8_t live[DOODLE_H][DOODLE_W];
	doodle_init(&a, "live");
	memset(layer, 0, sizeof(layer));
	r = raster();
	circle(&a, DOODLE_SOFT, 150, 100, 40, &r);
	circle(&a, DOODLE_ERASER, 150, 60, 15, &r);
	const float zig[][2] = { { 20, 20 }, { 40, 60 }, { 60, 20 }, { 80, 60 } };
	stroke(&a, DOODLE_SHARP, zig, 4, &r);
	memcpy(live, layer, sizeof(layer));
	render(&a);
	CHECK(!memcmp(live, layer, sizeof(layer)));
}

// The player's data: the drawing folder sits next to saves, states and settings, which a save must never touch.
static const char *const other_names[] = { "config.ini", "saves.sav", "state.p0" };
static char other_bytes[3][64];
static void others_put(void)
{
	char p[800];
	for (int i = 0; i < 3; i++) {
		snprintf(other_bytes[i], sizeof(other_bytes[i]), "player data %d: keep me", i);
		snprintf(p, sizeof(p), "%s/%s", others, other_names[i]);
		put(p, other_bytes[i]);
	}
}
static void others_check(void)
{
	char p[800], got[128];
	for (int i = 0; i < 3; i++) {
		snprintf(p, sizeof(p), "%s/%s", others, other_names[i]);
		size_t n = slurp(p, got, sizeof(got));
		CHECK(n == strlen(other_bytes[i]) && !memcmp(got, other_bytes[i], n));
	}
	CHECK(files_in(others) == 4);   // the three files and the drawings' folder
}

static void power_cuts(void)
{
	static doodle_t old, now, back;
	doodle_init(&old, "game/power");
	circle(&old, DOODLE_SOFT, 80, 80, 15, NULL);
	now = old;
	circle(&now, DOODLE_SHARP, 200, 120, 25, NULL);
	static const char *const keys[] = { "game/power" };
	volatile int cases = 0, recovered = 0;
	// mode 0: the power goes off at a write, rename or close (a write keeps part of its bytes);
	// mode 1: at each of the crash-safe code's own steps (safe_test_crash_after)
	for (volatile int mode = 0; mode < 2; mode++)
	for (volatile int kind = 0; kind < 3; kind++)      // 0: a new drawing replaces the old, 1: the first drawing, 2: erased
		for (volatile int cut = 0; ; cut++) {
			wipe(root);
			others_put();
			if (kind != 1) { static doodle_t w; w = old; CHECK(doodle_save(&w)); }
			static doodle_t saving;
			if (kind == 1) saving = now;
			else {
				CHECK(doodle_load(&saving, keys[0]));
				if (kind == 2) doodle_clear(&saving);
				else circle(&saving, DOODLE_SHARP, 200, 120, 25, NULL);
			}
			saving.changed = true;
			ios = 0;
			volatile bool finished = false;
			if (mode == 0) {
				io_left = cut;
				torn_at = cut % 2 ? DOODLE_FILE_BYTES / 3 : -1;
				if (!setjmp(power_off)) { doodle_save(&saving); finished = true; }
				io_left = -1;
			} else {
				safe_test_crash_after = cut;
				doodle_save(&saving);
				finished = safe_test_crash_after != -2;
				safe_test_crash_after = -1;
			}
			// the console starts again: whatever is there is the old drawing or the new one, whole
			// the app's own route after a restart: list the folder, then read the page only if the listing says so
			doodle_index_scan();
			const bool got = doodle_index_maybe(keys[0]) && doodle_load(&back, keys[0]);
			if (!got && !doodle_index_maybe(keys[0])) doodle_init(&back, keys[0]);
			{   // the cut left no <page>.bbd: the drawing came back from the crash-safe copy, through the listing
				char main_name[SAFE_PATH_CAP];
				struct stat st;
				doodle_path(main_name, sizeof(main_name), keys[0]);
				if (got && stat(main_name, &st) != 0) recovered++;
			}
			if (kind == 2) CHECK(!got ? doodle_empty(&back) : !memcmp(back.file, old.file, DOODLE_FILE_BYTES));
			else if (kind == 1) CHECK(!got ? doodle_empty(&back) : !memcmp(back.file, now.file, DOODLE_FILE_BYTES));
			else CHECK(got && (!memcmp(back.file, old.file, DOODLE_FILE_BYTES) || !memcmp(back.file, now.file, DOODLE_FILE_BYTES)));
			if (finished) {
				if (kind == 2) CHECK(!got);
				else CHECK(got && !memcmp(back.file, now.file, DOODLE_FILE_BYTES));
			}
			others_check();
			// and the next save after the cut puts the new drawing in place
			CHECK(!back.blocked);   // a torn first file was set aside automatically
			saving = kind == 2 ? old : now;
			saving.loaded = got;
			if (kind == 2) doodle_clear(&saving);
			saving.changed = true;
			CHECK(doodle_save(&saving));
			const bool again = doodle_load(&back, keys[0]);
			CHECK(kind == 2 ? !again : again && !memcmp(back.file, now.file, DOODLE_FILE_BYTES));
			others_check();
			cases++;
			if (finished) break;
		}
	CHECK(cases > 6 && recovered > 0);
	printf("doodle: %d power cuts during saves (%d recovered from the crash-safe copy), the drawing old or new and whole, the player's other files untouched\n", cases, recovered);
}

static void folder(void)
{
	wipe(root);
	doodle_index_scan();
	CHECK(doodle_index_count() == 0 && !doodle_index_maybe("game/a"));
	static doodle_t a;
	const char *pages[] = { "game/a", "game/b", "settings/customize" };
	for (int i = 0; i < 3; i++) {
		doodle_init(&a, pages[i]);
		circle(&a, DOODLE_SOFT, 50, 50, 5, NULL);
		CHECK(doodle_save(&a));
	}
	CHECK(doodle_index_count() == 3 && doodle_index_maybe("game/b") && !doodle_index_maybe("game/c"));
	doodle_index_scan();
	CHECK(doodle_index_count() == 3 && doodle_index_maybe("settings/customize"));
	char stray[800];
	snprintf(stray, sizeof(stray), "%s/notes.txt", root);
	put(stray, "not a drawing");
	others_put();
	CHECK(doodle_clear_all() == 3);
	CHECK(doodle_index_count() == 0 && files_in(root) == 1);   // only what is not a drawing stays
	others_check();
	remove(stray);
	// no folder at all: no drawings, nothing created by looking
	rmdir(root);
	doodle_index_scan();
	CHECK(doodle_index_count() == 0);
	struct stat st;
	CHECK(stat(root, &st) != 0);
	doodle_init(&a, "game/a");
	CHECK(!doodle_load(&a, "game/a") && stat(root, &st) != 0);
	mkdir(root, 0777);
}

static void long_names(void)
{
	static doodle_t a, b;
	char one[300], two[300], n1[DOODLE_KEY_MAX], n2[DOODLE_KEY_MAX];
	memset(one, 'g', 299); one[299] = 0;
	memcpy(two, one, sizeof(two)); two[298] = 'h';   // the same start, a different end
	CHECK(strlen(doodle_key_norm(one, n1)) < DOODLE_KEY_MAX && strcmp(doodle_key_norm(one, n1), doodle_key_norm(two, n2)));
	doodle_init(&a, one);
	circle(&a, DOODLE_SOFT, 30, 30, 5, NULL);
	CHECK(doodle_save(&a));
	CHECK(doodle_load(&b, one) && b.strokes == 1);
	CHECK(!doodle_load(&b, two) && doodle_empty(&b));
	doodle_init(&b, one); b.changed = true; CHECK(!doodle_save(&b));
	CHECK(doodle_load(&b, one));
	doodle_clear(&b); CHECK(doodle_save(&b));
}

// Drawing mode's input: only a touch that starts on the page draws; the tray, the opening tap and buttons never do.
enum { T = 1 << 20, B = 2, Y = 2048, X = 1024, L = 512, R = 256 };
static const doodle_keys keys = { T, B, Y, L, R, X };
static int step(doodle_editor *e, uint32_t down, uint32_t held, int x, int y, bool *first)
{
	return doodle_editor_step(e, &keys, down, held, x, y, first);
}
static void routing(void)
{
	doodle_editor e;
	bool first;
	doodle_editor_open(&e);
	CHECK(e.tool == DOODLE_SOFT);
	// the pencil's tap is still down when drawing opens: it never draws, even when the stylus moves
	CHECK(step(&e, 0, T, 297, 17, &first) == DOODLE_DO_NOTHING);
	CHECK(step(&e, 0, T, 250, 60, &first) == DOODLE_DO_NOTHING);
	CHECK(step(&e, 0, 0, 0, 0, &first) == DOODLE_DO_NOTHING && e.armed && !e.lift);
	// a stroke on the page: first, then on; dragging over the bar keeps drawing (the pen is clamped to the page)
	CHECK(step(&e, T, T, 100, 100, &first) == DOODLE_DO_DRAW && first);
	CHECK(step(&e, 0, T, 110, 105, &first) == DOODLE_DO_DRAW && !first);
	CHECK(step(&e, 0, T, 110, 230, &first) == DOODLE_DO_DRAW && !first);
	CHECK(step(&e, X, T | X, 110, 230, &first) == DOODLE_DO_ERASE_PAGE && e.lift && !e.pen);
	CHECK(step(&e, 0, T, 110, 105, &first) == DOODLE_DO_DRAW && first);
	CHECK(step(&e, 0, 0, 0, 0, &first) == DOODLE_DO_NOTHING && e.lift && !e.pen);
	// a touch that starts on the tray picks a tool and never draws, even dragged up onto the page
	CHECK(step(&e, T, T, 96, 220, &first) == DOODLE_DO_TOOL && e.tool == DOODLE_SHARP);
	CHECK(step(&e, 0, T, 96, 120, &first) == DOODLE_DO_NOTHING && !e.pen);
	CHECK(step(&e, 0, 0, 0, 0, &first) == DOODLE_DO_NOTHING);
	// the eraser; tapped again: erase the whole page (the app asks first)
	CHECK(step(&e, T, T, 160, 220, &first) == DOODLE_DO_TOOL && e.tool == DOODLE_ERASER);
	step(&e, 0, 0, 0, 0, &first);
	CHECK(step(&e, T, T, 170, 230, &first) == DOODLE_DO_ERASE_PAGE);
	step(&e, 0, 0, 0, 0, &first);
	CHECK(step(&e, T, T, 224, 220, &first) == DOODLE_DO_UNDO);
	step(&e, 0, 0, 0, 0, &first);
	CHECK(step(&e, T, T, 300, 239, &first) == DOODLE_DO_DONE);
	// buttons: B done, Y undo, L / R the tools round; a button never draws, even with the stylus down
	doodle_editor_open(&e);
	step(&e, 0, 0, 0, 0, &first);
	CHECK(step(&e, R, 0, 0, 0, &first) == DOODLE_DO_TOOL && e.tool == DOODLE_SHARP);
	CHECK(step(&e, L, 0, 0, 0, &first) == DOODLE_DO_TOOL && e.tool == DOODLE_SOFT);
	CHECK(step(&e, L, 0, 0, 0, &first) == DOODLE_DO_TOOL && e.tool == DOODLE_ERASER);
	CHECK(step(&e, Y | T, T, 50, 50, &first) == DOODLE_DO_UNDO && !e.pen);
	CHECK(step(&e, B, T, 50, 50, &first) == DOODLE_DO_DONE);
	// a tool change or undo while the stylus is down ends that stroke: the next sample starts a new one with the new tool
	doodle_editor_open(&e);
	step(&e, 0, 0, 0, 0, &first);
	CHECK(step(&e, T, T, 40, 40, &first) == DOODLE_DO_DRAW && first);
	CHECK(step(&e, R, T, 45, 40, &first) == DOODLE_DO_TOOL && e.lift && !e.pen && e.tool == DOODLE_SHARP);
	CHECK(step(&e, 0, T, 50, 40, &first) == DOODLE_DO_DRAW && first);
	CHECK(step(&e, Y, T, 55, 40, &first) == DOODLE_DO_UNDO && e.lift && !e.pen);
	CHECK(step(&e, 0, T, 60, 40, &first) == DOODLE_DO_DRAW && first);
	// the tray's tabs cover the bar, one fifth each
	CHECK(doodle_tray_tab(0) == DOODLE_TAB_SOFT && doodle_tray_tab(63) == DOODLE_TAB_SOFT && doodle_tray_tab(64) == DOODLE_TAB_SHARP);
	CHECK(doodle_tray_tab(319) == DOODLE_TAB_DONE && doodle_tray_tab(256) == DOODLE_TAB_DONE && doodle_tray_tab(255) == DOODLE_TAB_UNDO);
	// the pencil's tap box: on the pencil; never on the first row of a Room card, the letter tabs, or the list looks'
	// letter strip and rows (a tap there must still reach the page)
	CHECK(doodle_pencil_hit((int)UI_DOODLE_PEN_CX, (int)UI_DOODLE_PEN_CY));
	const int box_bottom = (int)UI_DOODLE_PEN_CY + UI_DOODLE_PEN_HIT_Y;
	CHECK(box_bottom < UI_ROOM_CARD_ROWS_Y && box_bottom < UI_ROOM_TAB_Y - UI_ROOM_TAB_RAISE);
	CHECK(box_bottom < UI_LIST_TOP + UI_LIST_ROW && box_bottom < UI_CARD_ROWS_Y);
	for (int x = 0; x < DOODLE_W; x++) CHECK(!doodle_pencil_hit(x, UI_ROOM_CARD_ROWS_Y) && !doodle_pencil_hit(x, UI_LIST_TOP + UI_LIST_ROW));
	CHECK((int)UI_DOODLE_PEN_CX + UI_DOODLE_PEN_HIT_X < DOODLE_W && 2 * UI_DOODLE_PEN_HIT_X >= 32);   // wide enough for a stylus
}

// No memory for the file's buffer: no drawing shown, nothing on the card changed, no crash.
static void *no_memory(size_t size) { (void)size; return NULL; }
static void no_release(void *p) { (void)p; }
static void memory_fallback(void)
{
	static doodle_t a, b;
	doodle_init(&a, "game/low");
	circle(&a, DOODLE_SOFT, 40, 40, 6, NULL);
	CHECK(doodle_save(&a));
	safe_set_buffers(no_memory, no_release);
	CHECK(!doodle_load(&b, "game/low") && doodle_empty(&b));
	safe_set_buffers(NULL, NULL);
	CHECK(doodle_load(&b, "game/low") && b.strokes == 1);   // the file was left as it was
	doodle_clear(&b); CHECK(doodle_save(&b));
}

// The card is full on Done: nothing replaced, the strokes kept to try again, no stray temporary file.
static void card_full(void)
{
	static doodle_t a, b;
	wipe(root);
	doodle_init(&a, "game/full-card");
	circle(&a, DOODLE_SOFT, 50, 50, 10, NULL);
	CHECK(doodle_save(&a));
	circle(&a, DOODLE_SHARP, 150, 80, 10, NULL);
	card_room = 1000;
	CHECK(!doodle_save(&a) && a.changed);
	card_room = -1;
	CHECK(doodle_load(&b, "game/full-card") && b.strokes == 1);   // the old drawing, whole
	char tmp[SAFE_PATH_CAP + 8];
	doodle_path(tmp, sizeof(tmp) - 4, "game/full-card");
	strcat(tmp, ".tmp");
	struct stat st;
	CHECK(stat(tmp, &st) != 0);
	CHECK(doodle_save(&a) && !a.changed && doodle_load(&b, "game/full-card") && b.strokes == 2);   // the next Done
	doodle_clear(&b); CHECK(doodle_save(&b));
}

static void recover_drawing(void)
{
	static doodle_t saved, page;
	char path[SAFE_PATH_CAP], other[SAFE_PATH_CAP + 8];
	doodle_path(path, sizeof(path), "collection");
	doodle_init(&saved, "collection");
	circle(&saved, DOODLE_SOFT, 40, 40, 5, NULL);
	CHECK(doodle_save(&saved));
	for (int src = SAFE_BACKUP; src <= SAFE_TEMP; src++) {
		CHECK(safe_candidate_path(other, path, src) && !rename(path, other));
		put(path, "torn");
		CHECK(doodle_load(&page, "collection") && page.loaded && !page.blocked);
		CHECK(!memcmp(saved.file, page.file, sizeof(page.file)));
		CHECK(!rename(other, path));
	}
	put(path, "torn");
	CHECK(!doodle_load(&page, "collection") && !page.blocked);
	snprintf(other, sizeof(other), "%s.bad", path);
	char got[8];
	CHECK(slurp(other, got, sizeof(got)) == 4 && !memcmp(got, "torn", 4));
	circle(&page, DOODLE_SOFT, 50, 50, 5, NULL);
	CHECK(doodle_save(&page) && doodle_load(&saved, "collection") && saved.strokes == 1);
	CHECK(slurp(other, got, sizeof(got)) == 4 && !memcmp(got, "torn", 4));
	doodle_clear(&saved); CHECK(doodle_save(&saved)); remove(other);
}

// Files that are not a drawing: too big, too small, a header or stroke that lies (with a correct check).
static void bad_files(void)
{
	static doodle_t a, b;
	static uint8_t f[DOODLE_FILE_BYTES * 2];
	char path[SAFE_PATH_CAP];
	doodle_path(path, sizeof(path), "game/bad");
	doodle_init(&a, "game/bad");
	circle(&a, DOODLE_SOFT, 60, 60, 8, NULL);
	const size_t sizes[] = { DOODLE_FILE_BYTES * 2, DOODLE_FILE_BYTES - 1, 12, 0 };
	for (unsigned i = 0; i < sizeof(sizes) / sizeof(*sizes); i++) {
		memset(f, 0, sizeof(f));
		memcpy(f, a.file, DOODLE_FILE_BYTES);
		FILE *w = fopen(path, "wb"); CHECK(w); fwrite(f, 1, sizes[i], w); fclose(w);
		CHECK(!doodle_load(&b, "game/bad") && doodle_empty(&b) && !b.blocked);
		CHECK(access(path, F_OK) != 0);
	}
	remove(path);
	const unsigned at = DOODLE_HEAD + 1 + a.file[DOODLE_HEAD];   // the first stroke
	struct { unsigned offset, value, bytes; } lies[] = {   // a field set to a lie (one or two bytes, little end first)
		{ DOODLE_HEAD, DOODLE_KEY_MAX, 1 },   // the key's length
		{ 8, 4, 2 },                          // bytes used shorter than the header
		{ 10, 0xffff, 2 },                    // 65535 strokes
		{ at, DOODLE_TOOLS, 1 },              // no such tool
		{ at + 1, 0, 2 },                     // a stroke of no points
		{ at + 1, 0xffff, 2 },                // 65535 points
		{ at + 3, DOODLE_W, 2 },              // x 320
		{ at + 5, DOODLE_H, 1 },              // y 200
	};
	for (unsigned i = 0; i < sizeof(lies) / sizeof(*lies); i++) {
		memcpy(f, a.file, DOODLE_FILE_BYTES);
		f[lies[i].offset] = (uint8_t)lies[i].value;
		if (lies[i].bytes == 2) f[lies[i].offset + 1] = (uint8_t)(lies[i].value >> 8);
		reseal(f);
		CHECK(!doodle_valid(f, DOODLE_FILE_BYTES));
	}
}

// The check the file carries is the standard CRC-32 (bit by bit, from its definition).
static void check_value(void)
{
	static doodle_t a;
	doodle_init(&a, "game/crc");
	circle(&a, DOODLE_SOFT, 100, 100, 30, NULL);
	const unsigned used = a.file[8] | a.file[9] << 8;
	const uint32_t want = crc(a.file + 8, used - 8);
	CHECK((a.file[4] | a.file[5] << 8 | a.file[6] << 16 | (uint32_t)a.file[7] << 24) == want);
	CHECK(crc((const uint8_t *)"123456789", 9) == 0xcbf43926u);   // the reference itself is right
	// the check is computed when a stroke ends, not for every stylus sample (the Old 3DS's frame budget)
	doodle_seg seg;
	uint8_t before[4];
	CHECK(doodle_pen(&a, DOODLE_SOFT, 20, 20, true, &seg));
	memcpy(before, a.file + 4, 4);
	for (int i = 1; i < 30; i++) doodle_pen(&a, DOODLE_SOFT, 20.0f + i * 3, 20, false, &seg);
	CHECK(!memcmp(before, a.file + 4, 4));
	doodle_pen_up(&a);
	CHECK(memcmp(before, a.file + 4, 4) && doodle_valid(a.file, DOODLE_FILE_BYTES));
}

// A move longer than one stored step: the file draws the same straight line the stylus drew.
static void long_moves(void)
{
	static doodle_t a;
	static uint8_t live[DOODLE_H][DOODLE_W];
	doodle_init(&a, "game/long");
	memset(layer, 0, sizeof(layer));
	doodle_raster r = raster();
	const float jump[][2] = { { 2, 2 }, { 302, 102 }, { 10, 190 }, { 315, 5 } };
	stroke(&a, DOODLE_SOFT, jump, 4, &r);
	memcpy(live, layer, sizeof(layer));
	render(&a);
	CHECK(!memcmp(live, layer, sizeof(layer)));
	CHECK(doodle_valid(a.file, DOODLE_FILE_BYTES));
}

// The brush's reference: every pixel of the bounding box, straight from the definition.
static void stamp_reference(const doodle_seg *s)
{
	const float rad = doodle_tool_radius(s->tool), outer = rad + .5f;
	const float vx = s->x1 - s->x0, vy = s->y1 - s->y0, len2 = vx * vx + vy * vy;
	for (int y = 0; y < DOODLE_H; y++)
		for (int x = 0; x < DOODLE_W; x++) {
			float t = len2 > 0 ? ((x - s->x0) * vx + (y - s->y0) * vy) / len2 : 0;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			const float ex = x - (s->x0 + t * vx), ey = y - (s->y0 + t * vy);
			float a = outer - sqrtf(ex * ex + ey * ey);
			if (a <= 0) continue;
			if (a > 1) a = 1;
			const uint8_t v = (uint8_t)(a * 255 + .5f), old = layer[y][x];
			layer[y][x] = s->tool == DOODLE_ERASER ? (uint8_t)(old < 255 - v ? old : 255 - v) : (old > v ? old : v);
		}
}
// The worst strokes (a corner-to-corner jump, a fast diagonal eraser swipe): the same pixels as the reference, while
// looking at a small part of the bounding box (the Old 3DS's 1.5 ms menu step).
static void brush_cost(void)
{
	static uint8_t want[DOODLE_H][DOODLE_W];
	const doodle_seg strokes[] = { { 0, 0, 319, 199, DOODLE_ERASER }, { 0, 0, 319, 199, DOODLE_SOFT }, { 300, 20, 200, 120, DOODLE_ERASER },
		{ 10, 100, 310, 101, DOODLE_SHARP }, { 160, 0, 161, 199, DOODLE_SOFT }, { 50, 50, 50, 50, DOODLE_ERASER } };
	for (unsigned i = 0; i < sizeof(strokes) / sizeof(*strokes); i++) {
		const doodle_seg *s = &strokes[i];
		for (int y = 0; y < DOODLE_H; y++) for (int x = 0; x < DOODLE_W; x++) layer[y][x] = (uint8_t)(x * 7 + y * 13);
		stamp_reference(s);
		memcpy(want, layer, sizeof(layer));
		for (int y = 0; y < DOODLE_H; y++) for (int x = 0; x < DOODLE_W; x++) layer[y][x] = (uint8_t)(x * 7 + y * 13);
		doodle_raster r = raster();
		doodle_stamp(&r, s);
		CHECK(!memcmp(want, layer, sizeof(layer)));
		const float reach = doodle_tool_radius(s->tool) + 1;
		const float box = (fabsf(s->x1 - s->x0) + 2 * reach + 1) * (fabsf(s->y1 - s->y0) + 2 * reach + 1);
		const float len = sqrtf((s->x1 - s->x0) * (s->x1 - s->x0) + (s->y1 - s->y0) * (s->y1 - s->y0));
		// the band the brush can touch, with its rounding: a few pixels per pixel of length and of width
		CHECK(r.visited <= (unsigned)(6 * (len + 2 * reach + 2) * (2 * reach + 2)) && (r.visited < box / 4 || box < 2000));
		if (i == 0) printf("doodle: corner-to-corner eraser looks at %u pixels (its box: %.0f)\n", r.visited, box);
	}
}

// A first-fit allocator model of a memory region: blocks in address order, the largest free run measurable.
#define ARENA (256 * 1024)
#define ARENA_BLOCKS 64
static struct { size_t at, size; } arena_used[ARENA_BLOCKS];
static int arena_n;
static unsigned char arena_mem[ARENA];
static void *arena_alloc(size_t size)
{
	size = (size + 15) & ~(size_t)15;
	size_t at = 0;
	for (int i = 0; i <= arena_n; i++) {
		const size_t end = i < arena_n ? arena_used[i].at : ARENA;
		if (end - at >= size) {
			CHECK(arena_n < ARENA_BLOCKS);
			memmove(&arena_used[i + 1], &arena_used[i], (size_t)(arena_n - i) * sizeof(*arena_used));
			arena_used[i].at = at, arena_used[i].size = size;
			arena_n++;
			return arena_mem + at;
		}
		if (i < arena_n) at = arena_used[i].at + arena_used[i].size;
	}
	return NULL;
}
static void arena_free(void *p)
{
	const size_t at = (size_t)((unsigned char *)p - arena_mem);
	for (int i = 0; i < arena_n; i++)
		if (arena_used[i].at == at) {
			memmove(&arena_used[i], &arena_used[i + 1], (size_t)(arena_n - i - 1) * sizeof(*arena_used));
			arena_n--;
			return;
		}
	CHECK(false);
}
static size_t arena_largest(void)
{
	size_t at = 0, best = 0;
	for (int i = 0; i <= arena_n; i++) {
		const size_t end = i < arena_n ? arena_used[i].at : ARENA;
		if (end - at > best) best = end - at;
		if (i < arena_n) at = arena_used[i].at + arena_used[i].size;
	}
	return best;
}
// What a page does: its own big block (Settings' rows), the drawings open, a stroke, Done, the page closes (rows freed
// before or after the drawings). Afterwards every block of the drawings is back and the largest free run is whole.
static void page_memory(void)
{
	doodle_set_memory(arena_alloc, arena_free);
	for (int order = 0; order < 2; order++)
		for (int had = 0; had < 2; had++) {
			wipe(root);
			if (had) { static doodle_t w; doodle_init(&w, "settings/other"); circle(&w, DOODLE_SOFT, 30, 30, 5, NULL); CHECK(doodle_save(&w)); }
			doodle_index_free();
			const size_t before = arena_largest();
			void *rows = arena_alloc(100 * 1024);
			CHECK(rows);
			doodle_index_scan();                                    // the page opens
			doodle_t *d = doodle_alloc(sizeof(*d));                 // the pencil is tapped
			CHECK(d);
			doodle_load(d, "settings/top");
			circle(d, DOODLE_SOFT, 100, 100, 20, NULL);
			CHECK(doodle_save(d));                                  // Done (the listing notes the new page)
			if (order) arena_free(rows);
			doodle_release_block(d);                                // the page closes (doodle_release)
			doodle_index_free();
			if (!order) arena_free(rows);
			CHECK(arena_n == 0 && arena_largest() == before);
		}
	// Erasing the last drawing gives the listing's memory back at once
	wipe(root);
	doodle_index_scan();
	static doodle_t e;
	doodle_init(&e, "game/last"); circle(&e, DOODLE_SOFT, 30, 30, 5, NULL); CHECK(doodle_save(&e));
	CHECK(arena_n == 1);
	doodle_clear(&e); CHECK(doodle_save(&e));
	CHECK(arena_n == 0 && doodle_index_count() == 0);
	doodle_index_free();
	doodle_set_memory(NULL, NULL);
	wipe(root);
}

// The listing keeps no memory when there is nothing, and gives it back on request (a game starts).
static void listing_memory(void)
{
	wipe(root);
	doodle_index_scan();
	CHECK(doodle_index_count() == 0);
	doodle_index_free();
	CHECK(doodle_index_count() == -1 && doodle_index_maybe("game/x"));   // unknown: a page looks for its file
	char name[SAFE_PATH_CAP + 8];
	doodle_path(name, sizeof(name) - 4, "game/x");
	strcat(name, ".tmp");
	put(name, "not a whole drawing");
	doodle_index_scan();
	CHECK(doodle_index_count() == 1 && doodle_index_maybe("game/x"));   // a leftover copy counts: the load decides
	static doodle_t a;
	CHECK(!doodle_load(&a, "game/x") && doodle_empty(&a));
	CHECK(!a.blocked && doodle_clear_all() == 0 && files_in(root) == 1);
	doodle_index_scan();
	CHECK(doodle_index_count() == 0);   // .tmp.bad is preserved, never a page
	snprintf(name, sizeof(name), "%s/ 1234567.bbd", root); put(name, "x");   // not a page name
	snprintf(name, sizeof(name), "%s/+1234567.bbd", root); put(name, "x");
	snprintf(name, sizeof(name), "%s/0x123456.bbd", root); put(name, "x");
	doodle_index_scan();
	CHECK(doodle_index_count() == 0);
	wipe(root);
}

static void disabled_store(void)
{
	static doodle_t drawing;
	char path[SAFE_PATH_CAP];
	doodle_store_root("");
	CHECK(!doodle_store_ready());
	errno = 0;
	CHECK(!doodle_path(path, sizeof(path), "settings/top"));
	CHECK(!doodle_load(&drawing, "settings/top") && doodle_empty(&drawing));
	CHECK(!doodle_save(&drawing));
	doodle_index_scan();
	CHECK(doodle_index_count() == 0);
	CHECK(doodle_clear_all() == 0);
	CHECK(errno == 0);   // no attempt to access an empty directory or absolute path
	doodle_store_root(root);
	CHECK(doodle_store_ready());
}

static void memory(void)
{
	CHECK(!doodle_memory_ok(0, 0));
	CHECK(!doodle_memory_ok(64u << 20, 1u << 20));       // linear memory is short
	CHECK(!doodle_memory_ok(256u * 1024, 64u << 20));    // the heap's largest block is short
	CHECK(doodle_memory_ok(1u << 20, 2u << 20));
}

int main(void)
{
	const char *t = getenv("TMPDIR");
	snprintf(dir, sizeof(dir), "%s/doodle-XXXXXX", t && *t ? t : "/tmp");
	CHECK(mkdtemp(dir));
	snprintf(others, sizeof(others), "%s/BreadBox", dir);
	snprintf(root, sizeof(root), "%s/doodles", others);
	CHECK(mkdir(others, 0777) == 0 && mkdir(root, 0777) == 0);
	doodle_store_root(root);
	round_trip();
	damaged();
	undo_and_full();
	drawing();
	others_put();
	power_cuts();
	folder();
	long_names();
	routing();
	memory_fallback();
	card_full();
	recover_drawing();
	bad_files();
	check_value();
	long_moves();
	brush_cost();
	page_memory();
	listing_memory();
	disabled_store();
	memory();
	wipe(root); rmdir(root); wipe(others); rmdir(others); rmdir(dir);
	printf("doodle: PASS\n");
	return 0;
}
