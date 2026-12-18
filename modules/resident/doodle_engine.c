/* Pure drawing stroke/raster/editor/CRC engine for notebook doodles (modules/resident/doodle_engine.c).
 * Compiled into boot-loaded resident.bbm on 3DS and included directly by app/ui/doodle_model.c on host.
 * Zero filesystem I/O, zero GPU, zero statics; menu/doodle callers only. GPL-2.0-or-later. */
#include "doodle.h"
#include "ui_style.h"
#ifdef BB_RESIDENT_MODULE_BUILD
#ifdef __arm__
#include "mod_libc.h"
#else
#include <math.h>
#include <stdlib.h>
#include <string.h>
#endif
#define DM_PUB(fn) mod_##fn
#else
#include <math.h>
#include <stdlib.h>
#include <string.h>
#define DM_PUB(fn) fn
#endif

#define DM_KEY_AT DOODLE_HEAD
#define DM_MAGIC "BBD1"
#define DM_SMOOTH .5f

static const float dm_radius[DOODLE_TOOLS] = { 1.5f, .8f, 5.0f };

static unsigned dm_get16(const uint8_t *p) { return p[0] | (unsigned)p[1] << 8; }
static void dm_put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static uint32_t dm_get32(const uint8_t *p) { return dm_get16(p) | (uint32_t)dm_get16(p + 2) << 16; }
static void dm_put32(uint8_t *p, uint32_t v) { dm_put16(p, v & 0xffff); dm_put16(p + 2, v >> 16); }

static const uint32_t dm_crc_nibble[16] = {
	0x00000000, 0x1db71064, 0x3b6e20c8, 0x26d930ac, 0x76dc4190, 0x6b6b51f4, 0x4db26158, 0x5005713c,
	0xedb88320, 0xf00f9344, 0xd6d6a3e8, 0xcb61b38c, 0x9b64c2b0, 0x86d3d2d4, 0xa00ae278, 0xbdbdf21c,
};

static uint32_t dm_crc32_of(const uint8_t *p, size_t n)
{
	uint32_t c = UINT32_MAX;
	while (n--) {
		c ^= *p++;
		c = (c >> 4) ^ dm_crc_nibble[c & 15];
		c = (c >> 4) ^ dm_crc_nibble[c & 15];
	}
	return ~c;
}

static uint32_t dm_key_hash_fn(const char *key)
{
	uint32_t h = UINT32_C(2166136261);
	for (; *key; key++) h = (h ^ (uint8_t)*key) * UINT32_C(16777619);
	return h;
}

const char *DM_PUB(doodle_key_norm)(const char *key, char out[DOODLE_KEY_MAX])
{
	const size_t n = strlen(key);
	if (n < DOODLE_KEY_MAX) { memcpy(out, key, n + 1); return out; }
	const size_t head = DOODLE_KEY_MAX - 10;
	memcpy(out, key, head);
	out[head] = '#';
	uint32_t h = dm_key_hash_fn(key);
	static const char hex[] = "0123456789abcdef";
	for (int i = 7; i >= 0; i--) {
		out[head + 1 + i] = hex[h & 0xfu];
		h >>= 4;
	}
	out[head + 9] = '\0';
	return out;
}

static unsigned dm_strokes_at(const uint8_t *f) { return DM_KEY_AT + 1 + f[DM_KEY_AT]; }

void DM_PUB(doodle_seal)(doodle_t *d)
{
	dm_put16(d->file + 8, d->used);
	dm_put16(d->file + 10, d->strokes);
	dm_put32(d->file + 4, dm_crc32_of(d->file + 8, d->used - 8));
}

void DM_PUB(doodle_init)(doodle_t *d, const char *page)
{
	char key[DOODLE_KEY_MAX];
	DM_PUB(doodle_key_norm)(page, key);
	const size_t n = strlen(key);
	memset(d, 0, sizeof(*d));
	memcpy(d->file, DM_MAGIC, 4);
	d->file[DM_KEY_AT] = (uint8_t)n;
	memcpy(d->file + DM_KEY_AT + 1, key, n);
	d->used = (uint16_t)dm_strokes_at(d->file);
	DM_PUB(doodle_seal)(d);
}

static int dm_clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

bool DM_PUB(doodle_pen)(doodle_t *d, int tool, float x, float y, bool first, doodle_seg *seg)
{
	if (tool < 0 || tool >= DOODLE_TOOLS) tool = DOODLE_SOFT;
	if (first || !d->open) {
		d->open = 0;
		d->full = d->used + DOODLE_STROKE_HEAD > DOODLE_FILE_BYTES;
		if (d->full) return false;
		const int px = dm_clampi((int)lroundf(x), 0, DOODLE_W - 1), py = dm_clampi((int)lroundf(y), 0, DOODLE_H - 1);
		uint8_t *s = d->file + d->used;
		s[0] = (uint8_t)tool;
		dm_put16(s + 1, 1);
		dm_put16(s + 3, (unsigned)px);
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
	d->sx += (x - d->sx) * DM_SMOOTH;
	d->sy += (y - d->sy) * DM_SMOOTH;
	const int tx = dm_clampi((int)lroundf(d->sx), 0, DOODLE_W - 1), ty = dm_clampi((int)lroundf(d->sy), 0, DOODLE_H - 1);
	if (tx == d->lx && ty == d->ly) return false;
	uint8_t *s = d->file + d->open;
	const int from_x = d->lx, from_y = d->ly, mx = tx - from_x, my = ty - from_y;
	const int far = abs(mx) > abs(my) ? abs(mx) : abs(my), steps = (far + DOODLE_STEP_MAX - 1) / DOODLE_STEP_MAX;
	for (int k = 1; k <= steps; k++) {
		if (d->used + 2 > DOODLE_FILE_BYTES) { d->full = true; break; }
		const int nx = from_x + mx * k / steps, ny = from_y + my * k / steps;
		d->file[d->used] = (uint8_t)(int8_t)(nx - d->lx);
		d->file[d->used + 1] = (uint8_t)(int8_t)(ny - d->ly);
		d->used += 2;
		dm_put16(s + 1, dm_get16(s + 1) + 1);
		d->lx = (int16_t)nx, d->ly = (int16_t)ny;
	}
	if (d->lx == from_x && d->ly == from_y) return false;
	d->changed = true;
	*seg = (doodle_seg){ from_x, from_y, d->lx, d->ly, s[0] };
	return true;
}

void DM_PUB(doodle_pen_up)(doodle_t *d)
{
	if (d->open) DM_PUB(doodle_seal)(d);
	d->open = 0;
}

static unsigned dm_walk(const uint8_t *f, unsigned used, unsigned strokes, void (*each)(void *, const uint8_t *), void *ctx)
{
	unsigned at = dm_strokes_at(f);
	for (unsigned i = 0; i < strokes; i++) {
		if (at + DOODLE_STROKE_HEAD > used) return 0;
		const uint8_t *s = f + at;
		const unsigned n = dm_get16(s + 1);
		int x = (int)dm_get16(s + 3), y = s[5];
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

static void dm_last_of(void *ctx, const uint8_t *s) { *(const uint8_t **)ctx = s; }

bool DM_PUB(doodle_undo)(doodle_t *d)
{
	d->open = 0;
	if (!d->strokes) return false;
	const uint8_t *last = NULL;
	if (!dm_walk(d->file, d->used, d->strokes, dm_last_of, &last) || !last) return false;
	const unsigned at = (unsigned)(last - d->file);
	memset(d->file + at, 0, d->used - at);
	d->used = (uint16_t)at;
	d->strokes--;
	d->full = false;
	d->changed = true;
	DM_PUB(doodle_seal)(d);
	return true;
}

void DM_PUB(doodle_clear)(doodle_t *d)
{
	char key[DOODLE_KEY_MAX];
	const bool had = d->strokes > 0, loaded = d->loaded, blocked = d->blocked;
	memcpy(key, d->file + DM_KEY_AT + 1, d->file[DM_KEY_AT]);
	key[d->file[DM_KEY_AT]] = 0;
	DM_PUB(doodle_init)(d, key);
	d->loaded = loaded;
	d->blocked = blocked;
	d->changed = had;
}

bool DM_PUB(doodle_valid)(const uint8_t *f, size_t size)
{
	if (size != DOODLE_FILE_BYTES || memcmp(f, DM_MAGIC, 4) != 0) return false;
	const unsigned used = dm_get16(f + 8), strokes = dm_get16(f + 10);
	if (f[DM_KEY_AT] >= DOODLE_KEY_MAX || used < dm_strokes_at(f) || used > DOODLE_FILE_BYTES) return false;
	if (dm_crc32_of(f + 8, used - 8) != dm_get32(f + 4)) return false;
	return dm_walk(f, used, strokes, NULL, NULL) == used;
}

static int dm_tray_tab(int x)
{
	const int t = x * DOODLE_TABS / DOODLE_W;
	return t < 0 ? 0 : t >= DOODLE_TABS ? DOODLE_TABS - 1 : t;
}

int DM_PUB(doodle_editor_step)(doodle_editor *e, const doodle_keys *k, uint32_t down, uint32_t held, int x, int y, bool *first)
{
	e->lift = false;
	*first = false;
	if (!(held & k->touch)) {
		e->armed = true;
		e->resume = false;
		if (e->pen) { e->pen = false; e->lift = true; }
	}
	if ((down & (k->b | k->y | k->x | k->l | k->r)) && e->pen) { e->pen = false; e->lift = true; e->resume = true; }
	if (down & k->b) return DOODLE_DO_DONE;
	if (down & k->y) return DOODLE_DO_UNDO;
	if (down & k->x) return DOODLE_DO_ERASE_PAGE;
	if (down & (k->l | k->r)) {
		e->tool = (e->tool + (down & k->r ? 1 : DOODLE_TOOLS - 1)) % DOODLE_TOOLS;
		return DOODLE_DO_TOOL;
	}
	if (!e->armed) return DOODLE_DO_NOTHING;
	if ((down & k->touch) && y >= DOODLE_H) {
		e->armed = false;
		const int tab = dm_tray_tab(x);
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

static void dm_touch(doodle_raster *r, int x, int y)
{
	if (x < r->x0) r->x0 = x;
	if (y < r->y0) r->y0 = y;
	if (x > r->x1) r->x1 = x;
	if (y > r->y1) r->y1 = y;
}

void DM_PUB(doodle_stamp)(doodle_raster *r, const doodle_seg *s)
{
	const float rad = dm_radius[s->tool >= 0 && s->tool < DOODLE_TOOLS ? s->tool : 0];
	const float reach = rad + 1, outer = rad + .5f, outer2 = outer * outer;
	const float vx = s->x1 - s->x0, vy = s->y1 - s->y0, len2 = vx * vx + vy * vy, inv = len2 > 0 ? 1 / len2 : 0;
	const int y0 = dm_clampi((int)floorf(fminf(s->y0, s->y1) - reach), 0, DOODLE_H - 1);
	const int y1 = dm_clampi((int)ceilf(fmaxf(s->y0, s->y1) + reach), 0, DOODLE_H - 1);
	const bool level = fabsf(vy) < 1e-4f;
	const float inv_vy = level ? 0 : 1 / vy;
	for (int y = y0; y <= y1; y++) {
		float xa, xb;
		if (level) { xa = fminf(s->x0, s->x1); xb = fmaxf(s->x0, s->x1); }
		else {
			float ta = (y - reach - s->y0) * inv_vy, tb = (y + reach - s->y0) * inv_vy;
			ta = ta < 0 ? 0 : ta > 1 ? 1 : ta;
			tb = tb < 0 ? 0 : tb > 1 ? 1 : tb;
			xa = s->x0 + ta * vx, xb = s->x0 + tb * vx;
			if (xa > xb) { const float t = xa; xa = xb; xb = t; }
		}
		const int x0 = dm_clampi((int)floorf(xa - reach), 0, DOODLE_W - 1), x1 = dm_clampi((int)ceilf(xb + reach), 0, DOODLE_W - 1);
		for (int x = x0; x <= x1; x++) {
			r->visited++;
			float t = ((x - s->x0) * vx + (y - s->y0) * vy) * inv;
			t = t < 0 ? 0 : t > 1 ? 1 : t;
			const float ex = x - (s->x0 + t * vx), ey = y - (s->y0 + t * vy), d2 = ex * ex + ey * ey;
			if (d2 >= outer2) continue;
			float a = outer - sqrtf(d2);
			if (a > 1) a = 1;
			const uint8_t old = r->get(r->ctx, x, y), v = (uint8_t)(a * 255 + .5f);
			uint8_t now = s->tool == DOODLE_ERASER ? (uint8_t)(old < 255 - v ? old : 255 - v) : (old > v ? old : v);
			if (now != old) { r->set(r->ctx, x, y, now); dm_touch(r, x, y); }
		}
	}
}

typedef struct { doodle_raster *r; } dm_render_ctx;
static void dm_render_stroke(void *ctx, const uint8_t *s)
{
	doodle_raster *r = ((dm_render_ctx *)ctx)->r;
	const unsigned n = dm_get16(s + 1);
	float x = (float)dm_get16(s + 3), y = s[5];
	doodle_seg seg = { x, y, x, y, s[0] };
	DM_PUB(doodle_stamp)(r, &seg);
	for (unsigned k = 1; k < n; k++) {
		seg.x0 = x, seg.y0 = y;
		x += (int8_t)s[DOODLE_STROKE_HEAD + 2 * (k - 1)];
		y += (int8_t)s[DOODLE_STROKE_HEAD + 2 * (k - 1) + 1];
		seg.x1 = x, seg.y1 = y;
		DM_PUB(doodle_stamp)(r, &seg);
	}
}

void DM_PUB(doodle_render)(doodle_raster *r, const doodle_t *d)
{
	dm_render_ctx c = { r };
	dm_walk(d->file, d->used, d->strokes, dm_render_stroke, &c);
}
