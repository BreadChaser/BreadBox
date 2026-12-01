/* Drawings on the notebook pages, the portable part: the stroke list, its file, drawing it into a layer, and the
 * folder of drawings on the SD card (doodle.h). Host test: tests/doodle. */
#include "doodle.h"
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "safefile.h"
#include "ui_style.h"
#ifdef __3DS__
#include "cold_code.h"
#include "app_paths.h"
BB_MENU_OBJECT_TEXT_CONST;
#define DOODLE_DEFAULT_ROOT APP_SD_ROOT "/doodles"
#else
#define DOODLE_DEFAULT_ROOT "doodles"
#endif

#define KEY_AT DOODLE_HEAD               // the key's length, then the key
#define MAGIC "BBD1"
#define SMOOTH .5f                       // each sample moves the pencil half way to the stylus (a resistive screen jitters)
#define HEAP_KEEP (512u * 1024)          // doodle_memory_ok: largest free heap block left after the drawing's 8 KiB
#define LINEAR_KEEP (1024u * 1024)       // ... and linear memory after the layer's textures (80 KiB)
#define LINEAR_NEED (96u * 1024)       // the layer (80 KiB), the strokes (8 KiB), the listing (4 KiB), the state

// Every block the drawings hold comes from here (the app: linear memory, never the game's heap; host tests: a model).
static void *(*mem_alloc)(size_t);   // NULL: malloc / free (zeroed state, no initialised data)
static void (*mem_release)(void *);
void doodle_set_memory(void *(*alloc)(size_t), void (*release)(void *)) { mem_alloc = alloc; mem_release = release; }
void *doodle_alloc(size_t size) { return mem_alloc ? mem_alloc(size) : malloc(size); }
void doodle_release_block(void *p)
{
	if (!p) return;
	if (mem_release) mem_release(p);
	else free(p);
}

static const float radius[DOODLE_TOOLS] = { 1.5f, .8f, 5.0f };   // soft pencil, sharp pencil, eraser (px)

static unsigned get16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t get32(const uint8_t *p) { return get16(p) | (uint32_t)get16(p + 2) << 16; }
static void put32(uint8_t *p, uint32_t v) { put16(p, v & 0xffff); put16(p + 2, v >> 16); }

// CRC-32 (the zlib polynomial) four bits at a time from a 16-entry table: computed when a stroke ends, on undo and on
// save, never per stylus sample.
static const uint32_t crc_nibble[16] = {
	0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
	0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
};
static uint32_t crc32_of(const uint8_t *p, size_t n)
{
	uint32_t c = UINT32_MAX;
	while (n--) {
		c ^= *p++;
		c = (c >> 4) ^ crc_nibble[c & 15];
		c = (c >> 4) ^ crc_nibble[c & 15];
	}
	return ~c;
}

uint32_t doodle_key_hash(const char *key)   /* FNV-1a */
{
	uint32_t h = UINT32_C(2166136261);
	for (; *key; key++) h = (h ^ (uint8_t)*key) * UINT32_C(16777619);
	return h;
}

// A long page name (a game's key can be 250 letters) keeps its start and ends in its whole name's hash.
const char *doodle_key_norm(const char *key, char out[DOODLE_KEY_MAX])
{
	const size_t n = strlen(key);
	if (n < DOODLE_KEY_MAX) { memcpy(out, key, n + 1); return out; }
	snprintf(out, DOODLE_KEY_MAX, "%.*s#%08lx", DOODLE_KEY_MAX - 10, key, (unsigned long)doodle_key_hash(key));
	return out;
}

float doodle_tool_radius(int tool) { return radius[tool >= 0 && tool < DOODLE_TOOLS ? tool : 0]; }

static unsigned strokes_at(const uint8_t *f) { return KEY_AT + 1 + f[KEY_AT]; }

static void seal(doodle_t *d)   // the header's counts and check follow the strokes
{
	put16(d->file + 8, d->used);
	put16(d->file + 10, d->strokes);
	put32(d->file + 4, crc32_of(d->file + 8, d->used - 8));
}

void doodle_init(doodle_t *d, const char *page)
{
	char key[DOODLE_KEY_MAX];
	doodle_key_norm(page, key);
	const size_t n = strlen(key);
	memset(d, 0, sizeof(*d));
	memcpy(d->file, MAGIC, 4);
	d->file[KEY_AT] = (uint8_t)n;
	memcpy(d->file + KEY_AT + 1, key, n);
	d->used = (uint16_t)strokes_at(d->file);
	seal(d);
}

const char *doodle_key(const doodle_t *d, char out[DOODLE_KEY_MAX])
{
	memcpy(out, d->file + KEY_AT + 1, d->file[KEY_AT]);
	out[d->file[KEY_AT]] = 0;
	return out;
}

bool doodle_empty(const doodle_t *d) { return d->strokes == 0; }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

bool doodle_pen(doodle_t *d, int tool, float x, float y, bool first, doodle_seg *seg)
{
	if (tool < 0 || tool >= DOODLE_TOOLS) tool = DOODLE_SOFT;
	if (first || !d->open) {
		d->open = 0;
		d->full = d->used + DOODLE_STROKE_HEAD > DOODLE_FILE_BYTES;
		if (d->full) return false;
		const int px = clampi((int)lroundf(x), 0, DOODLE_W - 1), py = clampi((int)lroundf(y), 0, DOODLE_H - 1);
		uint8_t *s = d->file + d->used;
		s[0] = (uint8_t)tool;
		put16(s + 1, 1);
		put16(s + 3, (unsigned)px);
		s[5] = (uint8_t)py;
		d->open = d->used;
		d->used += DOODLE_STROKE_HEAD;
		d->strokes++;
		d->lx = (int16_t)px, d->ly = (int16_t)py;
		d->sx = (float)px, d->sy = (float)py;
		d->changed = true;
		*seg = (doodle_seg){ px, py, px, py, tool };
		return true;
	}
	d->sx += (x - d->sx) * SMOOTH;
	d->sy += (y - d->sy) * SMOOTH;
	const int tx = clampi((int)lroundf(d->sx), 0, DOODLE_W - 1), ty = clampi((int)lroundf(d->sy), 0, DOODLE_H - 1);
	if (tx == d->lx && ty == d->ly) return false;
	uint8_t *s = d->file + d->open;
	const int from_x = d->lx, from_y = d->ly, mx = tx - from_x, my = ty - from_y;
	// a move longer than one stored step is split into equal steps along the same line, so the file draws the same
	// straight piece the stylus drew
	const int far = abs(mx) > abs(my) ? abs(mx) : abs(my), steps = (far + DOODLE_STEP_MAX - 1) / DOODLE_STEP_MAX;
	for (int k = 1; k <= steps; k++) {
		if (d->used + 2 > DOODLE_FILE_BYTES) { d->full = true; break; }
		const int nx = from_x + mx * k / steps, ny = from_y + my * k / steps;
		d->file[d->used] = (uint8_t)(int8_t)(nx - d->lx);
		d->file[d->used + 1] = (uint8_t)(int8_t)(ny - d->ly);
		d->used += 2;
		put16(s + 1, get16(s + 1) + 1);
		d->lx = (int16_t)nx, d->ly = (int16_t)ny;
	}
	if (d->lx == from_x && d->ly == from_y) return false;
	d->changed = true;
	*seg = (doodle_seg){ from_x, from_y, d->lx, d->ly, s[0] };
	return true;
}

void doodle_pen_up(doodle_t *d)
{
	if (d->open) seal(d);
	d->open = 0;
}

// Walks the strokes of a file image: calls each(stroke offset) and returns the offset after the last one, or 0 when
// the strokes do not fit the image exactly (or a point leaves the canvas).
static unsigned walk(const uint8_t *f, unsigned used, unsigned strokes, void (*each)(void *, const uint8_t *), void *ctx)
{
	unsigned at = strokes_at(f);
	for (unsigned i = 0; i < strokes; i++) {
		if (at + DOODLE_STROKE_HEAD > used) return 0;
		const uint8_t *s = f + at;
		const unsigned n = get16(s + 1);
		int x = (int)get16(s + 3), y = s[5];
		if (s[0] >= DOODLE_TOOLS || n == 0 || x >= DOODLE_W || y >= DOODLE_H) return 0;
		if (at + DOODLE_STROKE_HEAD + 2 * (n - 1) > used) return 0;
		for (unsigned k = 1; k < n; k++) {
			x += (int8_t)s[DOODLE_STROKE_HEAD + 2 * (k - 1)];
			y += (int8_t)s[DOODLE_STROKE_HEAD + 2 * (k - 1) + 1];
			if (x < 0 || y < 0 || x >= DOODLE_W || y >= DOODLE_H) return 0;
		}
		if (each) each(ctx, s);
		at += DOODLE_STROKE_HEAD + 2 * (n - 1);
	}
	return at;
}

static void last_of(void *ctx, const uint8_t *s) { *(const uint8_t **)ctx = s; }

bool doodle_undo(doodle_t *d)
{
	d->open = 0;
	if (!d->strokes) return false;
	const uint8_t *last = NULL;
	if (!walk(d->file, d->used, d->strokes, last_of, &last) || !last) return false;
	const unsigned at = (unsigned)(last - d->file);
	memset(d->file + at, 0, d->used - at);
	d->used = (uint16_t)at;
	d->strokes--;
	d->full = false;
	d->changed = true;
	seal(d);
	return true;
}

void doodle_clear(doodle_t *d)
{
	char key[DOODLE_KEY_MAX];
	const bool had = d->strokes > 0;
	doodle_init(d, doodle_key(d, key));
	d->changed = had;
}

bool doodle_head_ok(const void *head) { return !memcmp(head, MAGIC, 4); }

bool doodle_valid(const uint8_t *f, size_t size)
{
	if (size != DOODLE_FILE_BYTES || !doodle_head_ok(f)) return false;
	const unsigned used = get16(f + 8), strokes = get16(f + 10);
	if (f[KEY_AT] >= DOODLE_KEY_MAX || used < strokes_at(f) || used > DOODLE_FILE_BYTES) return false;
	if (crc32_of(f + 8, used - 8) != get32(f + 4)) return false;
	return walk(f, used, strokes, NULL, NULL) == used;
}

// ---------------------------------------------------------------- drawing mode's input
void doodle_editor_open(doodle_editor *e) { *e = (doodle_editor){ DOODLE_SOFT, false, false, false, false }; }

bool doodle_pencil_hit(int x, int y)
{
	return abs(x - (int)UI_DOODLE_PEN_CX) <= UI_DOODLE_PEN_HIT_X && abs(y - (int)UI_DOODLE_PEN_CY) <= UI_DOODLE_PEN_HIT_Y;
}

int doodle_tray_tab(int x)
{
	const int t = x * DOODLE_TABS / DOODLE_W;
	return t < 0 ? 0 : t >= DOODLE_TABS ? DOODLE_TABS - 1 : t;
}

int doodle_editor_step(doodle_editor *e, const doodle_keys *k, uint32_t down, uint32_t held, int x, int y, bool *first)
{
	e->lift = false;
	*first = false;
	if (!(held & k->touch)) {
		e->armed = true;
		e->resume = false;
		if (e->pen) { e->pen = false; e->lift = true; }
	}
	if ((down & (k->b | k->y | k->l | k->r)) && e->pen) { e->pen = false; e->lift = true; e->resume = true; }   // a button ends the stroke
	if (down & k->b) return DOODLE_DO_DONE;
	if (down & k->y) return DOODLE_DO_UNDO;
	if (down & (k->l | k->r)) {
		e->tool = (e->tool + (down & k->r ? 1 : DOODLE_TOOLS - 1)) % DOODLE_TOOLS;
		return DOODLE_DO_TOOL;
	}
	if (!e->armed) return DOODLE_DO_NOTHING;   // the tap that opened drawing is still down
	if ((down & k->touch) && y >= DOODLE_H) {    // the tray: one tap, never a stroke
		e->armed = false;
		const int tab = doodle_tray_tab(x);
		if (tab == DOODLE_TAB_DONE) return DOODLE_DO_DONE;
		if (tab == DOODLE_TAB_UNDO) return DOODLE_DO_UNDO;
		if (tab == DOODLE_TAB_ERASER && e->tool == DOODLE_ERASER) return DOODLE_DO_ERASE_PAGE;
		e->tool = tab;
		return DOODLE_DO_TOOL;
	}
	if ((held & k->touch) && (e->pen || e->resume || ((down & k->touch) && y < DOODLE_H))) {
		*first = !e->pen;
		e->pen = true;
		e->resume = false;
		return DOODLE_DO_DRAW;
	}
	return DOODLE_DO_NOTHING;
}

// ---------------------------------------------------------------- drawing it
static void touch(doodle_raster *r, int x, int y)
{
	if (x < r->x0) r->x0 = x;
	if (y < r->y0) r->y0 = y;
	if (x > r->x1) r->x1 = x;
	if (y > r->y1) r->y1 = y;
}

void doodle_stamp(doodle_raster *r, const doodle_seg *s)
{
	const float rad = doodle_tool_radius(s->tool), reach = rad + 1, outer = rad + .5f, outer2 = outer * outer;
	const float vx = s->x1 - s->x0, vy = s->y1 - s->y0, len2 = vx * vx + vy * vy, inv = len2 > 0 ? 1 / len2 : 0;
	const int y0 = clampi((int)floorf(fminf(s->y0, s->y1) - reach), 0, DOODLE_H - 1);
	const int y1 = clampi((int)ceilf(fmaxf(s->y0, s->y1) + reach), 0, DOODLE_H - 1);
	const bool level = fabsf(vy) < 1e-4f;
	const float inv_vy = level ? 0 : 1 / vy;
	for (int y = y0; y <= y1; y++) {
		// only the columns the brush can reach on this row: where the segment runs within reach of it
		float xa, xb;
		if (level) { xa = fminf(s->x0, s->x1); xb = fmaxf(s->x0, s->x1); }
		else {
			float ta = (y - reach - s->y0) * inv_vy, tb = (y + reach - s->y0) * inv_vy;
			ta = ta < 0 ? 0 : ta > 1 ? 1 : ta;
			tb = tb < 0 ? 0 : tb > 1 ? 1 : tb;
			xa = s->x0 + ta * vx, xb = s->x0 + tb * vx;
			if (xa > xb) { const float t = xa; xa = xb; xb = t; }
		}
		const int x0 = clampi((int)floorf(xa - reach), 0, DOODLE_W - 1), x1 = clampi((int)ceilf(xb + reach), 0, DOODLE_W - 1);
		for (int x = x0; x <= x1; x++) {
			r->visited++;
			float t = ((x - s->x0) * vx + (y - s->y0) * vy) * inv;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			const float ex = x - (s->x0 + t * vx), ey = y - (s->y0 + t * vy), d2 = ex * ex + ey * ey;
			if (d2 >= outer2) continue;   // outside the brush: no square root
			float a = outer - sqrtf(d2);
			if (a > 1) a = 1;
			const uint8_t old = r->get(r->ctx, x, y), v = (uint8_t)(a * 255 + .5f);
			uint8_t now = s->tool == DOODLE_ERASER ? (uint8_t)(old < 255 - v ? old : 255 - v) : (old > v ? old : v);
			if (now != old) { r->set(r->ctx, x, y, now); touch(r, x, y); }
		}
	}
}

typedef struct { doodle_raster *r; } render_ctx;
static void render_stroke(void *ctx, const uint8_t *s)
{
	doodle_raster *r = ((render_ctx *)ctx)->r;
	const unsigned n = get16(s + 1);
	float x = (float)get16(s + 3), y = s[5];
	doodle_seg seg = { x, y, x, y, s[0] };
	doodle_stamp(r, &seg);
	for (unsigned k = 1; k < n; k++) {
		seg.x0 = x, seg.y0 = y;
		x += (int8_t)s[DOODLE_STROKE_HEAD + 2 * (k - 1)];
		y += (int8_t)s[DOODLE_STROKE_HEAD + 2 * (k - 1) + 1];
		seg.x1 = x, seg.y1 = y;
		doodle_stamp(r, &seg);
	}
}

void doodle_render(doodle_raster *r, const doodle_t *d)
{
	render_ctx c = { r };
	walk(d->file, d->used, d->strokes, render_stroke, &c);
}

// ---------------------------------------------------------------- the SD card
#if defined(__3DS__) && !defined(BB_UI_FIXTURES)
static const char root[] = DOODLE_DEFAULT_ROOT;   // fixed on the console (no initialised data in the gaps)
void doodle_store_root(const char *dir) { (void)dir; }
bool doodle_store_ready(void) { return true; }
#else
// Host tests and the test-hook build: the folder is set from outside. The test-hook build starts with none (drawings
// off), so a console test session draws only where it said (its own fixture folder), never in the player's notebook.
#ifdef __3DS__
static char *root;                                 // on the heap: the test-hook builds have no static room to spare
#else
static char root_text[192] = DOODLE_DEFAULT_ROOT;
static char *root = root_text;
#endif
bool doodle_store_ready(void) { return root && root[0]; }
#endif
static uint32_t *index_hash;
static int index_n = -1;   // -1: not listed (or the listing failed)

#if !defined(__3DS__) || defined(BB_UI_FIXTURES)
void doodle_store_root(const char *dir)
{
#ifdef __3DS__
	free(root);
	root = dir && *dir ? strdup(dir) : NULL;
#else
	snprintf(root_text, sizeof(root_text), "%s", dir);
#endif
	doodle_index_free();
}
#endif

void doodle_index_free(void)
{
	doodle_release_block(index_hash);
	index_hash = NULL;
	index_n = -1;
}

static void path_of_hash(char *out, size_t size, uint32_t h) { snprintf(out, size, "%s/%08lx.bbd", root, (unsigned long)h); }
bool doodle_path(char *out, size_t size, const char *page)
{
	if (!doodle_store_ready()) return false;
	char key[DOODLE_KEY_MAX];
	path_of_hash(out, size, doodle_key_hash(doodle_key_norm(page, key)));
	return true;
}

static bool deep_ok(const void *data, size_t size) { return doodle_valid(data, size); }
static const safe_format_t format = {
	.size = DOODLE_FILE_BYTES,
	.head = DOODLE_HEAD,
	.valid = doodle_head_ok,
	.deep = deep_ok,
};

bool doodle_load(doodle_t *d, const char *page)
{
	char key[DOODLE_KEY_MAX];
	doodle_key_norm(page, key);
	doodle_init(d, key);
	char path[SAFE_PATH_CAP], have[DOODLE_KEY_MAX];
	if (!doodle_path(path, sizeof(path), key)) return false;
	safe_info_t info;
	uint8_t *f = safe_load(path, &format, 0, &info);
	if (!f) return false;
	bool ok = !info.weak && doodle_valid(f, DOODLE_FILE_BYTES);
	if (ok) {
		doodle_t *probe = d;   // the file's key must be this page's (two names can share a hash)
		memcpy(probe->file, f, DOODLE_FILE_BYTES);
		ok = !strcmp(doodle_key(probe, have), key);
		if (ok) {
			d->used = (uint16_t)get16(f + 8);
			d->strokes = (uint16_t)get16(f + 10);
		}
	}
	safe_release(f);
	if (!ok) doodle_init(d, key);
	return ok;
}

bool doodle_save(doodle_t *d)
{
	char path[SAFE_PATH_CAP], key[DOODLE_KEY_MAX];
	doodle_key(d, key);
	if (!doodle_path(path, sizeof(path), key)) return false;
	doodle_pen_up(d);
	bool ok;
	if (doodle_empty(d)) {
		safe_remove(path);
		ok = safe_name(path, NULL) == SAFE_NAME_ABSENT;
	} else {
		mkdir(root, 0777);
		seal(d);
		ok = safe_write(path, &format, d->file, false);
	}
	if (ok) {
		d->changed = false;
		doodle_index_note(key, !doodle_empty(d));
	}
	return ok;
}

// A page's drawing on the card: <8 hex>.bbd, or the crash-safe code's copies of it (.bbd.bak, .bbd.tmp: what a power
// cut during a save leaves; the next load recovers from them, so they count as the page's drawing).
static bool drawing_name(const char *name, uint32_t *h)
{
	uint32_t v = 0;
	for (int i = 0; i < 8; i++) {
		const char c = name[i];
		const int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
		if (d < 0) return false;
		v = v << 4 | (uint32_t)d;
	}
	if (strcmp(name + 8, ".bbd") && strcmp(name + 8, ".bbd.bak") && strcmp(name + 8, ".bbd.tmp")) return false;
	*h = v;
	return true;
}

static bool listed(const uint32_t *list, int n, uint32_t h)
{
	for (int i = 0; i < n; i++)
		if (list[i] == h) return true;
	return false;
}

void doodle_index_scan(void)
{
	doodle_index_free();
	if (!doodle_store_ready()) { index_n = 0; return; }
	DIR *dir = opendir(root);
	if (!dir) {
		if (errno == ENOENT) index_n = 0;   // no folder: no drawings
		return;
	}
	index_hash = doodle_alloc(DOODLE_INDEX_MAX * sizeof(*index_hash));
	int n = 0;
	bool whole = index_hash != NULL;
	for (struct dirent *e; whole && (e = readdir(dir)); ) {
		uint32_t h;
		if (!drawing_name(e->d_name, &h) || listed(index_hash, n, h)) continue;
		if (n == DOODLE_INDEX_MAX) { whole = false; break; }
		index_hash[n++] = h;
	}
	closedir(dir);
	if (whole) index_n = n;
	if (!whole || !n) { doodle_release_block(index_hash); index_hash = NULL; }   // an empty listing keeps no memory
}

static int index_find(uint32_t h)
{
	for (int i = 0; i < index_n; i++)
		if (index_hash[i] == h) return i;
	return -1;
}

bool doodle_index_maybe(const char *page)
{
	char key[DOODLE_KEY_MAX];
	return index_n < 0 || index_find(doodle_key_hash(doodle_key_norm(page, key))) >= 0;
}
int doodle_index_count(void) { return index_n; }

void doodle_index_note(const char *page, bool present)
{
	if (index_n < 0) return;
	char key[DOODLE_KEY_MAX];
	const uint32_t h = doodle_key_hash(doodle_key_norm(page, key));
	const int at = index_find(h);
	if (present && at < 0) {
		if (!index_hash && !(index_hash = doodle_alloc(DOODLE_INDEX_MAX * sizeof(*index_hash)))) { index_n = -1; return; }
		if (index_n == DOODLE_INDEX_MAX) { doodle_release_block(index_hash); index_hash = NULL; index_n = -1; return; }
		index_hash[index_n++] = h;
	} else if (!present && at >= 0) {
		index_hash[at] = index_hash[--index_n];
		if (!index_n) { doodle_release_block(index_hash); index_hash = NULL; }   // nothing listed: no memory held
	}
}

int doodle_clear_all(void)
{
	if (!doodle_store_ready()) return 0;
	int removed = 0;
	DIR *dir = opendir(root);
	if (dir) {
		char path[SAFE_PATH_CAP];
		uint32_t h;
		// names first, then the removals: a folder is not changed while it is being listed
		uint32_t *names = doodle_alloc(DOODLE_INDEX_MAX * sizeof(*names));
		int n = 0;
		for (struct dirent *e; names && n < DOODLE_INDEX_MAX && (e = readdir(dir)); )
			if (drawing_name(e->d_name, &h) && !listed(names, n, h)) names[n++] = h;
		closedir(dir);
		for (int i = 0; i < n; i++) {
			path_of_hash(path, sizeof(path), names[i]);
			safe_remove(path);
			if (safe_name(path, NULL) == SAFE_NAME_ABSENT) removed++;
		}
		doodle_release_block(names);
	}
	doodle_index_scan();
	return removed;
}

bool doodle_memory_ok(uint32_t heap_largest, uint32_t linear_free)
{
	return heap_largest >= HEAP_KEEP + sizeof(doodle_t) && linear_free >= LINEAR_KEEP + LINEAR_NEED;
}
