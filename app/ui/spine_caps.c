/* The capitals a PlayStation spine prints its title in (North American cases: condensed bold gothic capitals).
 * tools/art/spine_caps.py rasterizes them from Libre Franklin at the few sizes a spine uses, hinted to the texel grid,
 * as 4-bit coverage into assets/romfs/font/spine_caps.cov with metrics in spine_caps_font.h (menu code's gap). The
 * first spine that needs them (while the Room scene is live) unpacks the coverage file into one small texture (linear
 * memory, LA4: white, the coverage as alpha, sampled nearest); shelf_scene_release() deletes it with the shelf's other
 * textures, so nothing of it is alive during a game. Glyphs are drawn one texel to one atlas texel, on whole texels,
 * blended: coverage times the ink over the spine. */
#include "shelf_scene_internal.h"
#include "spine_caps.h"
#include "shelf_frame.h"

BB_MENU_OBJECT;

#include "spine_caps_font.h"
#include "spine_caps_layout.h"

#ifndef SPINE_CAPS_FILE
#define SPINE_CAPS_FILE "romfs:/font/spine_caps.cov"
#endif
static const char caps_file[] BB_MENU_TEXT_CONST = SPINE_CAPS_FILE;
static C3D_Tex caps_tex BB_LATE_BSS;
static bool caps_failed BB_LATE_BSS;   // the table could not be read or the texture not made: not tried again per spine until the shelf is released

// a title in capitals as the face prints it (é -> É); false when a character has no glyph
static bool caps_of(const char *title, char *out, size_t cap)
{
	size_t n = 0;
	for (const unsigned char *s = (const unsigned char *)title; *s; ) {
		if (n + 3 > cap) return false;
		if (*s == ' ') { out[n++] = ' '; s++; continue; }
		if (s[0] == 0xc3 && (s[1] == 0xa9 || s[1] == 0x89)) { out[n++] = (char)0xc3; out[n++] = (char)0x89; s += 2; continue; }
		unsigned char c = *s >= 'a' && *s <= 'z' ? (unsigned char)(*s - 32) : *s;
		int bytes;
		unsigned char one[2] = { c, 0 };
		if (spine_caps_glyph(one, &bytes) < 0) return false;
		out[n++] = (char)c;
		s++;
	}
	out[n] = 0;
	return n > 0;
}

// a text's width in texels at a size (spine_caps_layout.h)
static float measure(void *unused, const char *text, int size)
{
	(void)unused;
	return (float)spine_caps_set(&spine_caps_size_table[size], text, NULL, NULL);
}

// one letter's quad: its ink from x (texels along the line, narrowed by k), the size's rows across
typedef struct { const spine_caps_size *z; float k, top; u32 c[4]; } caps_draw;
static void place(void *ctx, int g, int x)
{
	const caps_draw *d = ctx;
	const spine_caps_cell *e = &d->z->cell[g];
	const float tw = SPINE_CAPS_TEX_W, th = SPINE_CAPS_TEX_H;
	float x0 = roundf(x * d->k) * K, x1 = x0 + e->w * d->k * K, y1 = d->top + d->z->h * K;
	const float p[4][2] = { { x0, d->top }, { x1, d->top }, { x1, y1 }, { x0, y1 } };
	const float u0 = e->x / tw, u1 = (e->x + e->w) / tw, v0 = 1 - e->y / th, v1 = 1 - (e->y + d->z->h) / th;
	const float uv[4][2] = { { u0, v0 }, { u1, v0 }, { u1, v1 }, { u0, v1 } };
	shelf_scene_tquad(&caps_tex, p, uv, d->c);
}

// LA4 texel (x, y) in 8x8 tiles, y from the top (the texture's v = 1)
static unsigned tiled(unsigned x, unsigned y)
{
	return (y & ~7u) * SPINE_CAPS_TEX_W + (x & ~7u) * 8 + (x & 1) + ((y & 1) << 1) + ((x & 2) << 1) + ((y & 2) << 2) + ((x & 4) << 2) + ((y & 4) << 3);
}

static bool caps_make(void)
{
	if (!shelf_scene_live()) return false;
	if (caps_tex.data) return true;
	if (caps_failed) return false;
	FILE *f = fopen(caps_file, "rb");
	unsigned char *raw = f ? malloc(SPINE_CAPS_COVER_LEN) : NULL;
	bool ok = raw && fread(raw, 1, SPINE_CAPS_COVER_LEN, f) == SPINE_CAPS_COVER_LEN;
	if (f) fclose(f);
	if (!ok || !C3D_TexInit(&caps_tex, SPINE_CAPS_TEX_W, SPINE_CAPS_TEX_H, GPU_LA4)) {
		free(raw);
		caps_failed = true;
		return false;
	}
	unsigned char *t = caps_tex.data;
	memset(t, 0, caps_tex.size);
	unsigned at = 0;
	for (int s = 0; s < SPINE_CAPS_SIZES; s++) {
		const spine_caps_size *z = &spine_caps_size_table[s];
		for (int g = 0; g < SPINE_CAPS_CHARS; g++)
			for (int y = 0; y < z->h; y++)
				for (int x = 0; x < z->cell[g].w; x++, at++) {
					unsigned a = raw[at >> 1] >> ((at & 1) * 4) & 15;
					if (a) t[tiled(z->cell[g].x + x, z->cell[g].y + y)] = (unsigned char)(0xf0 | a);   // luminance 15, alpha a
				}
	}
	free(raw);
	C3D_TexSetFilter(&caps_tex, GPU_NEAREST, GPU_NEAREST);
	C3D_TexSetWrap(&caps_tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)caps_tex.data, caps_tex.size);
	return true;
}

void spine_caps_release(void)
{
	if (caps_tex.data) C3D_TexDelete(&caps_tex);
	memset(&caps_tex, 0, sizeof(caps_tex));
	caps_failed = false;
}

bool spine_caps_title(const char *title, float cx, float mid, float y0, float len, u32 ink)
{
	if (!shelf_scene_live() || !title || !*title) return false;
	char caps[BB_TITLE_LEN];
	shelf_frame_set set;
	if (!caps_of(title, caps, sizeof(caps)) || !caps_make()) return false;
	if (!shelf_frame_jewel_steps_set(caps, mid / K, y0 / K, len / K, SPINE_CAPS_SIZES, measure, NULL, &set)) return false;
	const shelf_frame_line *l = &set.line[0];
	const spine_caps_size *z = &spine_caps_size_table[(int)l->px];
	caps_draw d = { z, l->squeeze, -(float)(SPINE_CAPS_ABOVE + z->cap / 2) * K, { ink, ink, ink, ink } };
	// coverage times the ink over the spine: blending on for the letters, whatever the bake left set
	C2D_Flush();
	C3D_AlphaTest(false, GPU_ALWAYS, 0);
	C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA);
	// down the spine, letter tops toward the front cover; the capitals centred across it, all on whole texels
	C2D_ViewSave(&shelf_scene_view_saved);
	C2D_ViewTranslate(floorf(cx) * K, roundf(l->start) * K);
	C2D_ViewRotate(PI / 2);
	spine_caps_set(z, l->text, place, &d);
	C2D_ViewRestore(&shelf_scene_view_saved);
	C2D_Flush();
	return true;
}
