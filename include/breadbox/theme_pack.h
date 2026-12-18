/* Declarative theme pack model, INI parser, and SD theme registry.
 * Pure C99 with zero 3DS SDK dependencies so it is 100% host-testable. */
#ifndef BREADBOX_THEME_PACK_H
#define BREADBOX_THEME_PACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BB_THEME_RGBA(r, g, b, a) \
	((uint32_t)(uint8_t)(r) | ((uint32_t)(uint8_t)(g) << 8) | \
	 ((uint32_t)(uint8_t)(b) << 16) | ((uint32_t)(uint8_t)(a) << 24))
#define BB_THEME_RGB(r, g, b) BB_THEME_RGBA((r), (g), (b), 255u)

enum {
	BB_THEME_BUILTIN_COUNT = 4,
	BB_THEME_PAPER_PREF_COUNT = 4,   /* Customize > Paper: Notebook, Blue grid, Black sketchbook, Green ledger */
	BB_THEME_MAX_SD = 32,
	BB_THEME_INI_MAX_BYTES = 16384,
	BB_THEME_ID_MAX = 32,
	BB_THEME_SAVED_ID_MAX = 36,
	BB_THEME_NAME_MAX = 31,
	BB_THEME_AUTHOR_MAX = 31,
	BB_THEME_VERSION_MAX = 15,
	BB_THEME_DESC_MAX = 95,
	BB_THEME_PATH_MAX = 256,
	BB_THEME_BORDER_W_MIN = 0,
	BB_THEME_BORDER_W_MAX = 8,
	BB_THEME_ROW_H_MIN = 20,
	BB_THEME_ROW_H_MAX = 26,
	BB_THEME_RULE_Y_MIN = 30,
	BB_THEME_RULE_Y_MAX = 38,
	BB_THEME_CAP_FONT_FILE = 640u * 1024u,
	BB_THEME_CAP_ROOM_BBR_FILE = 4u * 1024u * 1024u,
	BB_THEME_CAP_POSTER_W = 128,
	BB_THEME_CAP_POSTER_H = 128,
	BB_THEME_CAP_POSTER_FILE = 64u * 1024u
};

typedef enum {
	BB_THEME_FONT_HAND = 0,
	BB_THEME_FONT_CLEAN = 1,
	BB_THEME_FONT_CUSTOM = 2
} bb_theme_font;

typedef enum {
	BB_THEME_BASE_ROOM_DAY = 0,
	BB_THEME_BASE_ROOM_NIGHT = 1,
	BB_THEME_BASE_PSX3D = 2,
	BB_THEME_BASE_SIMPLE = 3,
	BB_THEME_BASE_COUNT = 4
} bb_theme_base;

typedef enum {
	BB_THEME_TOP_ROOM = 0,
	BB_THEME_TOP_PSX3D_GRID = 1,
	BB_THEME_TOP_BACKDROP = 2,
	BB_THEME_TOP_SOLID = 3
} bb_theme_top_mode;

typedef enum {
	BB_THEME_TERMS_NOTEBOOK = 0,
	BB_THEME_TERMS_CLASSIC = 1
} bb_theme_terms;

typedef enum {
	BB_THEME_BORDER_WOOD = 0,
	BB_THEME_BORDER_SOLID = 1,
	BB_THEME_BORDER_DOUBLE = 2,
	BB_THEME_BORDER_IMAGE = 3,
	BB_THEME_BORDER_NONE = 4
} bb_theme_border_style;

typedef enum {
	BB_THEME_PAPER_RULED = 0,
	BB_THEME_PAPER_GRID = 1,
	BB_THEME_PAPER_DOTS = 2,
	BB_THEME_PAPER_PLAIN = 3,
	BB_THEME_PAPER_IMAGE = 4
} bb_theme_paper_style;

typedef enum {
	BB_THEME_BG_STRETCH = 0,
	BB_THEME_BG_TILE = 1
} bb_theme_bg_mode;

typedef enum {
	BB_THEME_BTN_SKETCH = 0,
	BB_THEME_BTN_CLEAN = 1,
	BB_THEME_BTN_PILL = 2,
	BB_THEME_BTN_FLAT = 3
} bb_theme_button_style;

typedef enum {
	BB_THEME_HL_MARKER = 0,
	BB_THEME_HL_BAR = 1,
	BB_THEME_HL_GLOW = 2,
	BB_THEME_HL_OUTLINE = 3
} bb_theme_highlight_style;

typedef enum {
	BB_THEME_RAIL_LEFT = 0,
	BB_THEME_RAIL_RIGHT = 1
} bb_theme_rail_side;

typedef enum {
	BB_THEME_SFX_MOVE = 0,
	BB_THEME_SFX_CONFIRM = 1,
	BB_THEME_SFX_BACK = 2,
	BB_THEME_SFX_PAGE = 3,
	BB_THEME_SFX_LAUNCH = 4,
	BB_THEME_SFX_COUNT = 5
} bb_theme_sfx_kind;

typedef enum {
	BB_THEME_ASSET_PREVIEW = 0,
	BB_THEME_ASSET_BOTTOM_BG,
	BB_THEME_ASSET_TOP_BG,
	BB_THEME_ASSET_BORDER,
	BB_THEME_ASSET_RAIL_BG,
	BB_THEME_ASSET_BTN_FRAME,
	BB_THEME_ASSET_BTN_FRAME_ACTIVE,
	BB_THEME_ASSET_ICONS_DIR,
	BB_THEME_ASSET_SKETCHES_DIR,
	BB_THEME_ASSET_SFX_MOVE,
	BB_THEME_ASSET_SFX_CONFIRM,
	BB_THEME_ASSET_SFX_BACK,
	BB_THEME_ASSET_SFX_PAGE,
	BB_THEME_ASSET_SFX_LAUNCH,
	BB_THEME_ASSET_FONT,
	BB_THEME_ASSET_ROOM_BBR,
	BB_THEME_ASSET_POSTER,
	BB_THEME_ASSET_PROPS_BBR,
	BB_THEME_ASSET_COUNT
} bb_theme_asset_kind;

typedef struct {
	/* Surfaces & paper */
	uint32_t surface;
	uint32_t surface_alt;
	uint32_t frame_outer;
	uint32_t frame_inner;
	uint32_t rule_line;
	uint32_t margin_line;

	/* Typography & accents */
	uint32_t ink;
	uint32_t ink_muted;
	uint32_t heading;
	uint32_t heading_meta;
	uint32_t value;
	uint32_t danger;
	uint32_t accent;
	uint32_t accent_2;
	uint32_t accent_3;
	uint32_t accent_4;

	/* Selection & badges */
	uint32_t select_fill;
	uint32_t select_bar;
	uint32_t select_text;
	uint32_t badge_bg;
	uint32_t badge_text;

	/* Sidebar & buttons */
	uint32_t rail_bg;
	uint32_t rail_divider;
	uint32_t btn_fill;
	uint32_t btn_fill_active;
	uint32_t btn_border;
	uint32_t btn_ink;
	uint32_t btn_badge_bg;
	uint32_t btn_badge_ink;

	/* In-game touch pads & virtual analog stick */
	uint32_t pad_fill;
	uint32_t pad_fill_active;
	uint32_t pad_border;
	uint32_t pad_ink;
	uint32_t stick_ring;
	uint32_t stick_knob;

	/* Cards, saves & overlays */
	uint32_t slot_active;
	uint32_t slot_empty;
	uint32_t photo_frame;
	uint32_t tape_color;
	uint32_t cork_bg;
	uint32_t veil;

	/* Top-screen palette overrides */
	uint32_t top_bg;
	uint32_t top_sky_top;
	uint32_t top_sky_bot;
	uint32_t top_grid;
	uint32_t room_light;
	uint32_t room_shade;

	/* The dark in-game bottom screen (after the top-screen block: Customize > Paper never touches it) */
	uint32_t play_bg;
	uint32_t play_line;
	uint32_t play_ink;
	uint32_t play_lit_fill;
	uint32_t play_lit_ink;
	uint32_t play_cap;
} bb_theme_colors;

typedef struct {
	bb_theme_border_style border_style;
	int border_width;
	bb_theme_paper_style paper_style;
	bb_theme_bg_mode bottom_bg_mode;
	bb_theme_button_style button_style;
	bb_theme_highlight_style highlight_style;
	bb_theme_rail_side rail_side_default;
	bool rail_labels_default;
	int row_height;
	int rule_offset_y;
	bool double_margin;   /* ledger paper: a second thin margin line beside the rail divider */
} bb_theme_bottom;

typedef struct bb_theme_pack {
	bool is_builtin;
	uint8_t format;
	bb_theme_base base;
	bb_theme_top_mode top_mode;
	bb_theme_terms terms;
	float anim_scale;
	bool display_font;
	bb_theme_font font;

	char id[BB_THEME_ID_MAX + 1];
	char saved_id[BB_THEME_SAVED_ID_MAX + 1];
	char name[BB_THEME_NAME_MAX + 1];
	char author[BB_THEME_AUTHOR_MAX + 1];
	char version[BB_THEME_VERSION_MAX + 1];
	char description[BB_THEME_DESC_MAX + 1];

	bb_theme_bottom bottom;
	bb_theme_colors colors;

	char dir[BB_THEME_PATH_MAX];
	uint32_t asset_mask;
} bb_theme_pack;

/* Validation helpers (pure, zero I/O). */
bool theme_pack_valid_id(const char *id);
bool theme_pack_is_reserved_id(const char *id);
bool theme_pack_safe_relpath(const char *rel);
bool theme_pack_parse_color(const char *text, uint32_t *out);

/* Built-in profiles (loaded from romfs:/themes/<id>/theme.ini with C safety fallback). */
void theme_pack_builtin_init(bb_theme_base base, bb_theme_pack *out);
const bb_theme_pack *theme_pack_builtin(bb_theme_base base);
int theme_pack_load_builtins_dir(const char *root_dir);
int theme_pack_load_builtins(void);
void theme_pack_reset_builtins(void);

/* Strict INI parser with base inheritance, clamping, and safe fallback. */
bool theme_pack_parse_ini(const char *text, size_t len, const char *folder_id,
                          bb_theme_pack *out, char *err, size_t err_cap);
bool theme_pack_load_dir(const char *dir_path, const char *folder_id,
                         bb_theme_pack *out, char *err, size_t err_cap);

/* Path builders for optional theme assets, icons, console sketches, fonts, 3D room, and WAV sounds. */
bool theme_pack_has_asset(const bb_theme_pack *pack, bb_theme_asset_kind kind);
bool theme_pack_asset_path(const bb_theme_pack *pack, bb_theme_asset_kind kind,
                           char *out, size_t cap);
bool theme_pack_icon_path(const bb_theme_pack *pack, const char *icon_name,
                          char *out, size_t cap);
bool theme_pack_sketch_path(const bb_theme_pack *pack, const char *model_name,
                            char *out, size_t cap);
bool theme_pack_sound_path(const bb_theme_pack *pack, bb_theme_sfx_kind kind,
                           char *out, size_t cap);
bool theme_pack_font_path(const bb_theme_pack *pack, char *out, size_t cap);
bool theme_pack_room_path(const bb_theme_pack *pack, char *out, size_t cap);
bool theme_pack_poster_path(const bb_theme_pack *pack, char *out, size_t cap);
bool theme_pack_props_path(const bb_theme_pack *pack, char *out, size_t cap);
const char *theme_pack_sfx_filename(bb_theme_sfx_kind kind);
const char *theme_pack_room_style_id(const bb_theme_pack *pack);

/* SD theme discovery registry (heap-allocated; up to BB_THEME_MAX_SD sorted by name). */
int theme_pack_scan_dirs(const char *const *dirs, int dir_count);
int theme_pack_scan_sd(void);
/* Standalone drop-ins, no theme.ini (scan_sd runs this on BBP_FONTS_DIR and BBP_ICONS_DIR; tests pass their own):
 * <fonts_dir>/<name>.bcfnt (a valid single-sheet font, safe name) and <icons_dir>/<pack>/<name>.png (a folder with
 * at least one png). Symlinks and unsafe names are skipped; BB_CUSTOMIZE_DROPIN_MAX of each, sorted by name.
 * Returns fonts + icon packs found. */
int theme_pack_scan_extras(const char *fonts_dir, const char *icons_dir);
int theme_pack_sd_font_count(void);
const char *theme_pack_sd_font_name(int i);
int theme_pack_sd_icons_count(void);
const char *theme_pack_sd_icons_name(int i);
/* The file of a scanned font / icon (false when the name was not found at the last scan). */
bool theme_pack_sd_font_path(const char *name, char *out, size_t cap);
bool theme_pack_sd_icon_path(const char *pack, const char *icon_name, char *out, size_t cap);
void theme_pack_registry_clear(void);
int theme_pack_sd_count(void);
uint32_t theme_pack_sd_generation(void);
const bb_theme_pack *theme_pack_sd_get(int sd_index);
int theme_pack_sd_find(const char *saved_or_raw_id);

/* Unified view across built-ins (0..3) and discovered SD packs (4..). */
int theme_pack_count(void);
const bb_theme_pack *theme_pack_get(int index);
int theme_pack_find_saved_id(const char *saved_id);
const bb_theme_pack *theme_pack_active(void);
/* Customize > Paper: the chosen paper's colours (app/ui/theme.c), NULL while the theme's own paper is in use. */
const bb_theme_colors *theme_paper_chosen(void);

#ifdef __cplusplus
}
#endif

#endif /* BREADBOX_THEME_PACK_H */

#if defined(TH_RGBA) && !defined(BREADBOX_THEME_PACK_LEGACY_DECL)
#define BREADBOX_THEME_PACK_LEGACY_DECL
#ifdef __cplusplus
extern "C" {
#endif
void theme_pack_sync_legacy(const bb_theme_pack *pack, theme_t *out);
#ifdef __cplusplus
}
#endif
#endif
