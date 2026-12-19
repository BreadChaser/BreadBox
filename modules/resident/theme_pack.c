/* Declarative theme pack model, strict theme.ini parser, and SD discovery registry.
 * Pure C99 with zero 3DS SDK dependencies. */
#include "theme_pack.h"
#include "theme_paper_presets.h"
#include "bb_paths.h"
#include "customize_ids.h"
#include "cold_code.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int tp_ascii_lower(int c) { return (c >= 'A' && c <= 'Z') ? c + ('a' - 'A') : c; }
static bool tp_ascii_space(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

#ifdef BB_RESIDENT_MODULE_BUILD
#ifdef __arm__
#include "mod_libc.h"
#endif
#include "theme_pack_io.h"

static const bb_theme_pack_io *tp_io;
static bool builtins_ready;
void mod_theme_pack_bind(const bb_theme_pack_io *io)
{
	tp_io = (io && io->fopen && io->fread && io->fclose &&
	         io->malloc && io->free && io->snprintf &&
	         io->dir_open && io->dir_next && io->dir_close &&
	         io->reg_size && io->is_dir && io->active_index) ? io : NULL;
	builtins_ready = false;
}

static void *tp_calloc(size_t n, size_t sz)
{
	if (!tp_io || !n || !sz || n > (size_t)-1 / sz) return NULL;
	size_t bytes = n * sz;
	void *p = tp_io->malloc(bytes);
	if (p) memset(p, 0, bytes);
	return p;
}

#define tp_fopen(p, m)         (tp_io ? tp_io->fopen((p), (m)) : NULL)
#define tp_fread(b, s, n, f)   (tp_io ? tp_io->fread((b), (s), (n), (f)) : (size_t)0)
#define tp_fclose(f)           do { if (tp_io) tp_io->fclose(f); } while (0)
#define tp_malloc(n)           (tp_io ? tp_io->malloc(n) : NULL)
#define tp_free(p)             do { if (tp_io && (p)) tp_io->free(p); } while (0)
#define tp_snprintf(...)       (tp_io ? tp_io->snprintf(__VA_ARGS__) : -1)
#define tp_dir_open(p)         (tp_io ? tp_io->dir_open(p) : NULL)
#define tp_dir_next(d)         (tp_io ? tp_io->dir_next(d) : NULL)
#define tp_dir_close(d)        do { if (tp_io) tp_io->dir_close(d); } while (0)
#define tp_reg_size(p)         (tp_io ? tp_io->reg_size(p) : -1L)
#define tp_is_dir(p)           (tp_io ? tp_io->is_dir(p) : false)
#define tp_active_idx()        (tp_io ? tp_io->active_index() : 0)
#define tp_paper_pref()        ((tp_io && tp_io->paper_style) ? tp_io->paper_style() : -1)
#define tp_is_symlink(p)       ((tp_io && tp_io->is_symlink) ? tp_io->is_symlink(p) : false)
extern bool mod_theme_assets_font_probe(const char *path, size_t max_bytes, size_t *out_bytes);   /* same module */
#define tp_font_probe(p)       mod_theme_assets_font_probe((p), BB_THEME_CAP_FONT_FILE, NULL)

static void pack_log(const char *msg, const char *arg1, const char *arg2)
{
	if (tp_io && tp_io->log_msg) tp_io->log_msg(msg, arg1, arg2);
}

#define theme_pack_valid_id       mod_theme_pack_valid_id
#define theme_pack_is_reserved_id mod_theme_pack_is_reserved_id
#define theme_pack_safe_relpath   mod_theme_pack_safe_relpath
#define theme_pack_parse_color    mod_theme_pack_parse_color
#define theme_pack_builtin_init      mod_theme_pack_builtin_init
#define theme_pack_builtin           mod_theme_pack_builtin
#define theme_pack_load_builtins_dir mod_theme_pack_load_builtins_dir
#define theme_pack_load_builtins     mod_theme_pack_load_builtins
#define theme_pack_reset_builtins    mod_theme_pack_reset_builtins
#define theme_pack_parse_ini         mod_theme_pack_parse_ini
#define theme_pack_load_dir          mod_theme_pack_load_dir
#define theme_pack_has_asset         mod_theme_pack_has_asset
#define theme_pack_asset_path        mod_theme_pack_asset_path
#define theme_pack_icon_path         mod_theme_pack_icon_path
#define theme_pack_sketch_path       mod_theme_pack_sketch_path
#define theme_pack_sound_path        mod_theme_pack_sound_path
#define theme_pack_font_path         mod_theme_pack_font_path
#define theme_pack_room_path         mod_theme_pack_room_path
#define theme_pack_poster_path       mod_theme_pack_poster_path
#define theme_pack_props_path        mod_theme_pack_props_path
#define theme_pack_sfx_filename      mod_theme_pack_sfx_filename
#define theme_pack_room_style_id  mod_theme_pack_room_style_id
#define theme_pack_scan_dirs      mod_theme_pack_scan_dirs
#define theme_pack_scan_sd        mod_theme_pack_scan_sd
#define theme_pack_registry_clear mod_theme_pack_registry_clear
#define theme_pack_scan_extras    mod_theme_pack_scan_extras
#define theme_pack_sd_font_count  mod_theme_pack_sd_font_count
#define theme_pack_sd_font_name   mod_theme_pack_sd_font_name
#define theme_pack_sd_icons_count mod_theme_pack_sd_icons_count
#define theme_pack_sd_icons_name  mod_theme_pack_sd_icons_name
#define theme_pack_sd_font_path   mod_theme_pack_sd_font_path
#define theme_pack_sd_icon_path   mod_theme_pack_sd_icon_path
#define theme_pack_sd_count       mod_theme_pack_sd_count
#define theme_pack_sd_generation  mod_theme_pack_sd_generation
#define theme_pack_sd_get         mod_theme_pack_sd_get
#define theme_pack_sd_find        mod_theme_pack_sd_find
#define theme_pack_count          mod_theme_pack_count
#define theme_pack_get            mod_theme_pack_get
#define theme_pack_find_saved_id  mod_theme_pack_find_saved_id
#define theme_pack_active         mod_theme_pack_active
#else
#include <dirent.h>
#include <stdlib.h>
#include <sys/stat.h>

#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

extern void log_printf(const char *fmt, ...) __attribute__((weak));
extern int theme_pack_active_index_hook(void) __attribute__((weak));
extern int config_paper_style(void) __attribute__((weak));

static void pack_log(const char *msg, const char *arg1, const char *arg2)
{
	if (!log_printf) return;
	if (arg2) log_printf("themes: %s (%s: %s)\n", msg, arg1 ? arg1 : "", arg2);
	else if (arg1) log_printf("themes: %s (%s)\n", msg, arg1);
	else log_printf("themes: %s\n", msg);
}

static void *tp_dir_open(const char *p) { return opendir(p); }
static const char *tp_dir_next(void *d)
{
	struct dirent *e = readdir((DIR *)d);
	return e ? e->d_name : NULL;
}
static void tp_dir_close(void *d) { closedir((DIR *)d); }
static long tp_reg_size(const char *p)
{
	struct stat st;
	return (stat(p, &st) == 0 && S_ISREG(st.st_mode)) ? (long)st.st_size : -1L;
}
static bool tp_is_dir(const char *p)
{
	struct stat st;
	return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}
static int tp_active_idx(void)
{
	return theme_pack_active_index_hook ? theme_pack_active_index_hook() : 0;
}
static bool tp_is_symlink(const char *p)
{
	struct stat st;
	return lstat(p, &st) == 0 && S_ISLNK(st.st_mode);
}
#define tp_paper_pref() (config_paper_style ? config_paper_style() : -1)
/* theme_assets.c validates a font's header; a host build that links only this file checks the magic and size. */
extern bool theme_assets_font_probe(const char *path, size_t max_bytes, size_t *out_bytes) __attribute__((weak));
static bool tp_font_probe(const char *path)
{
	if (theme_assets_font_probe) return theme_assets_font_probe(path, BB_THEME_CAP_FONT_FILE, NULL);
	FILE *f = fopen(path, "rb");
	char magic[4] = { 0 };
	bool ok = f && fread(magic, 1, 4, f) == 4 && !memcmp(magic, "CFNT", 4);
	if (f) fclose(f);
	return ok;
}
#define tp_fopen    fopen
#define tp_fread    fread
#define tp_fclose   fclose
#define tp_malloc   malloc
#define tp_calloc   calloc
#define tp_free     free
#define tp_snprintf snprintf
#endif

static int ci_cmp(const char *a, const char *b)
{
	while (*a && *b) {
		int ca = tp_ascii_lower((unsigned char)*a++);
		int cb = tp_ascii_lower((unsigned char)*b++);
		if (ca != cb) return ca - cb;
	}
	return tp_ascii_lower((unsigned char)*a) - tp_ascii_lower((unsigned char)*b);
}

static void copy_utf8(char *dst, size_t cap, const char *src)
{
	if (!cap) return;
	if (!src) { dst[0] = '\0'; return; }
	size_t n = strlen(src);
	if (n >= cap) {
		n = cap - 1;
		while (n > 0 && (((unsigned char)src[n] & 0xC0u) == 0x80u)) n--;
	}
	memcpy(dst, src, n);
	dst[n] = '\0';
}

static void set_err(char *err, size_t cap, const char *msg)
{
	if (err && cap) copy_utf8(err, cap, msg);
}

bool theme_pack_valid_id(const char *id)
{
	if (!id || !id[0]) return false;
	size_t len = 0;
	for (const unsigned char *p = (const unsigned char *)id; *p; p++, len++) {
		if (len >= BB_THEME_ID_MAX) return false;
		bool ok = (*p >= 'a' && *p <= 'z') || (*p >= '0' && *p <= '9') ||
		          *p == '-' || *p == '_';
		if (!ok) return false;
	}
	return len > 0;
}

bool theme_pack_is_reserved_id(const char *id)
{
	static const char *const reserved[] = {
		"day", "night", "room-day", "room-night", "psx3d", "simple"
	};
	if (!id) return false;
	for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++) {
		if (!ci_cmp(id, reserved[i])) return true;
	}
	return false;
}

bool theme_pack_safe_relpath(const char *rel)
{
	if (!rel || !rel[0]) return false;
	if (rel[0] == '/' || rel[0] == '\\') return false;
	const char *seg = rel;
	for (const char *p = rel; ; p++) {
		unsigned char c = (unsigned char)*p;
		if (c == '\\' || c == ':' || (c != 0 && c < 0x20u)) return false;
		if (c == '/' || c == '\0') {
			size_t len = (size_t)(p - seg);
			if (len == 0) return false;
			if ((len == 1 && seg[0] == '.') || (len == 2 && seg[0] == '.' && seg[1] == '.'))
				return false;
			if (c == '\0') break;
			seg = p + 1;
		}
	}
	return true;
}

static int hex_val(int c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

bool theme_pack_parse_color(const char *text, uint32_t *out)
{
	if (!text || !out) return false;
	while (*text && tp_ascii_space((unsigned char)*text)) text++;
	if (*text != '#') return false;
	text++;
	const char *end = text;
	while (*end && !tp_ascii_space((unsigned char)*end)) end++;
	size_t len = (size_t)(end - text);
	while (*end && tp_ascii_space((unsigned char)*end)) end++;
	if (*end != '\0') return false;
	if (len != 3 && len != 6 && len != 8) return false;

	int d[8];
	for (size_t i = 0; i < len; i++) {
		d[i] = hex_val((unsigned char)text[i]);
		if (d[i] < 0) return false;
	}
	uint8_t r, g, b, a = 0xFFu;
	if (len == 3) {
		r = (uint8_t)((d[0] << 4) | d[0]);
		g = (uint8_t)((d[1] << 4) | d[1]);
		b = (uint8_t)((d[2] << 4) | d[2]);
	} else {
		r = (uint8_t)((d[0] << 4) | d[1]);
		g = (uint8_t)((d[2] << 4) | d[3]);
		b = (uint8_t)((d[4] << 4) | d[5]);
		if (len == 8) a = (uint8_t)((d[6] << 4) | d[7]);
	}
	*out = BB_THEME_RGBA(r, g, b, a);
	return true;
}

#define C BB_THEME_RGB
#define CA BB_THEME_RGBA

static const bb_theme_pack builtin_fallback[BB_THEME_BUILTIN_COUNT] = {
	[BB_THEME_BASE_ROOM_DAY] = {
		.is_builtin = true, .format = 1, .base = BB_THEME_BASE_ROOM_DAY,
		.top_mode = BB_THEME_TOP_ROOM, .terms = BB_THEME_TERMS_NOTEBOOK,
		.anim_scale = 1.0f, .display_font = true, .font = BB_THEME_FONT_HAND,
		.id = "room-day", .saved_id = "day", .name = "Room (Day)",
		.author = "BreadBox", .version = "1.0",
		.description = "Warm sunlit walnut desk and ruled notebook paper",
		.bottom = {
			.border_style = BB_THEME_BORDER_WOOD, .border_width = 5,
			.paper_style = BB_THEME_PAPER_RULED, .bottom_bg_mode = BB_THEME_BG_STRETCH,
			.button_style = BB_THEME_BTN_SKETCH, .highlight_style = BB_THEME_HL_MARKER,
			.rail_side_default = BB_THEME_RAIL_LEFT, .rail_labels_default = true,
			.row_height = 23, .rule_offset_y = 34
		},
		.colors = {
			.surface = C(0xEB, 0xD3, 0x96), .surface_alt = C(0xD5, 0xB5, 0x6A),
			.frame_outer = C(0x6C, 0x49, 0x2C), .frame_inner = C(0x9A, 0x71, 0x48),
			.rule_line = CA(0x68, 0x86, 0xA4, 0x66), .margin_line = CA(0xC2, 0x4E, 0x46, 0x94),
			.ink = C(0x1E, 0x14, 0x0C), .ink_muted = C(0x54, 0x3D, 0x28),
			.heading = C(0x1E, 0x14, 0x0C), .heading_meta = C(0x5A, 0x41, 0x2A),
			.value = C(0x3B, 0x2B, 0x1D), .danger = C(0xB2, 0x3A, 0x2E),
			.accent = C(0xC2, 0x4E, 0x46), .accent_2 = C(0xD9, 0xA4, 0x41),
			.accent_3 = C(0x1D, 0x55, 0x2E), .accent_4 = C(0x4E, 0x6B, 0x8A),
			.select_fill = CA(0xF0, 0xBE, 0x38, 0xD8), .select_bar = C(0x1E, 0x14, 0x0C),
			.select_text = C(0x1E, 0x14, 0x0C),
			.badge_bg = C(0x1E, 0x14, 0x0C), .badge_text = C(0xF3, 0xE7, 0xC9),
			.rail_bg = C(0xE0, 0xC4, 0x7F), .rail_divider = CA(0xC2, 0x4E, 0x46, 0x94),
			.btn_fill = C(0xF2, 0xDE, 0xAA), .btn_fill_active = CA(0xF0, 0xBE, 0x38, 0xD8),
			.btn_border = C(0x2D, 0x21, 0x16), .btn_ink = C(0x1E, 0x14, 0x0C),
			.btn_badge_bg = C(0xEB, 0xD3, 0x96), .btn_badge_ink = C(0x1E, 0x14, 0x0C),
			.pad_fill = CA(0xEC, 0xBA, 0x52, 0x91), .pad_fill_active = CA(0xF5, 0xCA, 0x62, 0xD8),
			.pad_border = C(0x40, 0x2A, 0x16), .pad_ink = C(0x32, 0x20, 0x12),
			.stick_ring = C(0x3A, 0x26, 0x14), .stick_knob = C(0xEE, 0xC2, 0x60),
			.slot_active = C(0xE8, 0xB8, 0x4B), .slot_empty = C(0xBF, 0xA9, 0x88),
			.photo_frame = C(0xFF, 0xFF, 0xFF), .tape_color = CA(0xD8, 0xC4, 0x96, 0xCC),
			.cork_bg = C(0xB4, 0x84, 0x54), .veil = CA(0x14, 0x0E, 0x0A, 0xB8),
			.top_bg = C(0x28, 0x18, 0x0D), .top_sky_top = C(0x28, 0x18, 0x0D),
			.top_sky_bot = C(0x48, 0x2C, 0x18), .top_grid = C(0xD9, 0xA4, 0x41),
			.room_light = C(0xFF, 0xE8, 0xC2), .room_shade = CA(0x1A, 0x12, 0x0A, 0x66),
			.play_bg = C(0x11, 0x11, 0x13), .play_line = C(0x96, 0x97, 0x9C), .play_ink = C(0xB2, 0xB3, 0xB8),
			.play_lit_fill = C(0x60, 0x4F, 0x26), .play_lit_ink = C(0xF4, 0xCE, 0x66), .play_cap = C(0x2C, 0x2D, 0x32)
		}
	},
	[BB_THEME_BASE_ROOM_NIGHT] = {
		.is_builtin = true, .format = 1, .base = BB_THEME_BASE_ROOM_NIGHT,
		.top_mode = BB_THEME_TOP_ROOM, .terms = BB_THEME_TERMS_NOTEBOOK,
		.anim_scale = 1.0f, .display_font = true, .font = BB_THEME_FONT_HAND,
		.id = "room-night", .saved_id = "night", .name = "Room (Night)",
		.author = "BreadBox", .version = "1.0",
		.description = "Lamp-lit walnut desk and warm cream notebook paper",
		.bottom = {
			.border_style = BB_THEME_BORDER_WOOD, .border_width = 5,
			.paper_style = BB_THEME_PAPER_RULED, .bottom_bg_mode = BB_THEME_BG_STRETCH,
			.button_style = BB_THEME_BTN_SKETCH, .highlight_style = BB_THEME_HL_MARKER,
			.rail_side_default = BB_THEME_RAIL_LEFT, .rail_labels_default = true,
			.row_height = 23, .rule_offset_y = 34
		},
		.colors = {
			.surface = C(0xD4, 0xBC, 0x88), .surface_alt = C(0xB9, 0x9B, 0x5E),
			.frame_outer = C(0x4B, 0x30, 0x1A), .frame_inner = C(0x7C, 0x54, 0x30),
			.rule_line = CA(0x5E, 0x79, 0x96, 0x66), .margin_line = CA(0xB8, 0x4B, 0x42, 0x94),
			.ink = C(0x1A, 0x10, 0x08), .ink_muted = C(0x4E, 0x39, 0x26),
			.heading = C(0x20, 0x14, 0x0B), .heading_meta = C(0x52, 0x3B, 0x26),
			.value = C(0x3E, 0x2A, 0x19), .danger = C(0xAE, 0x38, 0x2C),
			.accent = C(0xBA, 0x53, 0x44), .accent_2 = C(0xD6, 0x9C, 0x3A),
			.accent_3 = C(0x1A, 0x4E, 0x2A), .accent_4 = C(0x48, 0x62, 0x80),
			.select_fill = CA(0xE8, 0xB2, 0x38, 0xD8), .select_bar = C(0x20, 0x14, 0x0B),
			.select_text = C(0x20, 0x14, 0x0B),
			.badge_bg = C(0x20, 0x14, 0x0B), .badge_text = C(0xEC, 0xDC, 0xBA),
			.rail_bg = C(0xC9, 0xB0, 0x7B), .rail_divider = CA(0xB8, 0x4B, 0x42, 0x94),
			.btn_fill = C(0xDE, 0xC8, 0x98), .btn_fill_active = CA(0xE8, 0xB2, 0x38, 0xD8),
			.btn_border = C(0x2A, 0x1B, 0x10), .btn_ink = C(0x20, 0x14, 0x0B),
			.btn_badge_bg = C(0xD4, 0xBC, 0x88), .btn_badge_ink = C(0x20, 0x14, 0x0B),
			.pad_fill = CA(0xE6, 0xB0, 0x48, 0x96), .pad_fill_active = CA(0xF2, 0xC2, 0x5A, 0xDC),
			.pad_border = C(0x3B, 0x26, 0x13), .pad_ink = C(0x2E, 0x1D, 0x10),
			.stick_ring = C(0x35, 0x22, 0x11), .stick_knob = C(0xE8, 0xB8, 0x56),
			.slot_active = C(0xE4, 0xAF, 0x42), .slot_empty = C(0xB4, 0x9E, 0x7C),
			.photo_frame = C(0xFA, 0xF5, 0xEA), .tape_color = CA(0xCE, 0xB9, 0x8A, 0xCC),
			.cork_bg = C(0x9E, 0x72, 0x46), .veil = CA(0x10, 0x09, 0x04, 0xC8),
			.top_bg = C(0x1C, 0x11, 0x08), .top_sky_top = C(0x14, 0x0C, 0x06),
			.top_sky_bot = C(0x2E, 0x1B, 0x0E), .top_grid = C(0xD6, 0x9C, 0x3A),
			.room_light = C(0xFF, 0xD6, 0x96), .room_shade = CA(0x08, 0x03, 0x00, 0xB8),
			.play_bg = C(0x11, 0x11, 0x13), .play_line = C(0x96, 0x97, 0x9C), .play_ink = C(0xB2, 0xB3, 0xB8),
			.play_lit_fill = C(0x60, 0x4F, 0x26), .play_lit_ink = C(0xF4, 0xCE, 0x66), .play_cap = C(0x2C, 0x2D, 0x32)
		}
	},
	[BB_THEME_BASE_PSX3D] = {
		.is_builtin = true, .format = 1, .base = BB_THEME_BASE_PSX3D,
		.top_mode = BB_THEME_TOP_PSX3D_GRID, .terms = BB_THEME_TERMS_CLASSIC,
		.anim_scale = 0.0f, .display_font = true, .font = BB_THEME_FONT_CLEAN,
		.id = "psx3d", .saved_id = "psx3d", .name = "PSX3D",
		.author = "BreadBox", .version = "1.0",
		.description = "Classic midnight blue grid with instant transitions",
		.bottom = {
			.border_style = BB_THEME_BORDER_SOLID, .border_width = 2,
			.paper_style = BB_THEME_PAPER_PLAIN, .bottom_bg_mode = BB_THEME_BG_STRETCH,
			.button_style = BB_THEME_BTN_CLEAN, .highlight_style = BB_THEME_HL_BAR,
			.rail_side_default = BB_THEME_RAIL_LEFT, .rail_labels_default = true,
			.row_height = 23, .rule_offset_y = 34
		},
		.colors = {
			.surface = C(0x06, 0x09, 0x18), .surface_alt = C(0x0C, 0x12, 0x30),
			.frame_outer = C(0x1F, 0x2A, 0x5A), .frame_inner = C(0x2B, 0x3A, 0x8C),
			.rule_line = C(0x1E, 0x2A, 0x48), .margin_line = C(0x28, 0x6E, 0xE6),
			.ink = C(0xEB, 0xEE, 0xFF), .ink_muted = C(0xAA, 0xB9, 0xE6),
			.heading = C(0xEB, 0xEE, 0xFF), .heading_meta = C(0xAA, 0xB9, 0xE6),
			.value = C(0xB4, 0xC3, 0xF0), .danger = C(0xFF, 0x82, 0x82),
			.accent = C(0xE6, 0x1E, 0x3C), .accent_2 = C(0xFA, 0xCD, 0x14),
			.accent_3 = C(0x1E, 0xBE, 0x78), .accent_4 = C(0x28, 0x6E, 0xE6),
			.select_fill = CA(0x28, 0x3A, 0x82, 0xEB), .select_bar = C(0xFA, 0xCF, 0x52),
			.select_text = C(0xFF, 0xFF, 0xFF),
			.badge_bg = C(0x28, 0x6E, 0xE6), .badge_text = C(0xFF, 0xFF, 0xFF),
			.rail_bg = C(0x0C, 0x12, 0x30), .rail_divider = C(0x1F, 0x2A, 0x5A),
			.btn_fill = C(0x14, 0x1A, 0x3C), .btn_fill_active = CA(0x28, 0x3A, 0x82, 0xEB),
			.btn_border = C(0x2B, 0x3A, 0x8C), .btn_ink = C(0xEB, 0xEE, 0xFF),
			.btn_badge_bg = C(0x06, 0x09, 0x18), .btn_badge_ink = C(0xFA, 0xCF, 0x52),
			.pad_fill = CA(0x14, 0x1E, 0x4E, 0xC8), .pad_fill_active = CA(0x28, 0x3A, 0x82, 0xEC),
			.pad_border = C(0x2B, 0x3A, 0x8C), .pad_ink = C(0xEB, 0xEE, 0xFF),
			.stick_ring = C(0x2B, 0x3A, 0x8C), .stick_knob = C(0x6F, 0x86, 0xE8),
			.slot_active = C(0xFA, 0xCD, 0x14), .slot_empty = C(0x3C, 0x46, 0x78),
			.photo_frame = C(0x1E, 0x28, 0x52), .tape_color = CA(0x5A, 0xD7, 0xFF, 0xAA),
			.cork_bg = C(0x06, 0x09, 0x18), .veil = CA(0x02, 0x04, 0x10, 0xAA),
			.top_bg = C(0x06, 0x09, 0x18), .top_sky_top = C(0x0B, 0x10, 0x26),
			.top_sky_bot = C(0x2E, 0x1A, 0x47), .top_grid = C(0xFF, 0x3B, 0x9A),
			.room_light = C(0xEB, 0xEE, 0xFF), .room_shade = CA(0x00, 0x00, 0x00, 0x5A),
			.play_bg = C(0x11, 0x11, 0x13), .play_line = C(0x96, 0x97, 0x9C), .play_ink = C(0xB2, 0xB3, 0xB8),
			.play_lit_fill = C(0x60, 0x4F, 0x26), .play_lit_ink = C(0xF4, 0xCE, 0x66), .play_cap = C(0x2C, 0x2D, 0x32)
		}
	},
	[BB_THEME_BASE_SIMPLE] = {
		.is_builtin = true, .format = 1, .base = BB_THEME_BASE_SIMPLE,
		.top_mode = BB_THEME_TOP_SOLID, .terms = BB_THEME_TERMS_CLASSIC,
		.anim_scale = 1.0f, .display_font = false, .font = BB_THEME_FONT_CLEAN,
		.id = "simple", .saved_id = "simple", .name = "Simple",
		.author = "BreadBox", .version = "1.0",
		.description = "Clean flat charcoal monochrome interface",
		.bottom = {
			.border_style = BB_THEME_BORDER_NONE, .border_width = 0,
			.paper_style = BB_THEME_PAPER_PLAIN, .bottom_bg_mode = BB_THEME_BG_STRETCH,
			.button_style = BB_THEME_BTN_FLAT, .highlight_style = BB_THEME_HL_BAR,
			.rail_side_default = BB_THEME_RAIL_LEFT, .rail_labels_default = true,
			.row_height = 23, .rule_offset_y = 34
		},
		.colors = {
			.surface = C(0x10, 0x11, 0x13), .surface_alt = C(0x1A, 0x1C, 0x20),
			.frame_outer = C(0x28, 0x2B, 0x32), .frame_inner = C(0x38, 0x3D, 0x46),
			.rule_line = C(0x28, 0x2B, 0x32), .margin_line = C(0x5C, 0x60, 0x68),
			.ink = C(0xF1, 0xF2, 0xF4), .ink_muted = C(0xB9, 0xBD, 0xC5),
			.heading = C(0xF1, 0xF2, 0xF4), .heading_meta = C(0xB9, 0xBD, 0xC5),
			.value = C(0xD2, 0xD4, 0xD8), .danger = C(0xF1, 0xF2, 0xF4),
			.accent = C(0xD2, 0xD4, 0xD8), .accent_2 = C(0xB9, 0xBD, 0xC5),
			.accent_3 = C(0x8C, 0x91, 0x9A), .accent_4 = C(0x5C, 0x60, 0x68),
			.select_fill = C(0x38, 0x3D, 0x46), .select_bar = C(0xD2, 0xD4, 0xD8),
			.select_text = C(0xF1, 0xF2, 0xF4),
			.badge_bg = C(0x38, 0x3D, 0x46), .badge_text = C(0xF1, 0xF2, 0xF4),
			.rail_bg = C(0x1A, 0x1C, 0x20), .rail_divider = C(0x38, 0x3D, 0x46),
			.btn_fill = C(0x1A, 0x1C, 0x20), .btn_fill_active = C(0x38, 0x3D, 0x46),
			.btn_border = C(0x5C, 0x60, 0x68), .btn_ink = C(0xF1, 0xF2, 0xF4),
			.btn_badge_bg = C(0x10, 0x11, 0x13), .btn_badge_ink = C(0xF1, 0xF2, 0xF4),
			.pad_fill = CA(0x28, 0x2B, 0x32, 0xC8), .pad_fill_active = CA(0x46, 0x4B, 0x55, 0xEC),
			.pad_border = C(0x64, 0x64, 0x64), .pad_ink = C(0xF1, 0xF2, 0xF4),
			.stick_ring = C(0x64, 0x64, 0x64), .stick_knob = C(0xBE, 0xBE, 0xBE),
			.slot_active = C(0xD2, 0xD4, 0xD8), .slot_empty = C(0x5C, 0x60, 0x68),
			.photo_frame = C(0x28, 0x2B, 0x32), .tape_color = CA(0xB9, 0xBD, 0xC5, 0x99),
			.cork_bg = C(0x10, 0x11, 0x13), .veil = CA(0x00, 0x00, 0x00, 0xAA),
			.top_bg = C(0x10, 0x11, 0x13), .top_sky_top = C(0x10, 0x11, 0x13),
			.top_sky_bot = C(0x1A, 0x1C, 0x20), .top_grid = C(0x5C, 0x60, 0x68),
			.room_light = C(0xF1, 0xF2, 0xF4), .room_shade = CA(0x00, 0x00, 0x00, 0x5A),
			.play_bg = C(0x11, 0x11, 0x13), .play_line = C(0x96, 0x97, 0x9C), .play_ink = C(0xB2, 0xB3, 0xB8),
			.play_lit_fill = C(0x60, 0x4F, 0x26), .play_lit_ink = C(0xF4, 0xCE, 0x66), .play_cap = C(0x2C, 0x2D, 0x32)
		}
	}
};

#undef C
#undef CA

static bb_theme_pack builtin_loaded[BB_THEME_BUILTIN_COUNT];
#ifndef BB_RESIDENT_MODULE_BUILD
static bool builtins_ready;
#endif

int theme_pack_load_builtins(void);

static void ensure_builtins(void)
{
	if (!builtins_ready) theme_pack_load_builtins();
}

const bb_theme_pack *theme_pack_builtin(bb_theme_base base)
{
	ensure_builtins();
	if ((unsigned)base >= BB_THEME_BASE_COUNT) base = BB_THEME_BASE_ROOM_DAY;
	return &builtin_loaded[base];
}

void theme_pack_builtin_init(bb_theme_base base, bb_theme_pack *out)
{
	if (!out) return;
	*out = *theme_pack_builtin(base);
}

typedef struct {
	const char *key;
	size_t offset;
} color_field_map;

#define CF(name) { #name, offsetof(bb_theme_colors, name) }
static const color_field_map color_fields[] = {
	CF(surface), CF(surface_alt), CF(frame_outer), CF(frame_inner),
	CF(rule_line), CF(margin_line),
	CF(ink), CF(ink_muted), CF(heading), CF(heading_meta),
	CF(value), CF(danger), CF(accent), CF(accent_2), CF(accent_3), CF(accent_4),
	CF(select_fill), CF(select_bar), CF(select_text), CF(badge_bg), CF(badge_text),
	CF(rail_bg), CF(rail_divider), CF(btn_fill), CF(btn_fill_active),
	CF(btn_border), CF(btn_ink), CF(btn_badge_bg), CF(btn_badge_ink),
	CF(pad_fill), CF(pad_fill_active), CF(pad_border), CF(pad_ink),
	CF(stick_ring), CF(stick_knob),
	CF(slot_active), CF(slot_empty), CF(photo_frame), CF(tape_color),
	CF(cork_bg), CF(veil),
	CF(top_bg), CF(top_sky_top), CF(top_sky_bot), CF(top_grid),
	CF(room_light), CF(room_shade),
	CF(play_bg), CF(play_line), CF(play_ink), CF(play_lit_fill), CF(play_lit_ink), CF(play_cap)
};
#undef CF

static int clamp_int(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

static bool parse_bool_val(const char *val, bool *out)
{
	static const char *const word[] = { "false", "0", "no", "off", "true", "1", "yes", "on" };
	for (unsigned i = 0; i < sizeof(word) / sizeof(word[0]); i++)
		if (!ci_cmp(val, word[i])) { *out = i >= sizeof(word) / sizeof(word[0]) / 2; return true; }
	return false;
}

static bool parse_int_val(const char *val, int *out)
{
	if (!val || !val[0]) return false;
	const char *p = val;
	while (*p && tp_ascii_space((unsigned char)*p)) p++;
	bool neg = false;
	if (*p == '-') { neg = true; p++; }
	else if (*p == '+') { p++; }
	if (*p < '0' || *p > '9') return false;
	long v = 0;
	while (*p >= '0' && *p <= '9') {
		v = v * 10L + (long)(*p - '0');
		if (v > 1000000L) return false;
		p++;
	}
	while (*p && tp_ascii_space((unsigned char)*p)) p++;
	if (*p != '\0') return false;
	*out = (int)(neg ? -v : v);
	return true;
}

static bool parse_float_val(const char *val, float *out)
{
	if (!val || !val[0]) return false;
	const char *p = val;
	while (*p && tp_ascii_space((unsigned char)*p)) p++;
	bool neg = false;
	if (*p == '-') { neg = true; p++; }
	else if (*p == '+') { p++; }
	bool any = false;
	double v = 0.0;
	while (*p >= '0' && *p <= '9') {
		any = true;
		v = v * 10.0 + (double)(*p - '0');
		if (v > 1000000.0) return false;
		p++;
	}
	if (*p == '.') {
		p++;
		double scale = 0.1;
		while (*p >= '0' && *p <= '9') {
			any = true;
			v += (double)(*p - '0') * scale;
			scale *= 0.1;
			p++;
		}
	}
	if (!any) return false;
	while (*p && tp_ascii_space((unsigned char)*p)) p++;
	if (*p != '\0') return false;
	*out = (float)(neg ? -v : v);
	return true;
}

static bool parse_base_enum(const char *val, bb_theme_base *out)
{
	if (!ci_cmp(val, "room-day") || !ci_cmp(val, "day")) { *out = BB_THEME_BASE_ROOM_DAY; return true; }
	if (!ci_cmp(val, "room-night") || !ci_cmp(val, "night")) { *out = BB_THEME_BASE_ROOM_NIGHT; return true; }
	if (!ci_cmp(val, "psx3d")) { *out = BB_THEME_BASE_PSX3D; return true; }
	if (!ci_cmp(val, "simple")) { *out = BB_THEME_BASE_SIMPLE; return true; }
	return false;
}

enum { SEC_NONE = 0, SEC_THEME, SEC_BOTTOM, SEC_COLORS, SEC_OTHER };

static char *trim_span(char *s)
{
	while (*s && tp_ascii_space((unsigned char)*s)) s++;
	size_t n = strlen(s);
	while (n > 0 && tp_ascii_space((unsigned char)s[n - 1])) s[--n] = '\0';
	return s;
}

static void strip_inline_comment(char *val)
{
	for (size_t i = 0; val[i]; i++) {
		if ((val[i] == '#' || val[i] == ';') && i > 0 && tp_ascii_space((unsigned char)val[i - 1])) {
			val[i] = '\0';
			break;
		}
	}
	size_t n = strlen(val);
	while (n > 0 && tp_ascii_space((unsigned char)val[n - 1])) val[--n] = '\0';
}

static int parse_section_header(char *line)
{
	char *close = strchr(line + 1, ']');
	if (!close) return SEC_OTHER;
	*close = '\0';
	char *name = trim_span(line + 1);
	if (!ci_cmp(name, "theme")) return SEC_THEME;
	if (!ci_cmp(name, "bottom")) return SEC_BOTTOM;
	if (!ci_cmp(name, "colors")) return SEC_COLORS;
	return SEC_OTHER;
}

static void apply_theme_key(bb_theme_pack *p, const char *k, const char *v)
{
	if (!ci_cmp(k, "name")) copy_utf8(p->name, sizeof(p->name), v);
	else if (!ci_cmp(k, "author")) copy_utf8(p->author, sizeof(p->author), v);
	else if (!ci_cmp(k, "version")) copy_utf8(p->version, sizeof(p->version), v);
	else if (!ci_cmp(k, "description")) copy_utf8(p->description, sizeof(p->description), v);
	else if (!ci_cmp(k, "top_mode")) {
		if (!ci_cmp(v, "room")) p->top_mode = BB_THEME_TOP_ROOM;
		else if (!ci_cmp(v, "psx3d_grid")) p->top_mode = BB_THEME_TOP_PSX3D_GRID;
		else if (!ci_cmp(v, "backdrop")) p->top_mode = BB_THEME_TOP_BACKDROP;
		else if (!ci_cmp(v, "solid")) p->top_mode = BB_THEME_TOP_SOLID;
	} else if (!ci_cmp(k, "terms")) {
		if (!ci_cmp(v, "notebook")) p->terms = BB_THEME_TERMS_NOTEBOOK;
		else if (!ci_cmp(v, "classic")) p->terms = BB_THEME_TERMS_CLASSIC;
	} else if (!ci_cmp(k, "anim_scale")) {
		float f = 0.0f;
		if (parse_float_val(v, &f)) p->anim_scale = f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
	} else if (!ci_cmp(k, "display_font")) {
		bool b = false;
		if (parse_bool_val(v, &b)) p->display_font = b;
	} else if (!ci_cmp(k, "font")) {
		if (!ci_cmp(v, "hand")) p->font = BB_THEME_FONT_HAND;
		else if (!ci_cmp(v, "clean")) p->font = BB_THEME_FONT_CLEAN;
		else if (!ci_cmp(v, "custom")) p->font = BB_THEME_FONT_CUSTOM;
	}
}

static void apply_bottom_key(bb_theme_bottom *b, const char *k, const char *v)
{
	int iv = 0;
	bool bv = false;
	if (!ci_cmp(k, "border_style")) {
		if (!ci_cmp(v, "wood")) b->border_style = BB_THEME_BORDER_WOOD;
		else if (!ci_cmp(v, "solid")) b->border_style = BB_THEME_BORDER_SOLID;
		else if (!ci_cmp(v, "double")) b->border_style = BB_THEME_BORDER_DOUBLE;
		else if (!ci_cmp(v, "image")) b->border_style = BB_THEME_BORDER_IMAGE;
		else if (!ci_cmp(v, "none")) b->border_style = BB_THEME_BORDER_NONE;
	} else if (!ci_cmp(k, "border_width")) {
		if (parse_int_val(v, &iv)) b->border_width = clamp_int(iv, BB_THEME_BORDER_W_MIN, BB_THEME_BORDER_W_MAX);
	} else if (!ci_cmp(k, "paper_style")) {
		if (!ci_cmp(v, "ruled")) b->paper_style = BB_THEME_PAPER_RULED;
		else if (!ci_cmp(v, "grid")) b->paper_style = BB_THEME_PAPER_GRID;
		else if (!ci_cmp(v, "dots")) b->paper_style = BB_THEME_PAPER_DOTS;
		else if (!ci_cmp(v, "plain")) b->paper_style = BB_THEME_PAPER_PLAIN;
		else if (!ci_cmp(v, "image")) b->paper_style = BB_THEME_PAPER_IMAGE;
	} else if (!ci_cmp(k, "bottom_bg_mode")) {
		if (!ci_cmp(v, "stretch")) b->bottom_bg_mode = BB_THEME_BG_STRETCH;
		else if (!ci_cmp(v, "tile")) b->bottom_bg_mode = BB_THEME_BG_TILE;
	} else if (!ci_cmp(k, "button_style")) {
		if (!ci_cmp(v, "sketch")) b->button_style = BB_THEME_BTN_SKETCH;
		else if (!ci_cmp(v, "clean")) b->button_style = BB_THEME_BTN_CLEAN;
		else if (!ci_cmp(v, "pill")) b->button_style = BB_THEME_BTN_PILL;
		else if (!ci_cmp(v, "flat")) b->button_style = BB_THEME_BTN_FLAT;
	} else if (!ci_cmp(k, "highlight_style")) {
		if (!ci_cmp(v, "marker")) b->highlight_style = BB_THEME_HL_MARKER;
		else if (!ci_cmp(v, "bar")) b->highlight_style = BB_THEME_HL_BAR;
		else if (!ci_cmp(v, "glow")) b->highlight_style = BB_THEME_HL_GLOW;
		else if (!ci_cmp(v, "outline")) b->highlight_style = BB_THEME_HL_OUTLINE;
	} else if (!ci_cmp(k, "rail_side_default")) {
		if (!ci_cmp(v, "left")) b->rail_side_default = BB_THEME_RAIL_LEFT;
		else if (!ci_cmp(v, "right")) b->rail_side_default = BB_THEME_RAIL_RIGHT;
	} else if (!ci_cmp(k, "rail_labels_default")) {
		if (parse_bool_val(v, &bv)) b->rail_labels_default = bv;
	} else if (!ci_cmp(k, "row_height")) {
		if (parse_int_val(v, &iv)) b->row_height = clamp_int(iv, BB_THEME_ROW_H_MIN, BB_THEME_ROW_H_MAX);
	} else if (!ci_cmp(k, "rule_offset_y")) {
		if (parse_int_val(v, &iv)) b->rule_offset_y = clamp_int(iv, BB_THEME_RULE_Y_MIN, BB_THEME_RULE_Y_MAX);
	}
}

static void apply_color_key(bb_theme_colors *c, const char *k, const char *v)
{
	uint32_t col = 0;
	if (!theme_pack_parse_color(v, &col)) return;
	for (size_t i = 0; i < sizeof(color_fields) / sizeof(color_fields[0]); i++) {
		if (!ci_cmp(k, color_fields[i].key)) {
			uint32_t *dst = (uint32_t *)((uint8_t *)c + color_fields[i].offset);
			*dst = col;
			return;
		}
	}
}

typedef void (*ini_kv_fn)(int sec, const char *k, const char *v, void *ud);

static void walk_ini(const char *text, size_t len, ini_kv_fn cb, void *ud)
{
	int sec = SEC_NONE;
	size_t pos = 0;
	if (len >= 3 && (unsigned char)text[0] == 0xEFu &&
	    (unsigned char)text[1] == 0xBBu && (unsigned char)text[2] == 0xBFu)
		pos = 3;
	char buf[512];
	while (pos < len) {
		size_t start = pos;
		while (pos < len && text[pos] != '\n') pos++;
		size_t llen = pos - start;
		if (pos < len && text[pos] == '\n') pos++;
		if (llen > 0 && text[start + llen - 1] == '\r') llen--;
		if (llen >= sizeof(buf)) llen = sizeof(buf) - 1;
		memcpy(buf, text + start, llen);
		buf[llen] = '\0';
		char *line = trim_span(buf);
		if (!line[0] || line[0] == '#' || line[0] == ';') continue;
		if (line[0] == '[') {
			sec = parse_section_header(line);
			continue;
		}
		char *eq = strchr(line, '=');
		if (!eq) continue;
		*eq = '\0';
		char *k = trim_span(line);
		char *v = trim_span(eq + 1);
		strip_inline_comment(v);
		if (k[0]) cb(sec, k, v, ud);
	}
}

typedef struct {
	bb_theme_base base;
	bool bad_format;
} ini_pass1_ctx;

static void pass1_cb(int sec, const char *k, const char *v, void *ud)
{
	ini_pass1_ctx *ctx = ud;
	if (sec != SEC_THEME) return;
	if (!ci_cmp(k, "base")) {
		bb_theme_base b = BB_THEME_BASE_ROOM_DAY;
		if (parse_base_enum(v, &b)) ctx->base = b;
	} else if (!ci_cmp(k, "format")) {
		int fmt = 0;
		if (!parse_int_val(v, &fmt) || fmt != 1) ctx->bad_format = true;
	}
}

static void pass2_cb(int sec, const char *k, const char *v, void *ud)
{
	bb_theme_pack *p = ud;
	if (sec == SEC_THEME) apply_theme_key(p, k, v);
	else if (sec == SEC_BOTTOM) apply_bottom_key(&p->bottom, k, v);
	else if (sec == SEC_COLORS) apply_color_key(&p->colors, k, v);
}

static bool parse_ini_internal(const char *text, size_t len, const char *folder_id,
                               bool allow_builtin, bb_theme_pack *out,
                               char *err, size_t err_cap)
{
	if (!text || !out) { set_err(err, err_cap, "null argument"); return false; }
	if (!theme_pack_valid_id(folder_id)) { set_err(err, err_cap, "invalid theme id"); return false; }
	if (!allow_builtin && theme_pack_is_reserved_id(folder_id)) { set_err(err, err_cap, "reserved built-in theme id"); return false; }
	if (len == 0 || len > BB_THEME_INI_MAX_BYTES) { set_err(err, err_cap, "theme.ini empty or exceeds 16 KiB"); return false; }
	if (memchr(text, '\0', len) != NULL) { set_err(err, err_cap, "theme.ini contains NUL bytes"); return false; }

	ini_pass1_ctx p1 = { .base = BB_THEME_BASE_ROOM_DAY, .bad_format = false };
	walk_ini(text, len, pass1_cb, &p1);
	if (p1.bad_format) { set_err(err, err_cap, "unsupported theme format version"); return false; }

	if (allow_builtin) *out = builtin_fallback[p1.base];
	else theme_pack_builtin_init(p1.base, out);
	out->is_builtin = allow_builtin;
	out->format = 1;
	out->base = p1.base;
	copy_utf8(out->id, sizeof(out->id), folder_id);
	if (!allow_builtin) tp_snprintf(out->saved_id, sizeof(out->saved_id), "sd:%s", out->id);
	out->name[0] = '\0';
	out->author[0] = '\0';
	out->version[0] = '\0';
	out->description[0] = '\0';
	out->dir[0] = '\0';
	out->asset_mask = 0;

	walk_ini(text, len, pass2_cb, out);
	if (!out->name[0]) { set_err(err, err_cap, "missing required [theme] name"); return false; }
	return true;
}

bool theme_pack_parse_ini(const char *text, size_t len, const char *folder_id,
                          bb_theme_pack *out, char *err, size_t err_cap)
{
	return parse_ini_internal(text, len, folder_id, false, out, err, err_cap);
}

static const char *const asset_relpaths[BB_THEME_ASSET_COUNT] = {
	[BB_THEME_ASSET_PREVIEW] = "preview.png",
	[BB_THEME_ASSET_BOTTOM_BG] = "assets/bottom_bg.png",
	[BB_THEME_ASSET_TOP_BG] = "assets/top_bg.png",
	[BB_THEME_ASSET_BORDER] = "assets/border.png",
	[BB_THEME_ASSET_RAIL_BG] = "assets/rail_bg.png",
	[BB_THEME_ASSET_BTN_FRAME] = "assets/btn_frame.png",
	[BB_THEME_ASSET_BTN_FRAME_ACTIVE] = "assets/btn_frame_active.png",
	[BB_THEME_ASSET_ICONS_DIR] = "assets/icons",
	[BB_THEME_ASSET_SKETCHES_DIR] = "assets/sketches",
	[BB_THEME_ASSET_SFX_MOVE] = "sounds/move.wav",
	[BB_THEME_ASSET_SFX_CONFIRM] = "sounds/confirm.wav",
	[BB_THEME_ASSET_SFX_BACK] = "sounds/back.wav",
	[BB_THEME_ASSET_SFX_PAGE] = "sounds/page.wav",
	[BB_THEME_ASSET_SFX_LAUNCH] = "sounds/launch.wav",
	[BB_THEME_ASSET_FONT] = "assets/font.bcfnt",
	[BB_THEME_ASSET_ROOM_BBR] = "assets/room.bbr",
	[BB_THEME_ASSET_POSTER] = "assets/poster.png",
	[BB_THEME_ASSET_PROPS_BBR] = "assets/props.bbr"
};

static const char *const sfx_names[BB_THEME_SFX_COUNT] = {
	[BB_THEME_SFX_MOVE] = "move.wav",
	[BB_THEME_SFX_CONFIRM] = "confirm.wav",
	[BB_THEME_SFX_BACK] = "back.wav",
	[BB_THEME_SFX_PAGE] = "page.wav",
	[BB_THEME_SFX_LAUNCH] = "launch.wav"
};

const char *theme_pack_sfx_filename(bb_theme_sfx_kind kind)
{
	if ((unsigned)kind >= BB_THEME_SFX_COUNT) return NULL;
	return sfx_names[kind];
}

const char *theme_pack_room_style_id(const bb_theme_pack *pack)
{
	if (!pack) return "day";
	if (pack->is_builtin) return pack->saved_id;
	return pack->base == BB_THEME_BASE_ROOM_NIGHT ? "night" : "day";
}

bool theme_pack_has_asset(const bb_theme_pack *pack, bb_theme_asset_kind kind)
{
	if (!pack || (unsigned)kind >= BB_THEME_ASSET_COUNT) return false;
	return (pack->asset_mask & (1u << kind)) != 0;
}

bool theme_pack_asset_path(const bb_theme_pack *pack, bb_theme_asset_kind kind,
                           char *out, size_t cap)
{
	if (!pack || !pack->dir[0] || !out || !cap) return false;
	if ((unsigned)kind >= BB_THEME_ASSET_COUNT) return false;
	int n = tp_snprintf(out, cap, "%s/%s", pack->dir, asset_relpaths[kind]);
	return n > 0 && (size_t)n < cap;
}

bool theme_pack_icon_path(const bb_theme_pack *pack, const char *icon_name,
                          char *out, size_t cap)
{
	if (!pack || !pack->dir[0] || !out || !cap) return false;
	if (!theme_pack_valid_id(icon_name)) return false;
	int n = tp_snprintf(out, cap, "%s/assets/icons/%s.png", pack->dir, icon_name);
	return n > 0 && (size_t)n < cap;
}

bool theme_pack_sketch_path(const bb_theme_pack *pack, const char *model_name,
                            char *out, size_t cap)
{
	if (!out || !cap || !theme_pack_valid_id(model_name)) return false;
	if (pack && pack->dir[0]) {
		char sd_path[BB_THEME_PATH_MAX];
		int n = tp_snprintf(sd_path, sizeof(sd_path), "%s/assets/sketches/%s.png", pack->dir, model_name);
		if (n > 0 && (size_t)n < sizeof(sd_path) && tp_reg_size(sd_path) >= 0L) {
			copy_utf8(out, cap, sd_path);
			return true;
		}
	}
	int n = tp_snprintf(out, cap, "romfs:/sketches/%s.png", model_name);
	return n > 0 && (size_t)n < cap;
}

bool theme_pack_sound_path(const bb_theme_pack *pack, bb_theme_sfx_kind kind,
                           char *out, size_t cap)
{
	if ((unsigned)kind >= BB_THEME_SFX_COUNT) return false;
	return theme_pack_asset_path(pack, (bb_theme_asset_kind)(BB_THEME_ASSET_SFX_MOVE + kind), out, cap);
}

static bool validate_bbr_file(const char *path, size_t max_bytes)
{
	long rsz = tp_reg_size(path);
	if (rsz < 32L || (size_t)rsz > max_bytes) return false;
	FILE *f = tp_fopen(path, "rb");
	if (!f) return false;
	char magic[4];
	size_t got = tp_fread(magic, 1, sizeof(magic), f);
	tp_fclose(f);
	return got == 4 && memcmp(magic, "BBR1", 4) == 0;
}

static bool validate_png_header(const char *path, size_t max_bytes, uint32_t max_w, uint32_t max_h)
{
	static const uint8_t sig[8] = { 0x89u, 'P', 'N', 'G', 0x0Du, 0x0Au, 0x1Au, 0x0Au };
	long rsz = tp_reg_size(path);
	if (rsz < 33L || (size_t)rsz > max_bytes) return false;
	FILE *f = tp_fopen(path, "rb");
	if (!f) return false;
	uint8_t hdr[24];
	size_t got = tp_fread(hdr, 1, sizeof(hdr), f);
	tp_fclose(f);
	if (got != sizeof(hdr) || memcmp(hdr, sig, sizeof(sig)) != 0 || memcmp(hdr + 12, "IHDR", 4) != 0)
		return false;
	uint32_t w = ((uint32_t)hdr[16] << 24) | ((uint32_t)hdr[17] << 16) | ((uint32_t)hdr[18] << 8) | hdr[19];
	uint32_t h = ((uint32_t)hdr[20] << 24) | ((uint32_t)hdr[21] << 16) | ((uint32_t)hdr[22] << 8) | hdr[23];
	return w > 0 && h > 0 && w <= max_w && h <= max_h;
}

bool theme_pack_font_path(const bb_theme_pack *pack, char *out, size_t cap)
{
	if (!out || !cap) return false;
	out[0] = '\0';
	/* The path only: the loader reads the file once and checks those same bytes (theme_assets.c), so a probe here
	 * would read it a second time. */
	char cand[BB_THEME_PATH_MAX];
	if (pack && theme_pack_has_asset(pack, BB_THEME_ASSET_FONT) &&
	    theme_pack_asset_path(pack, BB_THEME_ASSET_FONT, cand, sizeof(cand))) {
		copy_utf8(out, cap, cand);
		return true;
	}
	return false;
}

bool theme_pack_room_path(const bb_theme_pack *pack, char *out, size_t cap)
{
	if (!out || !cap) return false;
	if (pack && pack->top_mode == BB_THEME_TOP_ROOM &&
	    theme_pack_has_asset(pack, BB_THEME_ASSET_ROOM_BBR)) {
		char cand[BB_THEME_PATH_MAX];
		if (theme_pack_asset_path(pack, BB_THEME_ASSET_ROOM_BBR, cand, sizeof(cand)) &&
		    validate_bbr_file(cand, BB_THEME_CAP_ROOM_BBR_FILE)) {
			copy_utf8(out, cap, cand);
			return true;
		}
	}
	int n = tp_snprintf(out, cap, "romfs:/room/room.bbr");
	return n > 0 && (size_t)n < cap;
}

bool theme_pack_poster_path(const bb_theme_pack *pack, char *out, size_t cap)
{
	if (!out || !cap) return false;
	out[0] = '\0';
	if (pack && theme_pack_has_asset(pack, BB_THEME_ASSET_POSTER)) {
		char cand[BB_THEME_PATH_MAX];
		if (theme_pack_asset_path(pack, BB_THEME_ASSET_POSTER, cand, sizeof(cand)) &&
		    validate_png_header(cand, BB_THEME_CAP_POSTER_FILE, BB_THEME_CAP_POSTER_W, BB_THEME_CAP_POSTER_H)) {
			copy_utf8(out, cap, cand);
			return true;
		}
	}
	return false;
}

bool theme_pack_props_path(const bb_theme_pack *pack, char *out, size_t cap)
{
	if (!out || !cap) return false;
	if (pack && pack->top_mode == BB_THEME_TOP_ROOM &&
	    theme_pack_has_asset(pack, BB_THEME_ASSET_PROPS_BBR)) {
		char cand[BB_THEME_PATH_MAX];
		if (theme_pack_asset_path(pack, BB_THEME_ASSET_PROPS_BBR, cand, sizeof(cand)) &&
		    validate_bbr_file(cand, BB_THEME_CAP_ROOM_BBR_FILE)) {
			copy_utf8(out, cap, cand);
			return true;
		}
	}
	int n = tp_snprintf(out, cap, "romfs:/room/props.bbr");
	return n > 0 && (size_t)n < cap;
}

static void probe_pack_assets(bb_theme_pack *pack)
{
	pack->asset_mask = 0;
	if (!pack->dir[0]) return;
	char path[BB_THEME_PATH_MAX];
	for (int i = 0; i < BB_THEME_ASSET_COUNT; i++) {
		if (!theme_pack_asset_path(pack, (bb_theme_asset_kind)i, path, sizeof(path))) continue;
		bool want_dir = (i == BB_THEME_ASSET_ICONS_DIR || i == BB_THEME_ASSET_SKETCHES_DIR);
		if (want_dir ? tp_is_dir(path) : (tp_reg_size(path) >= 0L))
			pack->asset_mask |= (1u << i);
	}
}

static bool load_dir_internal(const char *dir_path, const char *folder_id,
                              bool allow_builtin, bb_theme_pack *out,
                              char *err, size_t err_cap)
{
	if (!dir_path || !dir_path[0] || !out) { set_err(err, err_cap, "missing folder path"); return false; }
	if (!theme_pack_valid_id(folder_id)) { set_err(err, err_cap, "invalid folder id"); return false; }
	if (!allow_builtin && theme_pack_is_reserved_id(folder_id)) { set_err(err, err_cap, "reserved theme id"); return false; }

	char ini_path[BB_THEME_PATH_MAX + 16];
	int n = tp_snprintf(ini_path, sizeof(ini_path), "%s/theme.ini", dir_path);
	if (n <= 0 || (size_t)n >= sizeof(ini_path)) { set_err(err, err_cap, "theme path too long"); return false; }

	long rsz = tp_reg_size(ini_path);
	if (rsz < 0L) {
		set_err(err, err_cap, "missing theme.ini");
		return false;
	}
	if (rsz == 0L || rsz > BB_THEME_INI_MAX_BYTES) {
		set_err(err, err_cap, "theme.ini size out of bounds");
		return false;
	}

	FILE *f = tp_fopen(ini_path, "rb");
	if (!f) { set_err(err, err_cap, "cannot open theme.ini"); return false; }
	size_t fsize = (size_t)rsz;
	char *buf = tp_malloc(fsize + 1);
	if (!buf) { tp_fclose(f); set_err(err, err_cap, "out of memory"); return false; }
	size_t got = tp_fread(buf, 1, fsize, f);
	tp_fclose(f);
	if (got != fsize) { tp_free(buf); set_err(err, err_cap, "short read on theme.ini"); return false; }
	buf[fsize] = '\0';

	bool ok = parse_ini_internal(buf, fsize, folder_id, allow_builtin, out, err, err_cap);
	tp_free(buf);
	if (!ok) return false;
	copy_utf8(out->dir, sizeof(out->dir), dir_path);
	probe_pack_assets(out);
	return true;
}

bool theme_pack_load_dir(const char *dir_path, const char *folder_id,
                         bb_theme_pack *out, char *err, size_t err_cap)
{
	return load_dir_internal(dir_path, folder_id, false, out, err, err_cap);
}

int theme_pack_load_builtins_dir(const char *root_dir)
{
	static const char *const ids[BB_THEME_BUILTIN_COUNT] = {
		"room-day", "room-night", "psx3d", "simple"
	};
	static const char *const saved_ids[BB_THEME_BUILTIN_COUNT] = {
		"day", "night", "psx3d", "simple"
	};
	int loaded = 0;
	for (int i = 0; i < BB_THEME_BUILTIN_COUNT; i++) {
		builtin_loaded[i] = builtin_fallback[i];
		if (!root_dir || !root_dir[0]) continue;
		char sub[BB_THEME_PATH_MAX];
		int n = tp_snprintf(sub, sizeof(sub), "%s/%s", root_dir, ids[i]);
		if (n <= 0 || (size_t)n >= sizeof(sub)) continue;
		bb_theme_pack tmp;
		char err[96] = {0};
		if (load_dir_internal(sub, ids[i], true, &tmp, err, sizeof(err))) {
			tmp.is_builtin = true;
			tmp.base = (bb_theme_base)i;
			copy_utf8(tmp.id, sizeof(tmp.id), ids[i]);
			copy_utf8(tmp.saved_id, sizeof(tmp.saved_id), saved_ids[i]);
			builtin_loaded[i] = tmp;
			loaded++;
		}
	}
	builtins_ready = true;
	return loaded;
}

int theme_pack_load_builtins(void)
{
	return theme_pack_load_builtins_dir("romfs:/themes");
}

void theme_pack_reset_builtins(void)
{
	builtins_ready = false;
}

typedef struct {
	int count;
	bb_theme_pack packs[BB_THEME_MAX_SD];
} sd_theme_registry;

static sd_theme_registry *sd_reg;
static uint32_t sd_reg_gen;

static int cmp_sd_pack(const bb_theme_pack *pa, const bb_theme_pack *pb)
{
	int c = ci_cmp(pa->name, pb->name);
	return c != 0 ? c : strcmp(pa->id, pb->id);
}

static void sort_sd_packs(bb_theme_pack *packs, int count)
{
	for (int i = 1; i < count; i++) {
		bb_theme_pack key = packs[i];
		int j = i - 1;
		while (j >= 0 && cmp_sd_pack(&packs[j], &key) > 0) {
			packs[j + 1] = packs[j];
			j--;
		}
		packs[j + 1] = key;
	}
}

static bool sd_reg_has_id(const sd_theme_registry *reg, const char *id)
{
	for (int i = 0; i < reg->count; i++) {
		if (!strcmp(reg->packs[i].id, id)) return true;
	}
	return false;
}

static void *dropins_ptr;   /* the standalone Fonts/ and Icons/ lists (dropin_registry below) */

static void clear_sd_themes(void)
{
	tp_free(sd_reg);
	sd_reg = NULL;
	sd_reg_gen++;
}

/* Everything the SD card gave: the themes and the standalone drop-ins (a rescan builds them again). */
void theme_pack_registry_clear(void)
{
	clear_sd_themes();
	tp_free(dropins_ptr);
	dropins_ptr = NULL;
}

int theme_pack_scan_dirs(const char *const *dirs, int dir_count)
{
	clear_sd_themes();
	if (!dirs || dir_count <= 0) return 0;

	sd_theme_registry *reg = tp_calloc(1, sizeof(*reg));
	if (!reg) return 0;

	for (int d = 0; d < dir_count && reg->count < BB_THEME_MAX_SD; d++) {
		if (!dirs[d] || !dirs[d][0]) continue;
		void *dp = tp_dir_open(dirs[d]);
		if (!dp) continue;
		const char *name;
		while ((name = tp_dir_next(dp)) != NULL && reg->count < BB_THEME_MAX_SD) {
			if (!strcmp(name, ".") || !strcmp(name, "..")) continue;
			char sub[BB_THEME_PATH_MAX];
			int n = tp_snprintf(sub, sizeof(sub), "%s/%s", dirs[d], name);
			if (n <= 0 || (size_t)n >= sizeof(sub)) continue;
			if (!tp_is_dir(sub)) continue;
			if (!theme_pack_valid_id(name) || theme_pack_is_reserved_id(name)) {
				pack_log("skipping invalid or reserved theme folder", name, NULL);
				continue;
			}
			if (sd_reg_has_id(reg, name)) continue;
			char err[96] = {0};
			if (!theme_pack_load_dir(sub, name, &reg->packs[reg->count], err, sizeof(err))) {
				pack_log("skipping malformed theme", name, err);
				continue;
			}
			reg->count++;
		}
		tp_dir_close(dp);
	}

	if (reg->count == 0) {
		tp_free(reg);
		return 0;
	}
	sort_sd_packs(reg->packs, reg->count);
	sd_reg = reg;
	sd_reg_gen++;
	return reg->count;
}

/* Standalone drop-ins (no theme.ini): <name>.bcfnt in the fonts folder, <pack>/<icon>.png in the icons folder.
 * Names are kept sorted (ci), at most BB_CUSTOMIZE_DROPIN_MAX of each: the alphabetically first ones. */
typedef struct {
	char fonts_dir[BB_THEME_PATH_MAX], icons_dir[BB_THEME_PATH_MAX];
	int nfonts, npacks;
	char fonts[BB_CUSTOMIZE_DROPIN_MAX][BB_CUSTOMIZE_NAME_MAX + 1];
	char packs[BB_CUSTOMIZE_DROPIN_MAX][BB_CUSTOMIZE_NAME_MAX + 1];
} dropin_registry;

#define dropins ((dropin_registry *)dropins_ptr)

static void dropin_add(char (*names)[BB_CUSTOMIZE_NAME_MAX + 1], int *count, const char *name)
{
	int at = 0;
	while (at < *count && ci_cmp(names[at], name) < 0) at++;
	if (at < *count && !ci_cmp(names[at], name)) return;
	if (at >= BB_CUSTOMIZE_DROPIN_MAX) return;
	int last = *count < BB_CUSTOMIZE_DROPIN_MAX ? *count : BB_CUSTOMIZE_DROPIN_MAX - 1;
	memmove(names[at + 1], names[at], (size_t)(last - at) * sizeof(names[0]));
	copy_utf8(names[at], sizeof(names[0]), name);
	if (*count < BB_CUSTOMIZE_DROPIN_MAX) (*count)++;
}

/* name ends in ext (ci); *stem gets the rest. */
static bool dropin_stem(const char *name, const char *ext, char *stem, size_t cap)
{
	size_t n = strlen(name), e = strlen(ext);
	if (n <= e || n - e >= cap || ci_cmp(name + n - e, ext)) return false;
	memcpy(stem, name, n - e);
	stem[n - e] = '\0';
	return bb_customize_name_ok(stem);
}

static void scan_dropin_fonts(dropin_registry *reg)
{
	void *dp = reg->fonts_dir[0] ? tp_dir_open(reg->fonts_dir) : NULL;
	if (!dp) return;
	const char *name;
	while ((name = tp_dir_next(dp)) != NULL) {
		char stem[BB_CUSTOMIZE_NAME_MAX + 1], path[BB_THEME_PATH_MAX];
		if (!dropin_stem(name, ".bcfnt", stem, sizeof(stem))) continue;
		int n = tp_snprintf(path, sizeof(path), "%s/%s", reg->fonts_dir, name);
		if (n <= 0 || (size_t)n >= sizeof(path)) continue;
		long sz = tp_is_symlink(path) ? -1L : tp_reg_size(path);
		if (sz < 84L || (unsigned long)sz > BB_THEME_CAP_FONT_FILE || !tp_font_probe(path)) {
			pack_log("skipping invalid font", name, NULL);
			continue;
		}
		dropin_add(reg->fonts, &reg->nfonts, stem);
	}
	tp_dir_close(dp);
}

/* A folder is an icon pack when it holds at least one small .png. */
static bool dropin_has_png(const char *dir)
{
	void *dp = tp_dir_open(dir);
	if (!dp) return false;
	bool found = false;
	const char *name;
	while (!found && (name = tp_dir_next(dp)) != NULL) {
		char stem[BB_THEME_NAME_MAX + 1], path[BB_THEME_PATH_MAX];
		if (!dropin_stem(name, ".png", stem, sizeof(stem))) continue;
		int n = tp_snprintf(path, sizeof(path), "%s/%s", dir, name);
		long sz = (n > 0 && (size_t)n < sizeof(path) && !tp_is_symlink(path)) ? tp_reg_size(path) : -1L;
		found = sz > 0L && (unsigned long)sz <= 32ul * 1024ul;   /* BB_THEME_CAP_ICON_FILE */
	}
	tp_dir_close(dp);
	return found;
}

static void scan_dropin_icons(dropin_registry *reg)
{
	void *dp = reg->icons_dir[0] ? tp_dir_open(reg->icons_dir) : NULL;
	if (!dp) return;
	const char *name;
	while ((name = tp_dir_next(dp)) != NULL) {
		char path[BB_THEME_PATH_MAX];
		if (!bb_customize_name_ok(name)) continue;
		int n = tp_snprintf(path, sizeof(path), "%s/%s", reg->icons_dir, name);
		if (n <= 0 || (size_t)n >= sizeof(path) || !tp_is_dir(path) || tp_is_symlink(path) || !dropin_has_png(path)) continue;
		dropin_add(reg->packs, &reg->npacks, name);
	}
	tp_dir_close(dp);
}

/* Rescans both folders (NULL or empty: none). Returns fonts + icon packs found. */
int theme_pack_scan_extras(const char *fonts_dir, const char *icons_dir)
{
	tp_free(dropins_ptr);
	dropins_ptr = NULL;
	sd_reg_gen++;   /* a loaded font or icon atlas is checked again */
	dropin_registry *reg = tp_calloc(1, sizeof(*reg));
	if (!reg) return 0;
	copy_utf8(reg->fonts_dir, sizeof(reg->fonts_dir), fonts_dir);
	copy_utf8(reg->icons_dir, sizeof(reg->icons_dir), icons_dir);
	scan_dropin_fonts(reg);
	scan_dropin_icons(reg);
	dropins_ptr = reg;
	return reg->nfonts + reg->npacks;
}

int theme_pack_sd_font_count(void) { return dropins ? dropins->nfonts : 0; }
const char *theme_pack_sd_font_name(int i)
{
	return dropins && i >= 0 && i < dropins->nfonts ? dropins->fonts[i] : NULL;
}
int theme_pack_sd_icons_count(void) { return dropins ? dropins->npacks : 0; }
const char *theme_pack_sd_icons_name(int i)
{
	return dropins && i >= 0 && i < dropins->npacks ? dropins->packs[i] : NULL;
}

static const char *dropin_find(char (*names)[BB_CUSTOMIZE_NAME_MAX + 1], int count, const char *name)
{
	for (int i = 0; name && i < count; i++)
		if (!ci_cmp(names[i], name)) return names[i];
	return NULL;
}

/* The path of a scanned font / icon, or false when the name was not found at the last scan. */
bool theme_pack_sd_font_path(const char *name, char *out, size_t cap)
{
	const char *own = dropins ? dropin_find(dropins->fonts, dropins->nfonts, name) : NULL;
	if (!own || !out || !cap) return false;
	int n = tp_snprintf(out, cap, "%s/%s.bcfnt", dropins->fonts_dir, own);
	return n > 0 && (size_t)n < cap;
}
bool theme_pack_sd_icon_path(const char *pack, const char *icon_name, char *out, size_t cap)
{
	const char *own = dropins ? dropin_find(dropins->packs, dropins->npacks, pack) : NULL;
	if (!own || !out || !cap || !theme_pack_valid_id(icon_name)) return false;
	int n = tp_snprintf(out, cap, "%s/%s/%s.png", dropins->icons_dir, own, icon_name);
	return n > 0 && (size_t)n < cap;
}

int theme_pack_scan_sd(void)
{
	ensure_builtins();
	static const char *const dirs[] = { BBP_THEMES_DIR };
	int themes = theme_pack_scan_dirs(dirs, 1);
	theme_pack_scan_extras(BBP_FONTS_DIR, BBP_ICONS_DIR);
	return themes;
}

int theme_pack_sd_count(void)
{
	return sd_reg ? sd_reg->count : 0;
}

uint32_t theme_pack_sd_generation(void)
{
	return sd_reg_gen;
}

const bb_theme_pack *theme_pack_sd_get(int sd_index)
{
	if (!sd_reg || sd_index < 0 || sd_index >= sd_reg->count) return NULL;
	return &sd_reg->packs[sd_index];
}

int theme_pack_sd_find(const char *saved_or_raw_id)
{
	if (!sd_reg || !saved_or_raw_id || !saved_or_raw_id[0]) return -1;
	const char *raw = saved_or_raw_id;
	if (!strncmp(raw, "sd:", 3)) raw += 3;
	for (int i = 0; i < sd_reg->count; i++) {
		if (!strcmp(sd_reg->packs[i].id, raw)) return i;
	}
	return -1;
}

int theme_pack_count(void)
{
	return BB_THEME_BUILTIN_COUNT + theme_pack_sd_count();
}

const bb_theme_pack *theme_pack_get(int index)
{
	ensure_builtins();
	if (index >= 0 && index < BB_THEME_BUILTIN_COUNT)
		return &builtin_loaded[index];
	int sd_idx = index - BB_THEME_BUILTIN_COUNT;
	if (sd_reg && sd_idx >= 0 && sd_idx < sd_reg->count)
		return &sd_reg->packs[sd_idx];
	return &builtin_loaded[BB_THEME_BASE_ROOM_DAY];
}

int theme_pack_find_saved_id(const char *saved_id)
{
	if (!saved_id || !saved_id[0]) return -1;
	if (!strcmp(saved_id, "day") || !strcmp(saved_id, "room-day")) return BB_THEME_BASE_ROOM_DAY;
	if (!strcmp(saved_id, "night") || !strcmp(saved_id, "room-night")) return BB_THEME_BASE_ROOM_NIGHT;
	if (!strcmp(saved_id, "psx3d")) return BB_THEME_BASE_PSX3D;
	if (!strcmp(saved_id, "simple")) return BB_THEME_BASE_SIMPLE;
	if (!strncmp(saved_id, "sd:", 3)) {
		int idx = theme_pack_sd_find(saved_id);
		if (idx >= 0) return BB_THEME_BUILTIN_COUNT + idx;
	}
	return -1;
}

/* Customize > Paper: the active theme with the player's paper (style, border, ledger margin and
 * every bottom-screen colour) swapped in. Fonts, buttons, row grid, top screen, art and sounds stay the theme's. */
const bb_theme_pack *theme_pack_active(void)
{
	static bb_theme_pack effective;
	const bb_theme_pack *base = theme_pack_get(tp_active_idx());
	int paper = tp_paper_pref();
	if (paper < 0 || paper >= BB_THEME_PAPER_PREF_COUNT) return base;
	const bb_theme_paper_preset *pp = &paper_presets[paper];
	effective = *base;
	effective.bottom.paper_style = pp->paper_style;
	effective.bottom.border_style = pp->border_style;
	effective.bottom.double_margin = pp->double_margin;
	effective.bottom.bottom_bg_mode = BB_THEME_BG_STRETCH;
	memcpy(&effective.colors, &pp->colors, offsetof(bb_theme_colors, top_bg));
	return &effective;
}
