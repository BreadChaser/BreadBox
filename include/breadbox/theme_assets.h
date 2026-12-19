/* Theme runtime asset manager: textures, icon atlas, active console sketch,
 * optional preview, and WAV sound clips under a strict 1.0 MiB linear RAM cap. */
#ifndef BREADBOX_THEME_ASSETS_H
#define BREADBOX_THEME_ASSETS_H

#include "theme_pack.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __3DS__
#include <3ds.h>
#include <citro2d.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum {
	BB_THEME_CAP_BOTTOM_BG_W = 320,
	BB_THEME_CAP_BOTTOM_BG_H = 240,
	BB_THEME_CAP_BOTTOM_TILE_MAX = 128,
	BB_THEME_CAP_BOTTOM_BG_FILE = 256u * 1024u,

	BB_THEME_CAP_TOP_BG_W = 400,
	BB_THEME_CAP_TOP_BG_H = 240,
	BB_THEME_CAP_TOP_BG_FILE = 384u * 1024u,

	BB_THEME_CAP_PREVIEW_W = 160,
	BB_THEME_CAP_PREVIEW_H = 120,
	BB_THEME_CAP_PREVIEW_FILE = 128u * 1024u,

	BB_THEME_CAP_CHROME_W = 128,
	BB_THEME_CAP_CHROME_H = 256,
	BB_THEME_CAP_CHROME_FILE = 128u * 1024u,
	BB_THEME_CAP_CHROME_LINEAR = 128u * 1024u,

	BB_THEME_CAP_ICON_MAX_DIM = 32,
	BB_THEME_CAP_ICON_MAX_COUNT = 32,
	BB_THEME_CAP_ICON_FILE = 32u * 1024u,
	BB_THEME_ATLAS_W = 256,
	BB_THEME_ATLAS_H = 128,
	BB_THEME_ATLAS_CELL = 32,
	BB_THEME_CAP_ICON_LINEAR = 64u * 1024u,

	BB_THEME_CAP_SKETCH_W = 240,
	BB_THEME_CAP_SKETCH_H = 190,
	BB_THEME_CAP_SKETCH_FILE = 192u * 1024u,
	BB_THEME_CAP_SKETCH_LINEAR = 128u * 1024u,

	BB_THEME_CAP_WAV_FILE = 128u * 1024u,
	BB_THEME_CAP_WAV_RATE_MIN = 8000,
	BB_THEME_CAP_WAV_RATE_MAX = 22050,
	BB_THEME_CAP_WAV_LINEAR = 256u * 1024u,

	BB_THEME_LINEAR_BUDGET_MENU = 1024u * 1024u,
	BB_THEME_LINEAR_BUDGET_GAME = 576u * 1024u
};

/* Portable console model IDs mirroring libctru CFG_SystemModel values. */
enum {
	BB_CONSOLE_MODEL_OLD3DS = 0,
	BB_CONSOLE_MODEL_OLD3DS_XL = 1,
	BB_CONSOLE_MODEL_NEW3DS = 2,
	BB_CONSOLE_MODEL_OLD2DS = 3,
	BB_CONSOLE_MODEL_NEW3DS_XL = 4,
	BB_CONSOLE_MODEL_NEW2DS_XL = 5
};

typedef enum {
	BB_THEME_BUDGET_BOTTOM_BG = 0,
	BB_THEME_BUDGET_TOP_BG,
	BB_THEME_BUDGET_CHROME,
	BB_THEME_BUDGET_ICONS,
	BB_THEME_BUDGET_SKETCH,
	BB_THEME_BUDGET_SOUNDS
} bb_theme_budget_slot;

typedef struct {
	uint32_t bottom_bg;
	uint32_t top_bg;
	uint32_t chrome;
	uint32_t icons;
	uint32_t sketch;
	uint32_t sounds;
	bool top_released;
} bb_theme_budget;

typedef struct {
	uint32_t sample_rate;
	uint16_t channels;
	uint16_t bits_per_sample;
	uint32_t data_offset;
	uint32_t data_bytes;
	uint32_t frames;
} bb_theme_wav_info;

typedef enum {
	BB_THEME_TEX_BOTTOM_BG = 0,
	BB_THEME_TEX_TOP_BG,
	BB_THEME_TEX_BORDER,
	BB_THEME_TEX_RAIL_BG,
	BB_THEME_TEX_BTN_FRAME,
	BB_THEME_TEX_BTN_FRAME_ACTIVE,
	BB_THEME_TEX_SKETCH,
	BB_THEME_TEX_PREVIEW,
	BB_THEME_TEX_POSTER,
	BB_THEME_TEX_SKETCH_BOX_1,   /* the confirm popup's Yes / No frame (the bar's buttons are connected cells now) */
	BB_THEME_TEX_MARKER_SWIPE_1,
	BB_THEME_TEX_MARKER_SWIPE_2,
	BB_THEME_TEX_COUNT
} bb_theme_tex_slot;

typedef struct {
	const int16_t *pcm;
	uint32_t frames;
	uint32_t sample_rate;
} bb_theme_sound_clip;

/* Pure portable helpers (host-tested under ASan/UBSan). */
const char *theme_assets_model_name(int cfg_model);
const char *theme_assets_detect_model(void);
unsigned theme_assets_next_pow2(unsigned v);
uint32_t theme_assets_tex_linear_bytes(int w, int h, unsigned bpp);

bool theme_assets_png_probe(const char *path, size_t max_bytes,
                            int max_w, int max_h,
                            int *out_w, int *out_h, size_t *out_bytes);
bool theme_assets_font_probe(const char *path, size_t max_bytes, size_t *out_bytes);
bool theme_assets_wav_parse(const uint8_t *data, size_t len, bb_theme_wav_info *out);

uint32_t theme_assets_budget_total(const bb_theme_budget *b);
uint32_t theme_assets_budget_ingame(const bb_theme_budget *b);
bool theme_assets_budget_try_add(bb_theme_budget *b, bb_theme_budget_slot slot, uint32_t bytes);
void theme_assets_budget_release(bb_theme_budget *b, bb_theme_budget_slot slot, uint32_t bytes);
void theme_assets_budget_release_top(bb_theme_budget *b);

/* Known custom icon names packed into the single 256x128 RGBA4444 icon atlas. */
int theme_assets_icon_slot_by_name(const char *name);
const char *theme_assets_icon_name(int slot);

/* Runtime asset lifecycle (heap-backed; safe no-op stubs on non-3DS builds when GPU absent). */
bool theme_assets_load(const bb_theme_pack *pack);
bool theme_assets_sync_active(void);
void theme_assets_notify_theme_change(void);
uint32_t theme_assets_load_count(void);
void theme_assets_release_top(void);
void theme_assets_restore_top(void);
void theme_assets_shutdown(void);

bool theme_assets_load_preview(const bb_theme_pack *pack);
void theme_assets_release_preview(void);

const bb_theme_budget *theme_assets_budget(void);
bool theme_assets_has_tex(bb_theme_tex_slot slot);
bool theme_assets_has_icon(int icon_slot);
bool theme_assets_has_body_font(void);
bool theme_assets_body_font_is_custom(void);
uint32_t theme_assets_font_gen(void);
bool theme_assets_sound_get(bb_theme_sfx_kind kind, bb_theme_sound_clip *out);

#ifdef __3DS__
bool theme_assets_image(bb_theme_tex_slot slot, C2D_Image *out);
bool theme_assets_icon_image(int icon_slot, C2D_Image *out);
C2D_Font theme_assets_body_font(void);
#endif

#ifdef __cplusplus
}
#endif

#endif /* BREADBOX_THEME_ASSETS_H */
