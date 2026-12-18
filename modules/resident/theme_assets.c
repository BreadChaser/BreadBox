/* Theme runtime asset manager: validates PNG/WAV headers, enforces the 1.0 MiB
 * linear RAM cap, packs custom icons into one 256x128 RGBA4444 atlas, selects
 * the active console sketch via CFGU_GetSystemModel(), and releases top-screen
 * art + menu sounds during gameplay while keeping bottom chrome resident. */
#include "theme_assets.h"
#include "theme_assets_io.h"
#include "cold_code.h"
#include "customize_ids.h"
#include <stdio.h>
#include <string.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#ifdef __arm__
#include "mod_libc.h"
#endif

extern bool mod_theme_pack_has_asset(const bb_theme_pack *pack, bb_theme_asset_kind kind);
extern bool mod_theme_pack_asset_path(const bb_theme_pack *pack, bb_theme_asset_kind kind, char *out, size_t cap);
extern bool mod_theme_pack_icon_path(const bb_theme_pack *pack, const char *icon_name, char *out, size_t cap);
extern bool mod_theme_pack_sketch_path(const bb_theme_pack *pack, const char *model_name, char *out, size_t cap);
extern bool mod_theme_pack_sound_path(const bb_theme_pack *pack, bb_theme_sfx_kind kind, char *out, size_t cap);
extern bool mod_theme_pack_font_path(const bb_theme_pack *pack, char *out, size_t cap);
extern bool mod_theme_pack_poster_path(const bb_theme_pack *pack, char *out, size_t cap);
extern const bb_theme_pack *mod_theme_pack_active(void);
extern bool mod_theme_pack_sd_font_path(const char *name, char *out, size_t cap);
extern bool mod_theme_pack_sd_icon_path(const char *pack, const char *icon_name, char *out, size_t cap);
extern uint32_t mod_theme_pack_sd_generation(void);

#define theme_pack_has_asset     mod_theme_pack_has_asset
#define theme_pack_asset_path    mod_theme_pack_asset_path
#define theme_pack_icon_path     mod_theme_pack_icon_path
#define theme_pack_sketch_path   mod_theme_pack_sketch_path
#define theme_pack_sound_path    mod_theme_pack_sound_path
#define theme_pack_font_path     mod_theme_pack_font_path
#define theme_pack_poster_path   mod_theme_pack_poster_path
#define theme_pack_active        mod_theme_pack_active
#define theme_pack_sd_font_path  mod_theme_pack_sd_font_path
#define theme_pack_sd_icon_path  mod_theme_pack_sd_icon_path
#define theme_pack_sd_generation mod_theme_pack_sd_generation

static const bb_theme_assets_io *ta_io;

void mod_theme_assets_bind(const bb_theme_assets_io *io)
{
	ta_io = (io && io->fopen && io->fread && io->fseek && io->ftell && io->fclose &&
	         io->malloc && io->free) ? io : NULL;
}

static void *ta_calloc(size_t n, size_t sz)
{
	if (!ta_io || !n || !sz || n > (size_t)-1 / sz) return NULL;
	size_t bytes = n * sz;
	void *p = ta_io->malloc(bytes);
	if (p) memset(p, 0, bytes);
	return p;
}

#define ta_fopen(p, m)        (ta_io ? ta_io->fopen((p), (m)) : NULL)
#define ta_fread(b, s, n, f)  (ta_io ? ta_io->fread((b), (s), (n), (f)) : (size_t)0)
#define ta_fseek(f, o, w)     (ta_io ? ta_io->fseek((f), (o), (w)) : -1)
#define ta_ftell(f)           (ta_io ? ta_io->ftell(f) : -1L)
#define ta_fclose(f)          do { if (ta_io) ta_io->fclose(f); } while (0)
#define ta_malloc(n)          (ta_io ? ta_io->malloc(n) : NULL)
static __attribute__((noinline)) void ta_free(void *p) { if (ta_io && p) ta_io->free(p); }
#define ta_linear_alloc(n)    ((ta_io && ta_io->linear_alloc) ? ta_io->linear_alloc(n) : ta_malloc(n))
#define ta_linear_free(p)     do { if (ta_io && (p)) { if (ta_io->linear_free) ta_io->linear_free(p); else ta_io->free(p); } } while (0)
#define ta_gpu_right()        ((!ta_io || !ta_io->gsp_has_gpu_right) ? true : ta_io->gsp_has_gpu_right())
#define ta_gpu_idle()         do { if (ta_io && ta_io->video_gpu_idle) ta_io->video_gpu_idle(); } while (0)
#define ta_flush_cache(p, n)  do { if (ta_io && ta_io->flush_data_cache) ta_io->flush_data_cache((p), (n)); } while (0)
#define ta_store_cache(p, n)  do { if (ta_io && ta_io->store_data_cache) ta_io->store_data_cache((p), (n)); } while (0)
#define ta_has_gpu_upload()   (ta_io && ta_io->decode_png_rgba && ta_io->tex_create && ta_io->tex_destroy)
#define ta_button_style_pref() ((ta_io && ta_io->button_style) ? ta_io->button_style() : -1)
#define ta_ui_font_raw()       ((ta_io && ta_io->ui_font_id) ? ta_io->ui_font_id() : NULL)
#define ta_icon_pack_raw()     ((ta_io && ta_io->icon_pack_id) ? ta_io->icon_pack_id() : NULL)
#define ta_paper_pref()        ((ta_io && ta_io->paper_style) ? ta_io->paper_style() : -1)

static void assets_log(const char *msg, const char *path)
{
	if (ta_io && ta_io->log_msg) ta_io->log_msg(msg, path);
}

#define theme_assets_model_name          mod_theme_assets_model_name
#define theme_assets_detect_model        mod_theme_assets_detect_model
#define theme_assets_next_pow2           mod_theme_assets_next_pow2
#define theme_assets_tex_linear_bytes    mod_theme_assets_tex_linear_bytes
#define theme_assets_png_probe           mod_theme_assets_png_probe
#define theme_assets_font_probe          mod_theme_assets_font_probe
#define theme_assets_wav_parse           mod_theme_assets_wav_parse
#define theme_assets_budget_total        mod_theme_assets_budget_total
#define theme_assets_budget_ingame       mod_theme_assets_budget_ingame
#define theme_assets_budget_try_add      mod_theme_assets_budget_try_add
#define theme_assets_budget_release      mod_theme_assets_budget_release
#define theme_assets_budget_release_top  mod_theme_assets_budget_release_top
#define theme_assets_icon_slot_by_name   mod_theme_assets_icon_slot_by_name
#define theme_assets_icon_name           mod_theme_assets_icon_name
#define theme_assets_load                mod_theme_assets_load
#define theme_assets_sync_active         mod_theme_assets_sync_active
#define theme_assets_notify_theme_change mod_theme_assets_notify_theme_change
#define theme_assets_load_count          mod_theme_assets_load_count
#define theme_assets_release_top         mod_theme_assets_release_top
#define theme_assets_restore_top         mod_theme_assets_restore_top
#define theme_assets_load_preview        mod_theme_assets_load_preview
#define theme_assets_release_preview     mod_theme_assets_release_preview
#define theme_assets_shutdown            mod_theme_assets_shutdown
#define theme_assets_budget              mod_theme_assets_budget
#define theme_assets_has_tex             mod_theme_assets_has_tex
#define theme_assets_has_icon            mod_theme_assets_has_icon
#define theme_assets_has_body_font       mod_theme_assets_has_body_font
#define theme_assets_body_font_is_custom mod_theme_assets_body_font_is_custom
#define theme_assets_font_gen            mod_theme_assets_font_gen
#define theme_assets_sound_get           mod_theme_assets_sound_get
#define theme_assets_image_raw           mod_theme_assets_image
#define theme_assets_icon_image_raw      mod_theme_assets_icon_image
#define theme_assets_body_font_raw       mod_theme_assets_body_font
#else
#include <stdlib.h>

extern void log_printf(const char *fmt, ...) __attribute__((weak));
extern int config_button_style(void) __attribute__((weak));
extern const char *config_ui_font_id(void) __attribute__((weak));
extern const char *config_icon_pack_id(void) __attribute__((weak));
extern int config_paper_style(void) __attribute__((weak));

static void assets_log(const char *msg, const char *path)
{
	if (!log_printf) return;
	if (path) log_printf("theme_assets: %s (%s)\n", msg, path);
	else log_printf("theme_assets: %s\n", msg);
}

#define ta_fopen            fopen
#define ta_fread            fread
#define ta_fseek            fseek
#define ta_ftell            ftell
#define ta_fclose           fclose
#define ta_malloc           malloc
#define ta_calloc           calloc
#define ta_free             free
#define ta_linear_alloc     malloc
#define ta_linear_free      free
#define ta_gpu_right()      true
#define ta_gpu_idle()       ((void)0)
#define ta_flush_cache(p,n) ((void)0)
#define ta_store_cache(p,n) ((void)0)
#define ta_has_gpu_upload() false
#define ta_button_style_pref() (config_button_style ? config_button_style() : -1)
#define ta_ui_font_raw()       (config_ui_font_id ? config_ui_font_id() : NULL)
#define ta_icon_pack_raw()     (config_icon_pack_id ? config_icon_pack_id() : NULL)
#define ta_paper_pref()        (config_paper_style ? config_paper_style() : -1)
#endif

/* Customize > Font / Icons: the saved id, "" for Theme. */
static const char *ta_font_id(void) { const char *s = ta_ui_font_raw(); return s ? s : ""; }
static const char *ta_icon_pack_id(void) { const char *s = ta_icon_pack_raw(); return s ? s : ""; }

static bb_theme_button_style ta_effective_button_style(const bb_theme_pack *pack)
{
	int pref = ta_button_style_pref();
	if (pref == 0) return BB_THEME_BTN_SKETCH;
	if (pref == 1) return BB_THEME_BTN_CLEAN;
	return pack ? pack->bottom.button_style : BB_THEME_BTN_SKETCH;
}

static const char *const icon_names[BB_THEME_CAP_ICON_MAX_COUNT] = {
	"open", "play", "back", "resume", "pause", "notes", "ff", "rewind",
	"fav", "sort", "share", "scan", "quit", "settings", "options", "save",
	"load", "cheats", "slots", "import", "copy", "rename", "trash", "pencil",
	"eraser", "undo", "change", "reset", "check", "cross", "continue", "info"
};

static const char *builtin_sketch_icon_file(const char *name)
{
	if (!name) return NULL;
	if (!strcmp(name, "continue") || !strcmp(name, "resume")) return "play";
	if (!strcmp(name, "options")) return "settings";
	if (!strcmp(name, "save") || !strcmp(name, "copy")) return "slots";
	if (!strcmp(name, "rename")) return "change";
	if (!strcmp(name, "pencil")) return "notes";
	if (!strcmp(name, "undo") || !strcmp(name, "scan")) return "reset";
	if (!strcmp(name, "cheats")) return "fav";
	return name;
}

const char *theme_assets_model_name(int cfg_model)
{
	switch (cfg_model) {
	case BB_CONSOLE_MODEL_NEW3DS:
	case BB_CONSOLE_MODEL_NEW3DS_XL:
	case BB_CONSOLE_MODEL_NEW2DS_XL:
		return "new3ds";
	case BB_CONSOLE_MODEL_OLD2DS:
		return "old2ds";
	case BB_CONSOLE_MODEL_OLD3DS:
	case BB_CONSOLE_MODEL_OLD3DS_XL:
	default:
		return "old3ds";
	}
}

const char *theme_assets_detect_model(void)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	if (ta_io && ta_io->detect_model) return ta_io->detect_model();
#endif
	return "new3ds";
}

unsigned theme_assets_next_pow2(unsigned v)
{
	unsigned p = 8;
	while (p < v && p < 512) p <<= 1;
	return p;
}

uint32_t theme_assets_tex_linear_bytes(int w, int h, unsigned bpp)
{
	if (w <= 0 || h <= 0 || bpp == 0) return 0;
	unsigned tw = theme_assets_next_pow2((unsigned)w);
	unsigned th = theme_assets_next_pow2((unsigned)h);
	return (uint32_t)tw * (uint32_t)th * bpp;
}

static uint32_t read_be32(const uint8_t *p)
{
	return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
	       ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint16_t read_le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t read_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool theme_assets_png_probe(const char *path, size_t max_bytes,
                            int max_w, int max_h,
                            int *out_w, int *out_h, size_t *out_bytes)
{
	static const uint8_t sig[8] = { 0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au };
	if (!path || !path[0] || max_w <= 0 || max_h <= 0) return false;

	FILE *f = ta_fopen(path, "rb");
	if (!f) return false;
	if (ta_fseek(f, 0, SEEK_END) != 0) { ta_fclose(f); return false; }
	long fsz = ta_ftell(f);
	if (fsz < 33 || (size_t)fsz > max_bytes) { ta_fclose(f); return false; }
	if (ta_fseek(f, 0, SEEK_SET) != 0) { ta_fclose(f); return false; }
	uint8_t hdr[24];
	size_t got = ta_fread(hdr, 1, sizeof(hdr), f);
	ta_fclose(f);
	if (got != sizeof(hdr)) return false;
	if (memcmp(hdr, sig, sizeof(sig)) != 0) return false;
	if (memcmp(hdr + 12, "IHDR", 4) != 0) return false;
	uint32_t chunk_len = read_be32(hdr + 8);
	if (chunk_len < 13) return false;

	uint32_t w = read_be32(hdr + 16);
	uint32_t h = read_be32(hdr + 20);
	if (w == 0 || h == 0 || w > (uint32_t)max_w || h > (uint32_t)max_h) return false;

	if (out_w) *out_w = (int)w;
	if (out_h) *out_h = (int)h;
	if (out_bytes) *out_bytes = (size_t)fsz;
	return true;
}

static bool ta_is_pow2_dim(uint16_t v)
{
	return v >= 8u && v <= 1024u && (v & (v - 1u)) == 0u;
}

static unsigned ta_cfnt_fmt_bpp(uint16_t fmt)
{
	switch (fmt) {
	case 0u: return 32u;
	case 1u: return 24u;
	case 2u: case 3u: case 4u: case 5u: case 6u: return 16u;
	case 7u: case 8u: case 9u: case 13u: return 8u;
	case 10u: case 11u: case 12u: return 4u;
	default: return 0u;
	}
}

/* A font is read whole into one buffer, checked there, and that same buffer is what the SDK loads: no second open and no
 * short read can reach libctru's fontFixPointers. b is the file, n its size. */
static bool ta_block_hdr(const uint8_t *b, size_t n, uint32_t off, const char magic[4], uint32_t min_size)
{
	if ((off & 3u) != 0u || off < 28u || (uint64_t)(off - 8u) + min_size > n || memcmp(b + off - 8u, magic, 4) != 0)
		return false;
	uint32_t bsz = read_le32(b + off - 4u);
	return bsz >= min_size && (uint64_t)(off - 8u) + bsz <= n;
}

/* What the SDK trusts inside a font: every glyph index a CMAP or the FINF default can hand out must be below the glyph
 * total (sheets * rows * lines), every CWDH index range and CMAP code range must fit its own block, and libctru's
 * fontFixPointers rewrites every next pointer in place and reads each block's body, so the bytes it touches (the header
 * and FINF, the TGLP body, the sheets, every CWDH and CMAP body up to its last entry) must not overlap: each is recorded
 * as a span and the spans are compared at the end. */
typedef struct { uint32_t begin, end; } ta_span;
typedef struct { const uint8_t *b; uint32_t glyphs, size; ta_span span[80]; unsigned nspan; } ta_cfnt_ctx;

static bool ta_span_add(ta_cfnt_ctx *c, uint32_t begin, uint64_t len)
{
	if (c->nspan >= sizeof(c->span) / sizeof(c->span[0]) || len == 0u || len > c->size || begin > c->size - len)
		return false;
	c->span[c->nspan++] = (ta_span){ begin, begin + (uint32_t)len };
	return true;
}

/* Converters write a block size rounded down to 4 (the shipped CWDH is up to 3 bytes short of its last entry): that
 * slack is allowed; the file bound (ta_span_add) is exact. */
static bool ta_body_fits(uint32_t bsz, uint64_t need) { return need <= (uint64_t)bsz + 3u; }

/* count u16 glyph indexes at off, stride bytes apart (2: a table; 4: scan entries, glyph second) */
static bool ta_glyphs_ok(const ta_cfnt_ctx *c, uint32_t off, uint32_t count, unsigned stride)
{
	for (uint32_t i = 0u; i < count; i++) {
		uint32_t v = read_le16(c->b + off + (uint64_t)i * stride + (stride - 2u));
		if (v != 0xFFFFu && v >= c->glyphs) return false;
	}
	return true;
}

static bool ta_cwdh_ok(ta_cfnt_ctx *c, uint32_t off)
{
	uint32_t first = read_le16(c->b + off), last = read_le16(c->b + off + 2u);
	uint64_t n = (uint64_t)last - first + 1u;
	return first <= last && last < c->glyphs && ta_body_fits(read_le32(c->b + off - 4u), 8u + 8u + 3u * n) &&
	       ta_span_add(c, off, 8u + 3u * n);
}

static bool ta_cmap_ok(ta_cfnt_ctx *c, uint32_t off)
{
	uint32_t bsz = read_le32(c->b + off - 4u);
	uint32_t begin = read_le16(c->b + off), end = read_le16(c->b + off + 2u), method = read_le16(c->b + off + 4u);
	uint64_t n = (uint64_t)end - begin + 1u, len;
	if (begin > end) return false;
	switch (method) {
	case 0u: /* direct: glyph = code - begin + indexOffset */
		len = 14u;
		if (!ta_body_fits(bsz, 8u + len) || off + len > c->size) return false;
		return (uint64_t)read_le16(c->b + off + 12u) + n - 1u < c->glyphs && ta_span_add(c, off, len);
	case 1u: /* table: one u16 per code */
		len = 12u + 2u * n;
		return ta_body_fits(bsz, 8u + len) && off + len <= c->size && ta_glyphs_ok(c, off + 12u, (uint32_t)n, 2u) &&
		       ta_span_add(c, off, len);
	case 2u: { /* scan: u16 count, then (u16 code, u16 glyph) pairs */
		if (!ta_body_fits(bsz, 8u + 14u) || off + 14u > c->size) return false;
		uint32_t cnt = read_le16(c->b + off + 12u);
		len = 14u + 4u * (uint64_t)cnt;
		return ta_body_fits(bsz, 8u + len) && off + len <= c->size && ta_glyphs_ok(c, off + 14u, cnt, 4u) &&
		       ta_span_add(c, off, len);
	}
	default:
		return false;
	}
}

/* One chain of CWDH or CMAP blocks: the root is required (fontFixPointers follows both roots unconditionally), no
 * offset repeats, at most 32 blocks, every block valid. */
static bool ta_chain_ok(ta_cfnt_ctx *c, uint32_t off, bool cmap)
{
	uint32_t seen[32];
	if (off == 0u) return false;
	for (unsigned step = 0u; step < 32u; step++) {
		if (off == 0u) return true;
		for (unsigned i = 0u; i < step; i++)
			if (seen[i] == off) return false;
		seen[step] = off;
		if (!ta_block_hdr(c->b, c->size, off, cmap ? "CMAP" : "CWDH", cmap ? 20u : 16u)) return false;
		if (!(cmap ? ta_cmap_ok(c, off) : ta_cwdh_ok(c, off))) return false;
		off = read_le32(c->b + off + (cmap ? 8u : 4u));
	}
	return off == 0u;
}

static bool ta_cfnt_check(const uint8_t *b, size_t fsz)
{
	if (fsz < 84u || memcmp(b, "CFNT", 4) != 0 || b[4] != 0xFFu || b[5] != 0xFEu) return false;
	uint32_t declared = read_le32(b + 12), nblocks = read_le32(b + 16);
	if (read_le16(b + 6) != 20u || declared < 84u || declared > fsz || nblocks < 2u || nblocks > 64u) return false;

	/* FINF block immediately following the 20-byte CFNT header. */
	uint32_t finf_sz = read_le32(b + 24);
	if (memcmp(b + 20, "FINF", 4) != 0 || finf_sz < 32u || finf_sz > declared - 20u) return false;
	uint32_t tglp_off = read_le32(b + 36), cwdh_off = read_le32(b + 40), cmap_off = read_le32(b + 44);
	if ((uint64_t)tglp_off < 20u + (uint64_t)finf_sz + 8u) return false;

	/* TGLP block header, glyph grid metadata, format bpp, and sheet bounds. */
	if (!ta_block_hdr(b, declared, tglp_off, "TGLP", 32u)) return false;
	const uint8_t *tg = b + tglp_off;
	uint32_t sheet_sz = read_le32(tg + 4), data_off = read_le32(tg + 20);
	uint16_t nsheets = read_le16(tg + 8), fmt = read_le16(tg + 10), nrows = read_le16(tg + 12);
	uint16_t nlines = read_le16(tg + 14), sw = read_le16(tg + 16), sh = read_le16(tg + 18);
	unsigned bpp = ta_cfnt_fmt_bpp(fmt);
	uint64_t min_sheet = bpp ? (((uint64_t)sw * (uint64_t)sh * (uint64_t)bpp + 7u) / 8u) : 0u;
	if (tg[0] == 0u || tg[1] == 0u || bpp == 0u || sheet_sz == 0u || (uint64_t)sheet_sz < min_sheet ||
	    nsheets == 0u || nsheets > 8u || nrows == 0u || nlines == 0u || !ta_is_pow2_dim(sw) || !ta_is_pow2_dim(sh) ||
	    (uint64_t)data_off < (uint64_t)tglp_off + 24u ||
	    (data_off & 7u) != 0u || (nsheets > 1u && (sheet_sz & 7u) != 0u) ||   /* citro3d drops the low 3 address bits of a sheet */
	    (uint64_t)data_off + (uint64_t)nsheets * (uint64_t)sheet_sz > (uint64_t)declared)
		return false;

	uint64_t total = (uint64_t)nsheets * nrows * nlines;
	ta_cfnt_ctx ctx = { .b = b, .glyphs = total > 0xFFFFu ? 0xFFFFu : (uint32_t)total, .size = declared };
	if (read_le16(b + 30) >= ctx.glyphs ||   /* FINF default glyph */
	    !ta_span_add(&ctx, 0u, 20u + (uint64_t)finf_sz) || !ta_span_add(&ctx, tglp_off, 24u) ||
	    !ta_span_add(&ctx, data_off, (uint64_t)nsheets * sheet_sz) ||
	    !ta_chain_ok(&ctx, cwdh_off, false) || !ta_chain_ok(&ctx, cmap_off, true))
		return false;
	for (unsigned i = 0u; i < ctx.nspan; i++)
		for (unsigned j = i + 1u; j < ctx.nspan; j++)
			if (ctx.span[i].begin < ctx.span[j].end && ctx.span[j].begin < ctx.span[i].end) return false;
	return true;
}

/* The whole file in one malloc'd buffer (NULL: unreadable, too big, or a short read), for the check and the load. */
static uint8_t *ta_read_font(const char *path, size_t max_bytes, size_t *out_n)
{
	if (!path || !path[0] || max_bytes < 84u) return NULL;
	FILE *f = ta_fopen(path, "rb");
	if (!f) return NULL;
	long fsz = ta_fseek(f, 0, SEEK_END) == 0 ? ta_ftell(f) : -1L;
	uint8_t *buf = (fsz >= 84L && (size_t)fsz <= max_bytes && ta_fseek(f, 0, SEEK_SET) == 0) ? ta_malloc((size_t)fsz) : NULL;
	bool ok = buf && ta_fread(buf, 1, (size_t)fsz, f) == (size_t)fsz;
	ta_fclose(f);
	if (!ok) { ta_free(buf); return NULL; }
	*out_n = (size_t)fsz;
	return buf;
}

bool theme_assets_font_probe(const char *path, size_t max_bytes, size_t *out_bytes)
{
	size_t n = 0;
	uint8_t *buf = ta_read_font(path, max_bytes, &n);
	bool ok = buf && ta_cfnt_check(buf, n);
	ta_free(buf);
	if (ok && out_bytes) *out_bytes = n;
	return ok;
}

bool theme_assets_wav_parse(const uint8_t *data, size_t len, bb_theme_wav_info *out)
{
	if (!data || !out || len < 44 || len > BB_THEME_CAP_WAV_FILE) return false;
	if (memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) return false;

	bool have_fmt = false, have_data = false;
	bb_theme_wav_info info = {0};
	size_t pos = 12;
	while (pos + 8 <= len) {
		const uint8_t *ch = data + pos;
		uint32_t csize = read_le32(ch + 4);
		pos += 8;
		if (csize > len - pos) return false;
		if (!memcmp(ch, "fmt ", 4)) {
			if (csize < 16) return false;
			uint16_t audio_fmt = read_le16(data + pos);
			uint16_t channels = read_le16(data + pos + 2);
			uint32_t rate = read_le32(data + pos + 4);
			uint16_t bits = read_le16(data + pos + 14);
			if (audio_fmt != 1 || channels != 1 || bits != 16) return false;
			if (rate < BB_THEME_CAP_WAV_RATE_MIN || rate > BB_THEME_CAP_WAV_RATE_MAX)
				return false;
			info.channels = channels;
			info.sample_rate = rate;
			info.bits_per_sample = bits;
			have_fmt = true;
		} else if (!memcmp(ch, "data", 4)) {
			if (csize == 0 || (csize & 1u) != 0) return false;
			info.data_offset = (uint32_t)pos;
			info.data_bytes = csize;
			info.frames = csize / 2u;
			have_data = true;
		}
		pos += csize + (csize & 1u);
	}
	if (!have_fmt || !have_data) return false;
	*out = info;
	return true;
}

uint32_t theme_assets_budget_ingame(const bb_theme_budget *b)
{
	if (!b) return 0;
	return b->bottom_bg + b->chrome + b->icons + b->sketch;
}

uint32_t theme_assets_budget_total(const bb_theme_budget *b)
{
	if (!b) return 0;
	return theme_assets_budget_ingame(b) + b->top_bg + b->sounds;
}

bool theme_assets_budget_try_add(bb_theme_budget *b, bb_theme_budget_slot slot, uint32_t bytes)
{
	if (!b || bytes == 0) return false;
	uint32_t total = theme_assets_budget_total(b);
	if (bytes > BB_THEME_LINEAR_BUDGET_MENU || total > BB_THEME_LINEAR_BUDGET_MENU - bytes)
		return false;

	uint32_t ingame = theme_assets_budget_ingame(b);
	switch (slot) {
	case BB_THEME_BUDGET_BOTTOM_BG:
		if (b->bottom_bg + bytes > 256u * 1024u) return false;
		if (ingame + bytes > BB_THEME_LINEAR_BUDGET_GAME) return false;
		b->bottom_bg += bytes;
		return true;
	case BB_THEME_BUDGET_TOP_BG:
		if (b->top_bg + bytes > 256u * 1024u) return false;
		b->top_bg += bytes;
		return true;
	case BB_THEME_BUDGET_CHROME:
		if (b->chrome + bytes > BB_THEME_CAP_CHROME_LINEAR) return false;
		if (ingame + bytes > BB_THEME_LINEAR_BUDGET_GAME) return false;
		b->chrome += bytes;
		return true;
	case BB_THEME_BUDGET_ICONS:
		if (b->icons + bytes > BB_THEME_CAP_ICON_LINEAR) return false;
		if (ingame + bytes > BB_THEME_LINEAR_BUDGET_GAME) return false;
		b->icons += bytes;
		return true;
	case BB_THEME_BUDGET_SKETCH:
		if (b->sketch + bytes > BB_THEME_CAP_SKETCH_LINEAR) return false;
		if (ingame + bytes > BB_THEME_LINEAR_BUDGET_GAME) return false;
		b->sketch += bytes;
		return true;
	case BB_THEME_BUDGET_SOUNDS:
		if (b->sounds + bytes > BB_THEME_CAP_WAV_LINEAR) return false;
		b->sounds += bytes;
		return true;
	default:
		return false;
	}
}

void theme_assets_budget_release(bb_theme_budget *b, bb_theme_budget_slot slot, uint32_t bytes)
{
	if (!b || bytes == 0) return;
	uint32_t *field = NULL;
	switch (slot) {
	case BB_THEME_BUDGET_BOTTOM_BG: field = &b->bottom_bg; break;
	case BB_THEME_BUDGET_TOP_BG: field = &b->top_bg; break;
	case BB_THEME_BUDGET_CHROME: field = &b->chrome; break;
	case BB_THEME_BUDGET_ICONS: field = &b->icons; break;
	case BB_THEME_BUDGET_SKETCH: field = &b->sketch; break;
	case BB_THEME_BUDGET_SOUNDS: field = &b->sounds; break;
	default: return;
	}
	*field = *field > bytes ? *field - bytes : 0;
}

void theme_assets_budget_release_top(bb_theme_budget *b)
{
	if (!b) return;
	b->top_bg = 0;
	b->sounds = 0;
	b->top_released = true;
}

int theme_assets_icon_slot_by_name(const char *name)
{
	if (!name || !name[0]) return -1;
	for (int i = 0; i < BB_THEME_CAP_ICON_MAX_COUNT; i++) {
		if (!strcmp(icon_names[i], name)) return i;
	}
	return -1;
}

const char *theme_assets_icon_name(int slot)
{
	if (slot < 0 || slot >= BB_THEME_CAP_ICON_MAX_COUNT) return NULL;
	return icon_names[slot];
}

typedef struct {
	bool ready;
	int w, h;
	uint32_t linear_bytes;
	void *tex_handle;
	bb_theme_subtex sub;
} asset_tex;

typedef struct {
	bool ready;
	int16_t *pcm;
	uint32_t frames;
	uint32_t sample_rate;
	uint32_t bytes;
} asset_sound;

typedef struct {
	bb_theme_pack pack;
	bool has_pack;
	bool dirty;
	uint32_t loaded_gen;
	uint32_t load_count;
	int loaded_btn_pref;
	char loaded_font_id[BB_CUSTOMIZE_ID_MAX];
	char loaded_icon_id[BB_CUSTOMIZE_ID_MAX];
	int loaded_paper_pref;
	bb_theme_budget budget;
	asset_tex tex[BB_THEME_TEX_COUNT];
	bool icon_atlas_ready;
	uint32_t icon_mask;
	void *icon_atlas_handle;
	bb_theme_subtex icon_subs[BB_THEME_CAP_ICON_MAX_COUNT];
	asset_sound sfx[BB_THEME_SFX_COUNT];
	void *body_font_handle;
	bool body_font_ready;
	bool body_font_custom;
	char body_font_path[BB_THEME_PATH_MAX];
} theme_assets_state;

static theme_assets_state *g_assets;
static uint32_t g_font_gen;

static theme_assets_state *ensure_state(void)
{
	if (!g_assets) g_assets = ta_calloc(1, sizeof(*g_assets));
	return g_assets;
}

static void gpu_idle_once(bool *idled)
{
	if (idled && *idled) return;
	if (ta_gpu_right()) ta_gpu_idle();
	if (idled) *idled = true;
}

static void free_tex(asset_tex *t, bool *gpu_idled)
{
	if (!t || !t->ready) return;
	gpu_idle_once(gpu_idled);
#ifdef BB_RESIDENT_MODULE_BUILD
	if (t->tex_handle && ta_io && ta_io->tex_destroy) ta_io->tex_destroy(t->tex_handle);
#endif
	memset(t, 0, sizeof(*t));
}

static void free_sound(asset_sound *s)
{
	if (!s || !s->ready) return;
	if (s->pcm) ta_linear_free(s->pcm);
	memset(s, 0, sizeof(*s));
}

static void free_icon_atlas(theme_assets_state *st, bool *gpu_idled)
{
	if (!st || !st->icon_atlas_ready) return;
	gpu_idle_once(gpu_idled);
#ifdef BB_RESIDENT_MODULE_BUILD
	if (st->icon_atlas_handle && ta_io && ta_io->tex_destroy) ta_io->tex_destroy(st->icon_atlas_handle);
#endif
	st->icon_atlas_handle = NULL;
	st->icon_atlas_ready = false;
	st->icon_mask = 0;
}

static void free_body_font(theme_assets_state *st, bool *gpu_idled)
{
	if (!st || (!st->body_font_ready && !st->body_font_handle)) return;
	gpu_idle_once(gpu_idled);
#ifdef BB_RESIDENT_MODULE_BUILD
	if (st->body_font_handle && ta_io && ta_io->font_free)
		ta_io->font_free(st->body_font_handle);
#endif
	st->body_font_handle = NULL;
	st->body_font_ready = false;
	st->body_font_custom = false;
	st->body_font_path[0] = '\0';
	g_font_gen++;
}

static bool try_load_body_font(theme_assets_state *st, const char *path,
                               bool is_custom, bool *gpu_idled)
{
	size_t n = 0;
	uint8_t *buf = ta_read_font(path, BB_THEME_CAP_FONT_FILE, &n);   /* checked and loaded from this one buffer */
	if (!buf) return false;
	if (!ta_cfnt_check(buf, n)) { ta_free(buf); return false; }
	if (st->body_font_ready && !strcmp(st->body_font_path, path)) {
		ta_free(buf);
		st->body_font_custom = is_custom;
		return true;
	}
	free_body_font(st, gpu_idled);
#ifdef BB_RESIDENT_MODULE_BUILD
	if (ta_io && ta_io->font_load) {
		void *h = ta_io->font_load(buf, n);   /* the SDK copies it */
		if (!h) {
			ta_free(buf);
			assets_log("font load failed", path);
			return false;
		}
		st->body_font_handle = h;
	}
#endif
	ta_free(buf);
	size_t len = strlen(path);
	if (len >= sizeof(st->body_font_path)) len = sizeof(st->body_font_path) - 1;
	memcpy(st->body_font_path, path, len);
	st->body_font_path[len] = '\0';
	st->body_font_ready = true;
	st->body_font_custom = is_custom;
	g_font_gen++;
	return true;
}

/* Joins up to three pieces into out; false when it does not fit. */
static bool ta_cat3(char *out, size_t cap, const char *a, const char *b, const char *c)
{
	size_t la = strlen(a), lb = strlen(b), lc = strlen(c);
	if (la + lb + lc + 1u > cap) return false;
	memcpy(out, a, la);
	memcpy(out + la, b, lb);
	memcpy(out + la + lb, c, lc + 1u);
	return true;
}

static void copy_id(char *dst, const char *id)
{
	size_t n = strlen(id);
	if (n >= BB_CUSTOMIZE_ID_MAX) n = BB_CUSTOMIZE_ID_MAX - 1;
	memcpy(dst, id, n);
	dst[n] = '\0';
}

/* Customize > Font. True when the choice decides the face (a font loaded, or Clean: the system font); false for Theme,
 * or when the chosen font is gone (a built-in file that will not load, an SD font removed or damaged since the
 * scan): the theme's own font then applies. */
static int load_chosen_font(theme_assets_state *st, const char *id, bool *gpu_idled)
{
	char path[BB_THEME_PATH_MAX];
	int builtin = bb_customize_font_index(id);
	if (builtin >= 0) {
		if (!bb_customize_fonts[builtin].file) {
			free_body_font(st, gpu_idled);
			return 1;
		}
		return ta_cat3(path, sizeof(path), "romfs:/font/", bb_customize_fonts[builtin].file, ".bcfnt") &&
		       try_load_body_font(st, path, false, gpu_idled);
	}
	const char *sd = bb_customize_sd_name(id);
	if (!sd || !theme_pack_sd_font_path(sd, path, sizeof(path))) return 0;   /* Theme, or the font is gone from the card */
	return try_load_body_font(st, path, true, gpu_idled) ? 1 : -1;   /* -1: it was there and would not read or check */
}

static void load_body_font(theme_assets_state *st, const bb_theme_pack *pack)
{
	bool gpu_idled = false;
	if (!pack) {
		free_body_font(st, &gpu_idled);
		return;
	}
	int chosen = load_chosen_font(st, ta_font_id(), &gpu_idled);
	if (chosen > 0) return;
	char path[BB_THEME_PATH_MAX];
	/* A chosen SD font that failed to read or check falls back to a built-in face, never to another SD font. */
	if (chosen == 0 && theme_pack_font_path(pack, path, sizeof(path))) {
		if (try_load_body_font(st, path, true, &gpu_idled)) return;
	}
	if (pack->font == BB_THEME_FONT_HAND || pack->font == BB_THEME_FONT_CUSTOM) {
		if (try_load_body_font(st, "romfs:/font/hand.bcfnt", false, &gpu_idled)) return;
	}
	free_body_font(st, &gpu_idled);
}

static inline uint32_t morton_index(uint32_t x, uint32_t y, uint32_t w)
{
	return (((y >> 3) * (w >> 3) + (x >> 3)) << 6) |
	       (x & 1u) | ((y & 1u) << 1) | ((x & 2u) << 1) |
	       ((y & 2u) << 2) | ((x & 4u) << 2) | ((y & 4u) << 3);
}

static bool verify_png_chunks(const char *path, size_t max_bytes)
{
	FILE *f = ta_fopen(path, "rb");
	if (!f) return false;
	if (ta_fseek(f, 0, SEEK_END) != 0) { ta_fclose(f); return false; }
	long fsz = ta_ftell(f);
	if (fsz < 33 || (size_t)fsz > max_bytes) { ta_fclose(f); return false; }
	if (ta_fseek(f, 8, SEEK_SET) != 0) { ta_fclose(f); return false; }

	bool have_ihdr = false, have_idat = false, have_iend = false;
	size_t pos = 8, total = (size_t)fsz;
	while (pos + 12 <= total) {
		uint8_t ch[8];
		if (ta_fread(ch, 1, 8, f) != 8) break;
		uint32_t clen = read_be32(ch);
		if ((size_t)clen > total - pos - 12) break;
		if (!memcmp(ch + 4, "IHDR", 4)) have_ihdr = true;
		else if (!memcmp(ch + 4, "IDAT", 4)) have_idat = true;
		else if (!memcmp(ch + 4, "IEND", 4)) { have_iend = true; break; }
		pos += 12 + (size_t)clen;
		if (ta_fseek(f, (long)pos, SEEK_SET) != 0) break;
	}
	ta_fclose(f);
	return have_ihdr && have_idat && have_iend;
}

static bool load_png_slot(theme_assets_state *st, bb_theme_tex_slot slot,
                          bb_theme_budget_slot bslot, const char *path,
                          size_t max_bytes, int max_w, int max_h,
                          bool rgb565, bool repeat, bool count_budget)
{
	int w = 0, h = 0;
	if (!theme_assets_png_probe(path, max_bytes, max_w, max_h, &w, &h, NULL))
		return false;
	uint32_t linear_bytes = theme_assets_tex_linear_bytes(w, h, 2u);
	if (count_budget && !theme_assets_budget_try_add(&st->budget, bslot, linear_bytes)) {
		assets_log("linear budget cap reached, skipping PNG", path);
		return false;
	}
#ifdef BB_RESIDENT_MODULE_BUILD
	if (ta_has_gpu_upload()) {
		uint8_t *rgba = ta_io->decode_png_rgba(path, max_w, max_h, &w, &h);
		if (!rgba) {
			if (count_budget) theme_assets_budget_release(&st->budget, bslot, linear_bytes);
			return false;
		}
		unsigned tw = theme_assets_next_pow2((unsigned)w);
		unsigned th = theme_assets_next_pow2((unsigned)h);
		void *tex_data = NULL;
		void *handle = ta_io->tex_create((uint16_t)tw, (uint16_t)th, rgb565, repeat, &tex_data);
		if (!handle || !tex_data) {
			ta_free(rgba);
			if (count_budget) theme_assets_budget_release(&st->budget, bslot, linear_bytes);
			return false;
		}
		uint16_t *out = (uint16_t *)tex_data;
		memset(out, 0, (size_t)tw * th * 2u);
		for (int y = 0; y < h; y++) {
			for (int x = 0; x < w; x++) {
				const uint8_t *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4u;
				uint16_t px = rgb565
					? (uint16_t)(((p[0] >> 3) << 11) | ((p[1] >> 2) << 5) | (p[2] >> 3))
					: (uint16_t)(((p[0] >> 4) << 12) | ((p[1] >> 4) << 8) | ((p[2] >> 4) << 4) | (p[3] >> 4));
				out[morton_index((uint32_t)x, (uint32_t)y, tw)] = px;
			}
		}
		ta_free(rgba);
		ta_flush_cache(tex_data, (uint32_t)tw * (uint32_t)th * 2u);
		st->tex[slot].tex_handle = handle;
		st->tex[slot].sub = (bb_theme_subtex){
			(uint16_t)w, (uint16_t)h, 0.0f, 1.0f,
			(float)w / (float)tw, 1.0f - (float)h / (float)th
		};
		st->tex[slot].w = w;
		st->tex[slot].h = h;
		st->tex[slot].linear_bytes = (uint32_t)tw * (uint32_t)th * 2u;
		st->tex[slot].ready = true;
		return true;
	}
#else
	(void)rgb565; (void)repeat; (void)morton_index;
#endif
	if (!verify_png_chunks(path, max_bytes)) {
		if (count_budget) theme_assets_budget_release(&st->budget, bslot, linear_bytes);
		return false;
	}
	st->tex[slot].ready = true;
	st->tex[slot].w = w;
	st->tex[slot].h = h;
	st->tex[slot].linear_bytes = linear_bytes;
	return true;
}

static bool ta_build_romfs_icon_path(const char *base, char *out, size_t out_sz)
{
	static const char prefix[] = "romfs:/ui/icons/";
	static const char suffix[] = ".png";
	if (!base || !base[0] || !out || out_sz == 0) return false;
	size_t plen = sizeof(prefix) - 1u;
	size_t blen = strlen(base);
	size_t slen = sizeof(suffix) - 1u;
	if (blen > out_sz || plen + slen + 1u > out_sz - blen) return false;
	memcpy(out, prefix, plen);
	memcpy(out + plen, base, blen);
	memcpy(out + plen + blen, suffix, slen + 1u);
	return true;
}

/* Where the icon atlas comes from: a standalone SD pack (Customize > Icons), else the theme's own assets/icons;
 * and the built-in sketches under whatever the first source lacks. */
typedef struct {
	const char *sd_pack;   /* sdmc:/3ds/BreadBox/Icons/<sd_pack>, or NULL */
	bool theme_icons;      /* the theme pack's assets/icons */
	bool sketch;           /* romfs:/ui/icons for every slot the source lacks */
} icon_source;

static bool resolve_icon_path(const bb_theme_pack *pack, const icon_source *src, int slot,
                              char *out, size_t out_sz, int *out_w, int *out_h)
{
	bool found = src->sd_pack ? theme_pack_sd_icon_path(src->sd_pack, icon_names[slot], out, out_sz)
	           : src->theme_icons && theme_pack_icon_path(pack, icon_names[slot], out, out_sz);
	if (found && theme_assets_png_probe(out, BB_THEME_CAP_ICON_FILE,
	                                    BB_THEME_CAP_ICON_MAX_DIM, BB_THEME_CAP_ICON_MAX_DIM,
	                                    out_w, out_h, NULL)) {
		return true;
	}
	if (src->sketch) {
		const char *base = builtin_sketch_icon_file(icon_names[slot]);
		if (ta_build_romfs_icon_path(base, out, out_sz) &&
		    theme_assets_png_probe(out, BB_THEME_CAP_ICON_FILE,
		                           BB_THEME_CAP_ICON_MAX_DIM, BB_THEME_CAP_ICON_MAX_DIM,
		                           out_w, out_h, NULL)) {
			return true;
		}
	}
	return false;
}

/* Which icons to draw. Customize > Icons beats the theme and Button style (a drawn icon sits on any button box):
 * Clean = none (vector icons), Hand-drawn = the built-in sketches, a standalone SD pack = its pngs with the
 * sketches (Hand-drawn buttons) or vector icons under a missing one. Theme keeps the old rule. False: no atlas. */
static bool pick_icon_source(const bb_theme_pack *pack, icon_source *src, bool *counted)
{
	const char *id = ta_icon_pack_id();
	char probe[BB_THEME_PATH_MAX];
	const char *sd = bb_customize_sd_name(id);
	memset(src, 0, sizeof(*src));
	*counted = false;
	if (!strcmp(id, "clean")) return false;
	if (!strcmp(id, "hand")) {
		src->sketch = true;
		return true;
	}
	if (sd && theme_pack_sd_icon_path(sd, icon_names[0], probe, sizeof(probe))) {   /* a pack the scan found */
		src->sd_pack = sd;
		src->sketch = ta_effective_button_style(pack) == BB_THEME_BTN_SKETCH;
		*counted = true;
		return true;
	}
	int btn_pref = ta_button_style_pref();
	if (btn_pref == 1) return false;
	src->theme_icons = (btn_pref < 0) && !pack->is_builtin && theme_pack_has_asset(pack, BB_THEME_ASSET_ICONS_DIR);
	src->sketch = ta_effective_button_style(pack) == BB_THEME_BTN_SKETCH;
	*counted = src->theme_icons;
	return src->theme_icons || src->sketch;
}

static void load_icons(theme_assets_state *st, const bb_theme_pack *pack)
{
	if (!pack) return;
	icon_source src;
	bool has_sd_icons;   /* the atlas counts against the icon budget */
	if (!pick_icon_source(pack, &src, &has_sd_icons))
		return;
	bool any = false;
	char path[BB_THEME_PATH_MAX];
	for (int i = 0; i < BB_THEME_CAP_ICON_MAX_COUNT; i++) {
		if (resolve_icon_path(pack, &src, i, path, sizeof(path), NULL, NULL)) {
			any = true;
			break;
		}
	}
	if (!any) return;
	uint32_t atlas_bytes = (uint32_t)BB_THEME_ATLAS_W * BB_THEME_ATLAS_H * 2u;
	if (has_sd_icons && !theme_assets_budget_try_add(&st->budget, BB_THEME_BUDGET_ICONS, atlas_bytes)) {
		assets_log("linear budget cap reached, skipping icon atlas", pack->dir);
		return;
	}
	void *atlas_handle = NULL;
	uint16_t *atlas = NULL;
#ifdef BB_RESIDENT_MODULE_BUILD
	if (ta_has_gpu_upload()) {
		void *atlas_data = NULL;
		atlas_handle = ta_io->tex_create(BB_THEME_ATLAS_W, BB_THEME_ATLAS_H, false, false, &atlas_data);
		if (!atlas_handle || !atlas_data) {
			if (has_sd_icons)
				theme_assets_budget_release(&st->budget, BB_THEME_BUDGET_ICONS, atlas_bytes);
			return;
		}
		atlas = (uint16_t *)atlas_data;
		memset(atlas, 0, atlas_bytes);
	}
#endif
	for (int i = 0; i < BB_THEME_CAP_ICON_MAX_COUNT; i++) {
		int w = 0, h = 0;
		if (!resolve_icon_path(pack, &src, i, path, sizeof(path), &w, &h))
			continue;
#ifdef BB_RESIDENT_MODULE_BUILD
		if (atlas) {
			uint8_t *rgba = ta_io->decode_png_rgba(path, BB_THEME_CAP_ICON_MAX_DIM, BB_THEME_CAP_ICON_MAX_DIM, &w, &h);
			if (!rgba) continue;
			int cx = (i % 8) * BB_THEME_ATLAS_CELL;
			int cy = (i / 8) * BB_THEME_ATLAS_CELL;
			for (int y = 0; y < h; y++) {
				for (int x = 0; x < w; x++) {
					const uint8_t *p = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4u;
					uint16_t px = (uint16_t)(((p[0] >> 4) << 12) | ((p[1] >> 4) << 8) |
					                         ((p[2] >> 4) << 4) | (p[3] >> 4));
					atlas[morton_index((uint32_t)(cx + x), (uint32_t)(cy + y), BB_THEME_ATLAS_W)] = px;
				}
			}
			ta_free(rgba);
			st->icon_subs[i] = (bb_theme_subtex){
				(uint16_t)w, (uint16_t)h,
				(float)cx / (float)BB_THEME_ATLAS_W,
				1.0f - (float)cy / (float)BB_THEME_ATLAS_H,
				(float)(cx + w) / (float)BB_THEME_ATLAS_W,
				1.0f - (float)(cy + h) / (float)BB_THEME_ATLAS_H
			};
		} else
#endif
		if (!verify_png_chunks(path, BB_THEME_CAP_ICON_FILE)) continue;
		st->icon_mask |= (1u << i);
	}
	if (st->icon_mask == 0) {
#ifdef BB_RESIDENT_MODULE_BUILD
		if (atlas_handle && ta_io && ta_io->tex_destroy) ta_io->tex_destroy(atlas_handle);
#endif
		if (has_sd_icons)
			theme_assets_budget_release(&st->budget, BB_THEME_BUDGET_ICONS, atlas_bytes);
		return;
	}
	if (atlas) ta_flush_cache(atlas, atlas_bytes);
	st->icon_atlas_handle = atlas_handle;
	st->icon_atlas_ready = true;
}

static void load_sounds(theme_assets_state *st, const bb_theme_pack *pack)
{
	if (!pack || pack->is_builtin) return;
	char path[BB_THEME_PATH_MAX];
	for (int i = 0; i < BB_THEME_SFX_COUNT; i++) {
		bb_theme_asset_kind ak = (bb_theme_asset_kind)(BB_THEME_ASSET_SFX_MOVE + i);
		if (!theme_pack_has_asset(pack, ak)) continue;
		if (!theme_pack_sound_path(pack, (bb_theme_sfx_kind)i, path, sizeof(path))) continue;
		FILE *f = ta_fopen(path, "rb");
		if (!f) continue;
		if (ta_fseek(f, 0, SEEK_END) != 0) { ta_fclose(f); continue; }
		long fsz = ta_ftell(f);
		if (fsz < 44 || (size_t)fsz > BB_THEME_CAP_WAV_FILE) { ta_fclose(f); continue; }
		if (ta_fseek(f, 0, SEEK_SET) != 0) { ta_fclose(f); continue; }
		size_t sz = (size_t)fsz;
		uint8_t *raw = ta_malloc(sz);
		if (!raw) { ta_fclose(f); continue; }
		size_t got = ta_fread(raw, 1, sz, f);
		ta_fclose(f);
		bb_theme_wav_info wi;
		if (got != sz || !theme_assets_wav_parse(raw, sz, &wi)) {
			ta_free(raw);
			assets_log("invalid WAV clip skipped", path);
			continue;
		}
		if (!theme_assets_budget_try_add(&st->budget, BB_THEME_BUDGET_SOUNDS, wi.data_bytes)) {
			ta_free(raw);
			assets_log("sound linear budget cap reached", path);
			continue;
		}
		int16_t *pcm = ta_linear_alloc(wi.data_bytes);
		if (!pcm) {
			ta_free(raw);
			theme_assets_budget_release(&st->budget, BB_THEME_BUDGET_SOUNDS, wi.data_bytes);
			continue;
		}
		memcpy(pcm, raw + wi.data_offset, wi.data_bytes);
		ta_free(raw);
		ta_store_cache(pcm, wi.data_bytes);
		st->sfx[i].pcm = pcm;
		st->sfx[i].frames = wi.frames;
		st->sfx[i].sample_rate = wi.sample_rate;
		st->sfx[i].bytes = wi.data_bytes;
		st->sfx[i].ready = true;
	}
}

static void load_top_and_sounds(theme_assets_state *st, const bb_theme_pack *pack)
{
	st->budget.top_released = false;
	if (!pack) return;
	char path[BB_THEME_PATH_MAX];
	if (!pack->is_builtin) {
		if (theme_pack_has_asset(pack, BB_THEME_ASSET_TOP_BG) &&
		    theme_pack_asset_path(pack, BB_THEME_ASSET_TOP_BG, path, sizeof(path))) {
			load_png_slot(st, BB_THEME_TEX_TOP_BG, BB_THEME_BUDGET_TOP_BG, path,
			              BB_THEME_CAP_TOP_BG_FILE, BB_THEME_CAP_TOP_BG_W, BB_THEME_CAP_TOP_BG_H,
			              true, false, true);
		}
		load_sounds(st, pack);
	}
	if (theme_pack_poster_path(pack, path, sizeof(path))) {
		load_png_slot(st, BB_THEME_TEX_POSTER, BB_THEME_BUDGET_TOP_BG, path,
		              BB_THEME_CAP_POSTER_FILE, BB_THEME_CAP_POSTER_W, BB_THEME_CAP_POSTER_H,
		              true, false, false);
	}
}

enum {
	TA_UI_BOX_MAX_FILE = 16u * 1024u,
	TA_UI_BOX_MAX_W = 128,
	TA_UI_BOX_MAX_H = 64,
	TA_UI_MARKER_MAX_FILE = 16u * 1024u,
	TA_UI_MARKER_MAX_W = 256,
	TA_UI_MARKER_MAX_H = 32
};

static void load_ui_art(theme_assets_state *st, const bb_theme_pack *pack)
{
	if (!st || !pack) return;
	static const struct {
		bb_theme_tex_slot slot;
		const char *path;
		size_t max_file;
		int max_w;
		int max_h;
	} sketch_art[] = {
		{ BB_THEME_TEX_SKETCH_BOX_1,   "romfs:/ui/sketch_box_1.png",   TA_UI_BOX_MAX_FILE,   TA_UI_BOX_MAX_W,     TA_UI_BOX_MAX_H },
	};
	static const struct {
		bb_theme_tex_slot slot;
		const char *path;
	} marker_art[] = {
		{ BB_THEME_TEX_MARKER_SWIPE_1, "romfs:/ui/marker_swipe_1.png" },
		{ BB_THEME_TEX_MARKER_SWIPE_2, "romfs:/ui/marker_swipe_2.png" }
	};
	if (ta_effective_button_style(pack) == BB_THEME_BTN_SKETCH) {
		for (size_t i = 0; i < sizeof(sketch_art) / sizeof(sketch_art[0]); i++) {
			load_png_slot(st, sketch_art[i].slot, BB_THEME_BUDGET_CHROME,
			              sketch_art[i].path, sketch_art[i].max_file,
			              sketch_art[i].max_w, sketch_art[i].max_h,
			              false, false, false);
		}
	}
	if (pack->bottom.highlight_style == BB_THEME_HL_MARKER) {
		for (size_t i = 0; i < sizeof(marker_art) / sizeof(marker_art[0]); i++) {
			load_png_slot(st, marker_art[i].slot, BB_THEME_BUDGET_CHROME,
			              marker_art[i].path, TA_UI_MARKER_MAX_FILE,
			              TA_UI_MARKER_MAX_W, TA_UI_MARKER_MAX_H,
			              false, false, false);
		}
	}
}

static void unload_all_internal(theme_assets_state *st, bool include_preview)
{
	if (!st) return;
	bool gpu_idled = false;
	for (int i = 0; i < BB_THEME_TEX_COUNT; i++) {
		if (!include_preview && i == BB_THEME_TEX_PREVIEW) continue;
		free_tex(&st->tex[i], &gpu_idled);
	}
	free_icon_atlas(st, &gpu_idled);
	for (int i = 0; i < BB_THEME_SFX_COUNT; i++) free_sound(&st->sfx[i]);
	if (include_preview) free_body_font(st, &gpu_idled);
	memset(&st->budget, 0, sizeof(st->budget));
}

bool theme_assets_load(const bb_theme_pack *pack)
{
	theme_assets_state *st = ensure_state();
	if (!st) return false;
	unload_all_internal(st, false);
	st->dirty = false;
	st->loaded_gen = theme_pack_sd_generation();
	st->loaded_btn_pref = ta_button_style_pref();
	copy_id(st->loaded_font_id, ta_font_id());
	copy_id(st->loaded_icon_id, ta_icon_pack_id());
	st->loaded_paper_pref = ta_paper_pref();
	st->load_count++;
	if (!pack) {
		bool gpu_idled = false;
		free_body_font(st, &gpu_idled);
		st->has_pack = false;
		return true;
	}
	st->pack = *pack;
	st->has_pack = true;
	load_ui_art(st, pack);

	char path[BB_THEME_PATH_MAX];
	if (!pack->is_builtin) {
		/* A Customize > Paper preset draws its own paper, border and rail: the theme's art is not loaded. */
		int paper_pref = ta_paper_pref();
		bool own_paper = paper_pref >= 0 && paper_pref < BB_THEME_PAPER_PREF_COUNT;
		if (!own_paper && theme_pack_has_asset(pack, BB_THEME_ASSET_BOTTOM_BG) &&
		    theme_pack_asset_path(pack, BB_THEME_ASSET_BOTTOM_BG, path, sizeof(path))) {
			bool tile = pack->bottom.bottom_bg_mode == BB_THEME_BG_TILE;
			int mw = tile ? BB_THEME_CAP_BOTTOM_TILE_MAX : BB_THEME_CAP_BOTTOM_BG_W;
			int mh = tile ? BB_THEME_CAP_BOTTOM_TILE_MAX : BB_THEME_CAP_BOTTOM_BG_H;
			load_png_slot(st, BB_THEME_TEX_BOTTOM_BG, BB_THEME_BUDGET_BOTTOM_BG, path,
			              BB_THEME_CAP_BOTTOM_BG_FILE, mw, mh, true, tile, true);
		}
		static const struct { bb_theme_asset_kind ak; bb_theme_tex_slot ts; bool rep; } chrome_list[] = {
			{ BB_THEME_ASSET_BORDER, BB_THEME_TEX_BORDER, true },
			{ BB_THEME_ASSET_RAIL_BG, BB_THEME_TEX_RAIL_BG, false },
			{ BB_THEME_ASSET_BTN_FRAME, BB_THEME_TEX_BTN_FRAME, false },
			{ BB_THEME_ASSET_BTN_FRAME_ACTIVE, BB_THEME_TEX_BTN_FRAME_ACTIVE, false }
		};
		int btn_pref = ta_button_style_pref();
		for (size_t i = 0; i < sizeof(chrome_list) / sizeof(chrome_list[0]); i++) {
			if (btn_pref >= 0 &&
			    (chrome_list[i].ak == BB_THEME_ASSET_BTN_FRAME ||
			     chrome_list[i].ak == BB_THEME_ASSET_BTN_FRAME_ACTIVE))
				continue;
			if (own_paper &&
			    (chrome_list[i].ak == BB_THEME_ASSET_BORDER ||
			     chrome_list[i].ak == BB_THEME_ASSET_RAIL_BG))
				continue;
			if (theme_pack_has_asset(pack, chrome_list[i].ak) &&
			    theme_pack_asset_path(pack, chrome_list[i].ak, path, sizeof(path))) {
				load_png_slot(st, chrome_list[i].ts, BB_THEME_BUDGET_CHROME, path,
				              BB_THEME_CAP_CHROME_FILE, BB_THEME_CAP_CHROME_W,
				              BB_THEME_CAP_CHROME_H, false, chrome_list[i].rep, true);
			}
		}
	}
	load_icons(st, pack);

	/* Load ONLY the active console model sketch (SD override or RomFS fallback). */
	const char *model = theme_assets_detect_model();
	if (theme_pack_sketch_path(pack, model, path, sizeof(path))) {
		load_png_slot(st, BB_THEME_TEX_SKETCH, BB_THEME_BUDGET_SKETCH, path,
		              BB_THEME_CAP_SKETCH_FILE, BB_THEME_CAP_SKETCH_W,
		              BB_THEME_CAP_SKETCH_H, false, false, true);
	}

	load_top_and_sounds(st, pack);
	load_body_font(st, pack);
	return true;
}

void theme_assets_notify_theme_change(void)
{
	if (g_assets) g_assets->dirty = true;
}

bool theme_assets_sync_active(void)
{
	if (!ta_gpu_right()) return false;
	const bb_theme_pack *pack = theme_pack_active();
	if (!pack) return false;
	uint32_t gen = theme_pack_sd_generation();
	if (g_assets && g_assets->has_pack && !g_assets->dirty &&
	    g_assets->loaded_gen == gen &&
	    g_assets->loaded_btn_pref == ta_button_style_pref() &&
	    !strcmp(g_assets->loaded_font_id, ta_font_id()) &&
	    !strcmp(g_assets->loaded_icon_id, ta_icon_pack_id()) &&
	    g_assets->loaded_paper_pref == ta_paper_pref() &&
	    g_assets->pack.is_builtin == pack->is_builtin &&
	    !strcmp(g_assets->pack.saved_id, pack->saved_id) &&
	    !strcmp(g_assets->pack.dir, pack->dir)) {
		return true;
	}
	return theme_assets_load(pack);
}

uint32_t theme_assets_load_count(void)
{
	return g_assets ? g_assets->load_count : 0u;
}

void theme_assets_release_top(void)
{
	if (!g_assets) return;
	bool gpu_idled = false;
	free_tex(&g_assets->tex[BB_THEME_TEX_TOP_BG], &gpu_idled);
	free_tex(&g_assets->tex[BB_THEME_TEX_PREVIEW], &gpu_idled);
	free_tex(&g_assets->tex[BB_THEME_TEX_POSTER], &gpu_idled);
#ifdef BB_RESIDENT_MODULE_BUILD
	/* All menu textures are gone. Seat the font at a free edge before
	 * game allocations. Release on failure to avoid splitting the core's free run. */
	if (g_assets->body_font_handle && ta_io && ta_io->font_reseat) {
		void *old = g_assets->body_font_handle;
		void *next = ta_io->font_reseat(old);
		if (!next) free_body_font(g_assets, &gpu_idled);
		else if (next != old) {
			gpu_idle_once(&gpu_idled);
			g_assets->body_font_handle = next;
			g_font_gen++;
			ta_io->font_free(old);
		}
	}
#endif
	for (int i = 0; i < BB_THEME_SFX_COUNT; i++) free_sound(&g_assets->sfx[i]);
	theme_assets_budget_release_top(&g_assets->budget);
}

void theme_assets_restore_top(void)
{
	if (!g_assets || !g_assets->has_pack || !g_assets->budget.top_released) return;
	load_top_and_sounds(g_assets, &g_assets->pack);
	if (!g_assets->body_font_ready) load_body_font(g_assets, &g_assets->pack);
}

bool theme_assets_load_preview(const bb_theme_pack *pack)
{
	theme_assets_state *st = ensure_state();
	if (!st) return false;
	bool gpu_idled = false;
	free_tex(&st->tex[BB_THEME_TEX_PREVIEW], &gpu_idled);
	if (!pack || pack->is_builtin || !theme_pack_has_asset(pack, BB_THEME_ASSET_PREVIEW))
		return false;
	char path[BB_THEME_PATH_MAX];
	if (!theme_pack_asset_path(pack, BB_THEME_ASSET_PREVIEW, path, sizeof(path)))
		return false;
	return load_png_slot(st, BB_THEME_TEX_PREVIEW, BB_THEME_BUDGET_TOP_BG, path,
	                     BB_THEME_CAP_PREVIEW_FILE, BB_THEME_CAP_PREVIEW_W,
	                     BB_THEME_CAP_PREVIEW_H, true, false, false);
}

void theme_assets_release_preview(void)
{
	if (!g_assets) return;
	bool gpu_idled = false;
	free_tex(&g_assets->tex[BB_THEME_TEX_PREVIEW], &gpu_idled);
}

void theme_assets_shutdown(void)
{
	if (!g_assets) return;
	unload_all_internal(g_assets, true);
	ta_free(g_assets);
	g_assets = NULL;
}

const bb_theme_budget *theme_assets_budget(void)
{
	static const bb_theme_budget empty = {0};
	return g_assets ? &g_assets->budget : &empty;
}

bool theme_assets_has_tex(bb_theme_tex_slot slot)
{
	if (!g_assets || (unsigned)slot >= BB_THEME_TEX_COUNT) return false;
	return g_assets->tex[slot].ready;
}

bool theme_assets_has_icon(int icon_slot)
{
	if (!g_assets || !g_assets->icon_atlas_ready) return false;
	if (icon_slot < 0 || icon_slot >= BB_THEME_CAP_ICON_MAX_COUNT) return false;
	return (g_assets->icon_mask & (1u << icon_slot)) != 0;
}

bool theme_assets_has_body_font(void)
{
	return g_assets && g_assets->body_font_ready;
}

bool theme_assets_body_font_is_custom(void)
{
	return g_assets && g_assets->body_font_ready && g_assets->body_font_custom;
}

uint32_t theme_assets_font_gen(void)
{
	return g_font_gen;
}

bool theme_assets_sound_get(bb_theme_sfx_kind kind, bb_theme_sound_clip *out)
{
	if (!g_assets || !out || (unsigned)kind >= BB_THEME_SFX_COUNT) return false;
	const asset_sound *s = &g_assets->sfx[kind];
	if (!s->ready || !s->pcm || s->frames == 0) return false;
	out->pcm = s->pcm;
	out->frames = s->frames;
	out->sample_rate = s->sample_rate;
	return true;
}

#ifdef BB_RESIDENT_MODULE_BUILD
bool theme_assets_image_raw(bb_theme_tex_slot slot, bb_theme_img *out)
{
	if (!g_assets || !out || (unsigned)slot >= BB_THEME_TEX_COUNT) return false;
	if (!g_assets->tex[slot].ready || !g_assets->tex[slot].tex_handle) return false;
	out->tex = g_assets->tex[slot].tex_handle;
	out->subtex = &g_assets->tex[slot].sub;
	return true;
}

bool theme_assets_icon_image_raw(int icon_slot, bb_theme_img *out)
{
	if (!theme_assets_has_icon(icon_slot) || !out || !g_assets->icon_atlas_handle) return false;
	out->tex = g_assets->icon_atlas_handle;
	out->subtex = &g_assets->icon_subs[icon_slot];
	return true;
}

void *theme_assets_body_font_raw(void)
{
	if (!g_assets || !g_assets->body_font_ready) return NULL;
	return g_assets->body_font_handle;
}
#endif
