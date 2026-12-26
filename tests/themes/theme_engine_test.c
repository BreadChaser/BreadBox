/* Comprehensive ASan+UBSan host tests for theme_pack, theme_assets,
 * legacy theme_t sync & offset safety, and Round 15 bottom-screen chrome. */
#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "app_config.h"
#include "customize_ids.h"
#include "look_theme.h"
#include "r15_chrome.h"
#include "theme.h"
#include "theme_assets.h"
#include "theme_pack.h"

psx3d_config g_cfg;

/* The player's Customize overrides, as config.c would answer them (-1 Theme). */
static int test_button_style = -1;
static const char *test_ui_font = "";      /* "" Theme */
static const char *test_icon_pack = "";
static int test_paper_style = -1;
int config_button_style(void) { return test_button_style; }
const char *config_ui_font_id(void) { return test_ui_font; }
const char *config_icon_pack_id(void) { return test_icon_pack; }
int config_paper_style(void) { return test_paper_style; }

/* The file layer for fonts: one read of a whole font can come back short (the card failed after the file was opened). */
static bool g_short_read;
size_t __real_fread(void *buf, size_t size, size_t count, FILE *f);
size_t __wrap_fread(void *buf, size_t size, size_t count, FILE *f)
{
	size_t got = __real_fread(buf, size, count, f);
	if (g_short_read && size * count > 4096u && got > 0u) { g_short_read = false; return got - 1u; }
	return got;
}

/* Helper to write a minimal structurally valid PNG (IHDR + IDAT + IEND) with given dimensions. */
static void write_dummy_png(const char *path, uint32_t w, uint32_t h, size_t pad_bytes)
{
	uint8_t hdr[33] = {
		0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
		0, 0, 0, 13, 'I', 'H', 'D', 'R',
		(uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
		(uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
		8, 6, 0, 0, 0, 0, 0, 0, 0
	};
	uint8_t idat[16] = { 0, 0, 0, 4, 'I', 'D', 'A', 'T', 0, 0, 0, 0, 0, 0, 0, 0 };
	uint8_t iend[12] = { 0, 0, 0, 0, 'I', 'E', 'N', 'D', 0, 0, 0, 0 };
	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	assert(fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr));
	assert(fwrite(idat, 1, sizeof(idat), f) == sizeof(idat));
	assert(fwrite(iend, 1, sizeof(iend), f) == sizeof(iend));
	for (size_t i = 0; i < pad_bytes; i++) assert(fputc(0, f) == 0);
	fclose(f);
}

/* Valid 33-byte IHDR header only (missing IDAT/IEND): passes header probe, fails decode/body check. */
static void write_corrupt_png(const char *path, uint32_t w, uint32_t h)
{
	uint8_t hdr[33] = {
		0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A,
		0, 0, 0, 13, 'I', 'H', 'D', 'R',
		(uint8_t)(w >> 24), (uint8_t)(w >> 16), (uint8_t)(w >> 8), (uint8_t)w,
		(uint8_t)(h >> 24), (uint8_t)(h >> 16), (uint8_t)(h >> 8), (uint8_t)h,
		8, 6, 0, 0, 0, 0, 0, 0, 0
	};
	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	assert(fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr));
	fclose(f);
}

/* Helper to write a minimal RIFF/WAVE file. */
static void write_dummy_wav(const char *path, uint16_t audio_fmt, uint16_t ch,
                            uint32_t rate, uint16_t bits, uint32_t data_bytes)
{
	uint32_t riff_size = 36u + data_bytes;
	uint32_t byte_rate = rate * ch * (bits / 8u);
	uint16_t block_align = (uint16_t)(ch * (bits / 8u));
	uint8_t hdr[44] = {
		'R', 'I', 'F', 'F',
		(uint8_t)riff_size, (uint8_t)(riff_size >> 8), (uint8_t)(riff_size >> 16), (uint8_t)(riff_size >> 24),
		'W', 'A', 'V', 'E',
		'f', 'm', 't', ' ',
		16, 0, 0, 0,
		(uint8_t)audio_fmt, (uint8_t)(audio_fmt >> 8),
		(uint8_t)ch, (uint8_t)(ch >> 8),
		(uint8_t)rate, (uint8_t)(rate >> 8), (uint8_t)(rate >> 16), (uint8_t)(rate >> 24),
		(uint8_t)byte_rate, (uint8_t)(byte_rate >> 8), (uint8_t)(byte_rate >> 16), (uint8_t)(byte_rate >> 24),
		(uint8_t)block_align, (uint8_t)(block_align >> 8),
		(uint8_t)bits, (uint8_t)(bits >> 8),
		'd', 'a', 't', 'a',
		(uint8_t)data_bytes, (uint8_t)(data_bytes >> 8), (uint8_t)(data_bytes >> 16), (uint8_t)(data_bytes >> 24)
	};
	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	assert(fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr));
	for (uint32_t i = 0; i < data_bytes; i++) assert(fputc((int)(i & 0xFF), f) != EOF);
	fclose(f);
}

static void write_text(const char *path, const char *text)
{
	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	size_t n = strlen(text);
	assert(fwrite(text, 1, n, f) == n);
	fclose(f);
}

static void test_validation_and_colors(void)
{
	assert(theme_pack_valid_id("gb-pocket"));
	assert(theme_pack_valid_id("retro_2026"));
	assert(theme_pack_valid_id("a"));
	assert(!theme_pack_valid_id(""));
	assert(!theme_pack_valid_id(NULL));
	assert(!theme_pack_valid_id("../escape"));
	assert(!theme_pack_valid_id("a/b"));
	assert(!theme_pack_valid_id("a\\b"));
	assert(!theme_pack_valid_id("UpperCase"));
	assert(!theme_pack_valid_id("has space"));
	assert(!theme_pack_valid_id("dot.name"));
	assert(!theme_pack_valid_id("012345678901234567890123456789012")); /* 33 chars */

	assert(theme_pack_is_reserved_id("day"));
	assert(theme_pack_is_reserved_id("night"));
	assert(theme_pack_is_reserved_id("room-day"));
	assert(theme_pack_is_reserved_id("room-night"));
	assert(theme_pack_is_reserved_id("psx3d"));
	assert(theme_pack_is_reserved_id("simple"));
	assert(theme_pack_is_reserved_id("PSX3D"));
	assert(!theme_pack_is_reserved_id("gb-pocket"));

	assert(theme_pack_safe_relpath("assets/bottom_bg.png"));
	assert(!theme_pack_safe_relpath("../secret.ini"));
	assert(!theme_pack_safe_relpath("assets/../secret.ini"));
	assert(!theme_pack_safe_relpath("/etc/passwd"));
	assert(!theme_pack_safe_relpath("assets\\bg.png"));
	assert(!theme_pack_safe_relpath("sdmc:/foo"));

	uint32_t c = 0;
	assert(theme_pack_parse_color("#0F8", &c) && c == BB_THEME_RGBA(0x00, 0xFF, 0x88, 0xFF));
	assert(theme_pack_parse_color("  #CADC9F  ", &c) && c == BB_THEME_RGBA(0xCA, 0xDC, 0x9F, 0xFF));
	assert(theme_pack_parse_color("#E8B84B99", &c) && c == BB_THEME_RGBA(0xE8, 0xB8, 0x4B, 0x99));
	assert(!theme_pack_parse_color("CADC9F", &c));
	assert(!theme_pack_parse_color("#1234", &c));
	assert(!theme_pack_parse_color("#12345", &c));
	assert(!theme_pack_parse_color("#GGGGGG", &c));
	assert(!theme_pack_parse_color("#123456 extra", &c));
}

static void test_ini_parser_and_inheritance(void)
{
	/* Example 1: minimal 10-line theme with base = simple, UTF-8 BOM, CRLF, comments. */
	const char *minimal =
		"\xEF\xBB\xBF"
		"# Minimal theme\r\n"
		"[THEME]\r\n"
		"NAME = Game Boy Pocket  # inline comment\r\n"
		"Author = Alex ; semicolon comment\r\n"
		"Version = 1.0\r\n"
		"Base = simple\r\n"
		"Top_Mode = solid\r\n"
		"Future_Key = ignored_value\r\n"
		"\r\n"
		"[Colors]\r\n"
		"surface = #CADC9F # olive green\r\n"
		"surface_alt = #B8CC8D\r\n"
		"ink = #0F380F\r\n"
		"ink_muted = #306230\r\n"
		"accent = #306230\r\n"
		"select_fill = #8BAC0F\r\n"
		"select_text = #0F380F\r\n"
		"btn_border = #0F380F\r\n"
		"danger = NOT_A_COLOR\r\n"
		"[unknown_section]\r\n"
		"foo = bar\r\n";

	bb_theme_pack p;
	char err[96] = {0};
	assert(theme_pack_parse_ini(minimal, strlen(minimal), "gb-pocket", &p, err, sizeof(err)));
	assert(!p.is_builtin);
	assert(!strcmp(p.id, "gb-pocket"));
	assert(!strcmp(p.saved_id, "sd:gb-pocket"));
	assert(!strcmp(p.name, "Game Boy Pocket"));
	assert(!strcmp(p.author, "Alex"));
	assert(p.base == BB_THEME_BASE_SIMPLE);
	assert(p.top_mode == BB_THEME_TOP_SOLID);
	/* Inherited from simple base */
	assert(p.bottom.border_style == BB_THEME_BORDER_NONE);
	assert(p.bottom.border_width == 0);
	assert(p.bottom.button_style == BB_THEME_BTN_FLAT);
	assert(p.colors.danger == theme_pack_builtin(BB_THEME_BASE_SIMPLE)->colors.danger);
	/* Overridden colors */
	assert(p.colors.surface == BB_THEME_RGB(0xCA, 0xDC, 0x9F));
	assert(p.colors.ink == BB_THEME_RGB(0x0F, 0x38, 0x0F));

	/* Clamping + two-pass inheritance (base listed after bottom overrides). */
	const char *clamped =
		"[bottom]\n"
		"border_style = double\n"
		"border_width = 99\n"
		"row_height = 12\n"
		"rule_offset_y = 999\n"
		"paper_style = dots\n"
		"button_style = pill\n"
		"highlight_style = outline\n"
		"rail_side_default = right\n"
		"rail_labels_default = false\n"
		"[theme]\n"
		"format = 1\n"
		"name = Clamped Theme\n"
		"anim_scale = -5.0\n"
		"base = psx3d\n";
	assert(theme_pack_parse_ini(clamped, strlen(clamped), "clamped", &p, err, sizeof(err)));
	assert(p.base == BB_THEME_BASE_PSX3D);
	assert(p.top_mode == BB_THEME_TOP_PSX3D_GRID); /* inherited from psx3d */
	assert(p.bottom.border_style == BB_THEME_BORDER_DOUBLE);
	assert(p.bottom.border_width == BB_THEME_BORDER_W_MAX);
	assert(p.bottom.row_height == BB_THEME_ROW_H_MIN);
	assert(p.bottom.rule_offset_y == BB_THEME_RULE_Y_MAX);
	assert(p.bottom.rail_side_default == BB_THEME_RAIL_RIGHT);
	assert(!p.bottom.rail_labels_default);
	assert(p.anim_scale == 0.0f);

	/* Reject malformed manifests, reserved IDs, oversized INI, embedded NUL. */
	assert(!theme_pack_parse_ini("[theme]\nname = X\n", 17, "day", &p, err, sizeof(err)));
	assert(!theme_pack_parse_ini("[theme]\nname = X\n", 17, "../bad", &p, err, sizeof(err)));
	assert(!theme_pack_parse_ini("[theme]\nformat = 2\nname = X\n", 28, "ok", &p, err, sizeof(err)));
	assert(!theme_pack_parse_ini("[theme]\nauthor = Only\n", 22, "noname", &p, err, sizeof(err)));
	assert(!theme_pack_parse_ini("", 0, "empty", &p, err, sizeof(err)));
	const char nul_ini[] = "[theme]\nname = A\0B\n";
	assert(!theme_pack_parse_ini(nul_ini, sizeof(nul_ini) - 1, "nul", &p, err, sizeof(err)));
	char *huge = malloc(BB_THEME_INI_MAX_BYTES + 16);
	assert(huge != NULL);
	memset(huge, ' ', BB_THEME_INI_MAX_BYTES + 10);
	huge[BB_THEME_INI_MAX_BYTES + 10] = '\0';
	assert(!theme_pack_parse_ini(huge, BB_THEME_INI_MAX_BYTES + 10, "huge", &p, err, sizeof(err)));
	free(huge);
}

static void test_legacy_sync_and_sd_discovery(const char *tmp_dir)
{
	/* Verify theme_t pinned layout wasn't disturbed: shadow follows fx[2] immediately. */
	assert(offsetof(theme_t, shadow) == offsetof(theme_t, fx) + sizeof(((theme_t *)0)->fx));

	/* Regression: theme_pack_sync_legacy must never read uninitialized out->room. */
	theme_t poisoned;
	memset(&poisoned, 0xAA, sizeof(poisoned));
	theme_pack_sync_legacy(theme_pack_builtin(BB_THEME_BASE_SIMPLE), &poisoned);
	assert(poisoned.room == theme_get(3)->room);
	assert(poisoned.look == BB_LOOK_SIMPLE);

	char d1[256], d2[256], p[320];
	snprintf(d1, sizeof(d1), "%s/primary", tmp_dir);
	snprintf(d2, sizeof(d2), "%s/legacy", tmp_dir);
	assert(mkdir(d1, 0755) == 0 && mkdir(d2, 0755) == 0);

	/* Primary has: z-theme ("Zebra"), a-theme ("Alpha"), malformed, reserved "day". */
	snprintf(p, sizeof(p), "%s/z-theme", d1); assert(mkdir(p, 0755) == 0);
	snprintf(p, sizeof(p), "%s/z-theme/theme.ini", d1);
	write_text(p, "[theme]\nname = Zebra Room\nbase = room-night\ntop_mode = room\nanim_scale = 0.5\n[colors]\nsurface = #112233\n");

	snprintf(p, sizeof(p), "%s/a-theme", d1); assert(mkdir(p, 0755) == 0);
	snprintf(p, sizeof(p), "%s/a-theme/theme.ini", d1);
	write_text(p, "[theme]\nname = Alpha Backdrop\nbase = simple\ntop_mode = backdrop\n[colors]\nsurface = #223344\ntop_bg = #010203\n");

	snprintf(p, sizeof(p), "%s/broken", d1); assert(mkdir(p, 0755) == 0);
	snprintf(p, sizeof(p), "%s/broken/theme.ini", d1);
	write_text(p, "[theme]\nformat = 99\nname = Broken\n");

	snprintf(p, sizeof(p), "%s/day", d1); assert(mkdir(p, 0755) == 0);
	snprintf(p, sizeof(p), "%s/day/theme.ini", d1);
	write_text(p, "[theme]\nname = Shadowed Day\n");

	/* Legacy dir has duplicate a-theme (ignored) and unique m-theme ("Mid Grid"). */
	snprintf(p, sizeof(p), "%s/a-theme", d2); assert(mkdir(p, 0755) == 0);
	snprintf(p, sizeof(p), "%s/a-theme/theme.ini", d2);
	write_text(p, "[theme]\nname = Legacy Duplicate\n");

	snprintf(p, sizeof(p), "%s/m-theme", d2); assert(mkdir(p, 0755) == 0);
	snprintf(p, sizeof(p), "%s/m-theme/theme.ini", d2);
	write_text(p, "[theme]\nname = Mid Grid\nbase = psx3d\ntop_mode = psx3d_grid\n");

	const char *dirs[2] = { d1, d2 };
	assert(theme_pack_scan_dirs(dirs, 2) == 3);
	assert(theme_count() == 4 + 3);
	/* Alphabetical order by display name: Alpha Backdrop (4), Mid Grid (5), Zebra Room (6). */
	assert(!strcmp(theme_get(4)->id, "sd:a-theme") && !strcmp(theme_get(4)->name, "Alpha Backdrop"));
	assert(!strcmp(theme_get(5)->id, "sd:m-theme") && !strcmp(theme_get(5)->name, "Mid Grid"));
	assert(!strcmp(theme_get(6)->id, "sd:z-theme") && !strcmp(theme_get(6)->name, "Zebra Room"));

	/* top_mode -> theme_is_room() contract! */
	g_cfg.theme = theme_from_saved_id("sd:z-theme");
	assert(g_cfg.theme == 6 && theme_is_room() && fabsf(theme_anim_scale() - 0.5f) < 0.001f);
	assert(!strcmp(theme_pack_room_style_id(theme_pack_active()), "night"));

	g_cfg.theme = theme_from_saved_id("sd:m-theme");
	assert(g_cfg.theme == 5 && !theme_is_room() && theme_look() == BB_LOOK_PSX3D);

	g_cfg.theme = theme_from_saved_id("sd:a-theme");
	assert(g_cfg.theme == 4 && !theme_is_room() && theme_look() == BB_LOOK_SIMPLE);
	assert(theme_get(4)->surface == BB_THEME_RGB(0x22, 0x33, 0x44));

	/* Legacy built-in IDs and aliases continue to resolve. */
	assert(theme_from_saved_id("day") == 0 && theme_from_saved_id("room-day") == 0);
	assert(theme_from_saved_id("night") == 1 && theme_from_saved_id("room-night") == 1);
	assert(theme_from_saved_id("psx3d") == 2 && theme_from_saved_id("simple") == 3);

	/* Deleted SD theme falls back cleanly to room-day (index 0). */
	snprintf(p, sizeof(p), "%s/z-theme/theme.ini", d1);
	assert(unlink(p) == 0);
	assert(theme_pack_scan_dirs(dirs, 2) == 2);
	assert(theme_from_saved_id("sd:z-theme") == 0);
	assert(theme_count() == 6);

	theme_pack_registry_clear();
	assert(theme_count() == 4);
	g_cfg.theme = 0;
}

static void test_assets_and_budget(const char *tmp_dir, const char *repo_root)
{
	/* Console model mapping */
	assert(!strcmp(theme_assets_model_name(BB_CONSOLE_MODEL_NEW3DS), "new3ds"));
	assert(!strcmp(theme_assets_model_name(BB_CONSOLE_MODEL_NEW3DS_XL), "new3ds"));
	assert(!strcmp(theme_assets_model_name(BB_CONSOLE_MODEL_NEW2DS_XL), "new3ds"));
	assert(!strcmp(theme_assets_model_name(BB_CONSOLE_MODEL_OLD3DS), "old3ds"));
	assert(!strcmp(theme_assets_model_name(BB_CONSOLE_MODEL_OLD3DS_XL), "old3ds"));
	assert(!strcmp(theme_assets_model_name(BB_CONSOLE_MODEL_OLD2DS), "old2ds"));

	/* Verify all 3 shipped RomFS sketches pass PNG probe within caps. */
	const char *models[3] = { "new3ds", "old3ds", "old2ds" };
	for (int i = 0; i < 3; i++) {
		char sp[512];
		int w = 0, h = 0;
		snprintf(sp, sizeof(sp), "%s/assets/romfs/sketches/%s.png", repo_root, models[i]);
		assert(theme_assets_png_probe(sp, BB_THEME_CAP_SKETCH_FILE,
		                              BB_THEME_CAP_SKETCH_W, BB_THEME_CAP_SKETCH_H, &w, &h, NULL));
		assert(w == 240 && h == 190);
	}

	/* Hard budget enforcement tests */
	bb_theme_budget b = {0};
	assert(theme_assets_budget_try_add(&b, BB_THEME_BUDGET_BOTTOM_BG, 256u * 1024u));
	assert(theme_assets_budget_try_add(&b, BB_THEME_BUDGET_CHROME, 128u * 1024u));
	assert(theme_assets_budget_try_add(&b, BB_THEME_BUDGET_ICONS, 64u * 1024u));
	assert(theme_assets_budget_try_add(&b, BB_THEME_BUDGET_SKETCH, 128u * 1024u));
	assert(theme_assets_budget_ingame(&b) == 576u * 1024u);
	assert(!theme_assets_budget_try_add(&b, BB_THEME_BUDGET_CHROME, 1024u)); /* over 128K chrome & 576K in-game */
	assert(theme_assets_budget_try_add(&b, BB_THEME_BUDGET_TOP_BG, 256u * 1024u));
	assert(theme_assets_budget_try_add(&b, BB_THEME_BUDGET_SOUNDS, 192u * 1024u));
	assert(theme_assets_budget_total(&b) == 1024u * 1024u);
	assert(!theme_assets_budget_try_add(&b, BB_THEME_BUDGET_SOUNDS, 2u)); /* over 1.0 MiB total */
	theme_assets_budget_release_top(&b);
	assert(b.top_released && b.top_bg == 0 && b.sounds == 0);
	assert(theme_assets_budget_total(&b) == 576u * 1024u);
	theme_assets_budget_release(&b, BB_THEME_BUDGET_CHROME, 64u * 1024u);
	assert(b.chrome == 64u * 1024u);
	theme_assets_budget_release(&b, BB_THEME_BUDGET_CHROME, 999u * 1024u);
	assert(b.chrome == 0);

	/* End-to-end SD pack asset load, preview persistence, release_top, restore_top */
	char tdir[256], sub[320];
	snprintf(tdir, sizeof(tdir), "%s/full-pack", tmp_dir);
	assert(mkdir(tdir, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/assets", tdir); assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/assets/icons", tdir); assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/assets/sketches", tdir); assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/sounds", tdir); assert(mkdir(sub, 0755) == 0);

	snprintf(sub, sizeof(sub), "%s/theme.ini", tdir);
	write_text(sub, "[theme]\nname = Full Pack\ntop_mode = backdrop\n[bottom]\npaper_style = image\n");
	snprintf(sub, sizeof(sub), "%s/preview.png", tdir); write_dummy_png(sub, 160, 120, 0);
	snprintf(sub, sizeof(sub), "%s/assets/bottom_bg.png", tdir); write_dummy_png(sub, 320, 240, 0);
	snprintf(sub, sizeof(sub), "%s/assets/top_bg.png", tdir); write_dummy_png(sub, 400, 240, 0);
	snprintf(sub, sizeof(sub), "%s/assets/border.png", tdir); write_dummy_png(sub, 32, 32, 0);
	snprintf(sub, sizeof(sub), "%s/assets/icons/play.png", tdir); write_dummy_png(sub, 32, 32, 0);
	snprintf(sub, sizeof(sub), "%s/assets/sketches/new3ds.png", tdir); write_dummy_png(sub, 240, 190, 0);
	snprintf(sub, sizeof(sub), "%s/sounds/move.wav", tdir); write_dummy_wav(sub, 1, 1, 22050, 16, 4096);
	snprintf(sub, sizeof(sub), "%s/sounds/back.wav", tdir); write_dummy_wav(sub, 1, 2, 22050, 16, 4096); /* invalid stereo */

	bb_theme_pack pack;
	char err[96] = {0};
	assert(theme_pack_load_dir(tdir, "full-pack", &pack, err, sizeof(err)));
	/* Regression: preview.png stays loaded across theme_assets_load() until explicitly released. */
	assert(theme_assets_load_preview(&pack));
	assert(theme_assets_has_tex(BB_THEME_TEX_PREVIEW));
	assert(theme_assets_load(&pack));
	assert(theme_assets_has_tex(BB_THEME_TEX_PREVIEW));
	assert(theme_assets_has_tex(BB_THEME_TEX_BOTTOM_BG));
	assert(theme_assets_has_tex(BB_THEME_TEX_TOP_BG));
	assert(theme_assets_has_tex(BB_THEME_TEX_BORDER));
	assert(theme_assets_has_tex(BB_THEME_TEX_SKETCH));
	assert(theme_assets_has_icon(theme_assets_icon_slot_by_name("play")));
	bb_theme_sound_clip clip;
	assert(theme_assets_sound_get(BB_THEME_SFX_MOVE, &clip) && clip.frames == 2048 && clip.sample_rate == 22050);
	assert(!theme_assets_sound_get(BB_THEME_SFX_BACK, &clip)); /* stereo rejected */

	/* Release top on game launch: top_bg, preview & sounds freed; bottom chrome + sketch stay resident! */
	theme_assets_release_top();
	assert(!theme_assets_has_tex(BB_THEME_TEX_TOP_BG));
	assert(!theme_assets_has_tex(BB_THEME_TEX_PREVIEW));
	assert(!theme_assets_sound_get(BB_THEME_SFX_MOVE, &clip));
	assert(theme_assets_has_tex(BB_THEME_TEX_BOTTOM_BG));
	assert(theme_assets_has_tex(BB_THEME_TEX_SKETCH));
	assert(theme_assets_has_icon(theme_assets_icon_slot_by_name("play")));
	assert(theme_assets_budget_total(theme_assets_budget()) <= BB_THEME_LINEAR_BUDGET_GAME);

	/* Restore top on return to menu */
	theme_assets_restore_top();
	assert(theme_assets_has_tex(BB_THEME_TEX_TOP_BG));
	assert(theme_assets_sound_get(BB_THEME_SFX_MOVE, &clip));

	/* Regression: corrupt PNG/icon decode rolls back linear budget so subsequent valid assets fit. */
	char rdir[256];
	snprintf(rdir, sizeof(rdir), "%s/rollback-pack", tmp_dir);
	assert(mkdir(rdir, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/assets", rdir); assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/assets/icons", rdir); assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/theme.ini", rdir);
	write_text(sub, "[theme]\nname = Rollback Pack\n");
	snprintf(sub, sizeof(sub), "%s/assets/border.png", rdir); write_corrupt_png(sub, 128, 256);   /* 64 KiB corrupt */
	snprintf(sub, sizeof(sub), "%s/assets/rail_bg.png", rdir); write_dummy_png(sub, 128, 256, 0); /* 64 KiB valid */
	snprintf(sub, sizeof(sub), "%s/assets/btn_frame.png", rdir); write_dummy_png(sub, 128, 256, 0); /* 64 KiB valid */
	snprintf(sub, sizeof(sub), "%s/assets/icons/open.png", rdir); write_corrupt_png(sub, 32, 32); /* corrupt icon */
	assert(theme_pack_load_dir(rdir, "rollback-pack", &pack, err, sizeof(err)));
	assert(theme_assets_load(&pack));
	assert(!theme_assets_has_tex(BB_THEME_TEX_BORDER));
	assert(theme_assets_has_tex(BB_THEME_TEX_RAIL_BG));
	assert(theme_assets_has_tex(BB_THEME_TEX_BTN_FRAME));
	assert(theme_assets_budget()->chrome == 128u * 1024u);
	assert(theme_assets_budget()->icons == 0);
	assert(!theme_assets_has_icon(theme_assets_icon_slot_by_name("open")));
	theme_assets_shutdown();
}

static void test_r15_chrome(void)
{
	const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	r15_frame_geo left_frame, right_frame;
	r15_frame_layout(day, -1, -1, &left_frame);
	assert(left_frame.border_w == 5);
	assert(left_frame.rail_side == BB_THEME_RAIL_LEFT);
	assert(left_frame.rail.x == 5.0f && left_frame.rail.w == 70.0f);
	assert(left_frame.content.x == 75.0f && left_frame.content.w == 240.0f);
	assert(left_frame.divider_x == 75.0f);

	/* Right-side flip override */
	r15_frame_layout(day, BB_THEME_RAIL_RIGHT, 0, &right_frame);
	assert(right_frame.rail_side == BB_THEME_RAIL_RIGHT && !right_frame.show_labels);
	assert(right_frame.content.x == 5.0f && right_frame.content.w == 240.0f);
	assert(right_frame.rail.x == 245.0f && right_frame.divider_x == 245.0f);

	/* Inviolable rule: Back/Resume ALWAYS locked to bottom slot for 1..6 actions, even if passed first! */
	for (int n = 1; n <= 6; n++) {
		r15_rail_action acts[6];
		memset(acts, 0, sizeof(acts));
		acts[0] = (r15_rail_action){ .key = 2, .label = "Back", .badge = "B", .icon_id = 1, .theme_icon = -1, .is_back = true };
		for (int i = 1; i < n; i++) {
			acts[i] = (r15_rail_action){
				.key = (uint32_t)(10 + i), .label = "Act",
				.badge = (i == 2) ? NULL : "A",
				.icon_id = 1, .theme_icon = -1, .is_back = false
			};
		}
		r15_rail_geo rail;
		r15_rail_layout(&left_frame, acts, n, &rail);
		int expect_slots = (n > 4) ? 6 : 4;
		assert(rail.slot_count == expect_slots);
		assert(rail.compact == (n > 4));
		assert(rail.back_slot == expect_slots - 1);
		assert(rail.slots[expect_slots - 1].occupied);
		assert(rail.slots[expect_slots - 1].action_index == 0);
		/* Hit-testing hits Back strictly at bottom slot and hits every placed action. */
		const r15_rect *br = &rail.slots[expect_slots - 1].rect;
		assert(r15_rail_hit(&rail, br->x + br->w * 0.5f, br->y + br->h * 0.5f) == 0);
		for (int i = 1; i < n; i++) {
			const r15_rect *ar = &rail.slots[i - 1].rect;
			assert(rail.slots[i - 1].occupied && rail.slots[i - 1].action_index == i);
			assert(r15_rail_hit(&rail, ar->x + ar->w * 0.5f, ar->y + ar->h * 0.5f) == i);
		}
		/* Centered rail icons: icon_cx is strictly centered for every slot (no badge zig-zag). */
		for (int s = 0; s < rail.slot_count; s++) {
			const r15_rail_slot *sl = &rail.slots[s];
			assert(fabsf(sl->icon_cx - (sl->rect.x + sl->rect.w * 0.5f)) < 0.01f);
			if (rail.compact) {
				assert(fabsf(sl->icon_cy - (sl->rect.y + 12.5f)) < 0.01f);
			} else {
				assert(fabsf(sl->icon_cy - (sl->rect.y + 21.0f)) < 0.01f);
			}
		}
		/* Labels OFF centers icon_cy vertically in each button; icon size tokens grow without labels. */
		{
			r15_rail_geo nolbl;
			r15_rail_layout(&right_frame, acts, n, &nolbl);
			for (int s = 0; s < nolbl.slot_count; s++) {
				const r15_rail_slot *sl = &nolbl.slots[s];
				assert(fabsf(sl->icon_cx - (sl->rect.x + sl->rect.w * 0.5f)) < 0.01f);
				assert(fabsf(sl->icon_cy - (sl->rect.y + sl->rect.h * 0.5f)) < 0.01f);
			}
		}
		assert(R15_ICON_TEX_STD == 26.0f && R15_ICON_TEX_STD_NOLBL == 32.0f);
		assert(R15_ICON_TEX_COMPACT == 20.0f && R15_ICON_TEX_COMPACT_NOLBL == 26.0f);
		assert(R15_ICON_STD == 22.0f && R15_ICON_STD_NOLBL == 28.0f);
		assert(R15_ICON_COMPACT == 16.0f && R15_ICON_COMPACT_NOLBL == 22.0f);
		assert(R15_TAG_ICON_STD == 24.0f && R15_TAG_ICON_STD_NOLBL == 30.0f);
		assert(R15_TAG_ICON_COMPACT == 18.0f && R15_TAG_ICON_COMPACT_NOLBL == 24.0f);
		/* Regression: compact 6-row rail puts badge in top-right, icon clear of badge, and full-width label below both. */
		if (rail.compact) {
			for (int s = 0; s < rail.slot_count; s++) {
				const r15_rail_slot *sl = &rail.slots[s];
				if (!sl->occupied) continue;
				const r15_rail_action *act = &acts[sl->action_index];
				assert(sl->label_max_w >= 50.0f);
				assert(sl->label_x >= sl->rect.x && sl->label_x + sl->label_max_w <= sl->rect.x + sl->rect.w);
				assert(sl->label_y > sl->icon_cy + R15_ICON_COMPACT * 0.5f);
				if (act->badge && act->badge[0]) {
					assert(sl->icon_cx + R15_ICON_COMPACT * 0.5f <= sl->badge_rect.x);
					assert(sl->label_y > sl->badge_rect.y + sl->badge_rect.h);
				}
			}
		}
	}

	/* Ruled-line baseline exact formula across clamped row heights 20..26 */
	bb_theme_pack custom = *day;
	for (int rh = 20; rh <= 26; rh++) {
		custom.bottom.row_height = rh;
		custom.bottom.rule_offset_y = 34;
		r15_list_geo list;
		r15_list_layout(&custom, &left_frame.content, 1, false, &list);
		assert(list.visible_rows >= 7);
		for (int i = 0; i < list.visible_rows; i++) {
			int expect_rule = 34 + (1 + i) * rh;
			assert((int)list.rule_y[i] == expect_rule);
			assert((int)list.baseline_y[i] == expect_rule - R15_BASELINE_LIFT);
			assert(r15_list_hit(&list, list.area.x + 10.0f, list.row_band[i].y + 2.0f) == i);
		}
		r15_rect sb;
		assert(r15_scrollbar_rect(&list, 30, 5, &sb) && sb.h >= 14.0f);
		assert(!r15_scrollbar_rect(&list, list.visible_rows, 0, &sb));
	}

	/* Vertical A-Z strip: 27 cells ('#', 'A'..'Z') */
	r15_az_geo az;
	r15_az_layout(&left_frame.content, &az);
	assert(r15_az_char(0) == '#' && r15_az_char(1) == 'A' && r15_az_char(26) == 'Z');
	for (int i = 0; i < R15_AZ_COUNT; i++) {
		float cx = az.cells[i].x + az.cells[i].w * 0.5f;
		float cy = az.cells[i].y + az.cells[i].h * 0.5f;
		assert(r15_az_hit(&az, cx, cy) == i);
	}
	assert(r15_az_hit(&az, 0.0f, 0.0f) == -1);

	/* The in-game play panel's colours are theme tokens, set by every built-in look and never by a paper. */
	for (int b = 0; b < BB_THEME_BUILTIN_COUNT; b++) {
		const bb_theme_colors *c = &theme_pack_builtin((bb_theme_base)b)->colors;
		assert(c->play_bg && c->play_line && c->play_ink && c->play_lit_fill && c->play_lit_ink && c->play_cap);
		assert(r15_color_luma(c->play_bg) < 40 && r15_color_luma(c->play_lit_ink) > 150);
	}
}

static void test_boot_and_switch_asset_sync(const char *tmp_dir)
{
	char root[256], dir[384], sk_dir[512], path[640];
	snprintf(root, sizeof(root), "%s/sync_themes", tmp_dir);
	mkdir(root, 0777);
	snprintf(dir, sizeof(dir), "%s/sketch_pack", root);
	mkdir(dir, 0777);
	snprintf(path, sizeof(path), "%s/assets", dir);
	mkdir(path, 0777);
	snprintf(sk_dir, sizeof(sk_dir), "%s/assets/sketches", dir);
	mkdir(sk_dir, 0777);
	snprintf(path, sizeof(path), "%s/new3ds.png", sk_dir);
	write_dummy_png(path, 240, 190, 0);
	snprintf(path, sizeof(path), "%s/theme.ini", dir);
	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	fputs("[theme]\nformat = 1\nid = sketch-pack\nname = Sketch Pack\nbase = room-day\n", f);
	fclose(f);

	theme_assets_shutdown();
	theme_pack_registry_clear();
	const char *dirs[1] = { root };
	assert(theme_pack_scan_dirs(dirs, 1) == 1);
	assert(theme_assets_load_count() == 0);

	/* Boot sync loads the active theme once; repeated sync on the same theme is a no-op. */
	g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == 1);
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == 1);

	/* Switching to a different theme triggers a fresh load (including console sketch). */
	g_cfg.theme = BB_THEME_BUILTIN_COUNT;
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == 2);
	assert(theme_assets_has_tex(BB_THEME_TEX_SKETCH));
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == 2);

	/* theme_menu_refresh() / notify invalidates the cache so the next sync reloads. */
	theme_menu_refresh();
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == 3);
	assert(theme_assets_has_tex(BB_THEME_TEX_SKETCH));

	/* Switching back to a built-in theme triggers reload cleanly. */
	g_cfg.theme = BB_THEME_BASE_ROOM_NIGHT;
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == 4);

	theme_assets_shutdown();
	theme_pack_registry_clear();
}

static void put_le16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)(v & 0xFFu);
	p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v & 0xFFu);
	p[1] = (uint8_t)((v >> 8) & 0xFFu);
	p[2] = (uint8_t)((v >> 16) & 0xFFu);
	p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static void write_dummy_cfnt(const char *path, uint32_t total_size)
{
	assert(total_size >= 512u);
	uint8_t *buf = calloc(1, total_size);
	assert(buf != NULL);
	/* CFNT header (20 bytes) */
	memcpy(buf, "CFNT", 4);
	buf[4] = 0xFFu; buf[5] = 0xFEu;
	put_le16(buf + 6, 20u);
	put_le32(buf + 8, 0x03000000u);
	put_le32(buf + 12, total_size);
	put_le32(buf + 16, 4u);
	/* FINF block at 20 (32 bytes) */
	memcpy(buf + 20, "FINF", 4);
	put_le32(buf + 24, 32u);
	put_le32(buf + 36, 60u); /* tglp body */
	put_le32(buf + 40, total_size - 64u + 8u); /* cwdh body */
	put_le32(buf + 44, total_size - 32u + 8u); /* cmap body */
	/* TGLP block at 52 (32 bytes) + sheet data at 128 */
	uint32_t sheet_sz = total_size - 192u;
	memcpy(buf + 52, "TGLP", 4);
	put_le32(buf + 56, 32u);
	buf[60] = 16u; buf[61] = 24u; buf[62] = 18u; buf[63] = 16u;
	put_le32(buf + 64, sheet_sz);
	put_le16(buf + 68, 1u);   /* nSheets */
	put_le16(buf + 70, 11u);  /* GPU_A4 */
	put_le16(buf + 72, 8u);   /* nRows */
	put_le16(buf + 74, 8u);   /* nLines */
	put_le16(buf + 76, 32u);  /* sheetWidth (32x32 A4 = 512 B <= sheet_sz) */
	put_le16(buf + 78, 32u);  /* sheetHeight */
	put_le32(buf + 80, 128u); /* sheetData offset */
	/* CWDH block */
	memcpy(buf + total_size - 64u, "CWDH", 4);
	put_le32(buf + total_size - 60u, 32u);
	/* CMAP block */
	memcpy(buf + total_size - 32u, "CMAP", 4);
	put_le32(buf + total_size - 28u, 32u);

	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	assert(fwrite(buf, 1, total_size, f) == total_size);
	fclose(f);
	free(buf);
}

static void write_dummy_bbr(const char *path, const char magic[4], uint32_t total_size)
{
	FILE *f = fopen(path, "wb");
	assert(f != NULL);
	assert(fwrite(magic, 1, 4, f) == 4);
	for (uint32_t i = 4; i < total_size; i++) assert(fputc(0, f) == 0);
	fclose(f);
}

/* Patches one little-endian field of a written font. */
static void poke_le(const char *path, long off, uint32_t v, unsigned bytes)
{
	uint8_t b[4];
	put_le32(b, v);
	FILE *f = fopen(path, "r+b");
	assert(f != NULL);
	assert(fseek(f, off, SEEK_SET) == 0);
	assert(fwrite(b, 1, bytes, f) == bytes);
	fclose(f);
}

/* Font fixture layout for write_dummy_cfnt(path, 1024): FINF default glyph at 30, TGLP columns/rows at 72/74
 * (glyph total = sheets * columns * rows = 64), CWDH block at 960 (size 964, first 968, last 970, entries 976),
 * CMAP block at 992 (size 996, begin 1000, end 1002, method 1004, data 1012; both blocks are 32 bytes). */
enum { F_ALT = 30, F_COLS = 72, F_ROWS = 74, F_CWDH_SZ = 964, F_CWDH_LAST = 970,
       F_CMAP_BEGIN = 1000, F_CMAP_END = 1002, F_CMAP_METHOD = 1004, F_CMAP_DATA = 1012 };

/* The pack's own font, as the loader takes it: read once, checked, loaded (a theme font is custom, a built-in is not). */
static bool pack_font_loads(const bb_theme_pack *pack)
{
	assert(theme_assets_load(pack));
	return theme_assets_has_body_font() && theme_assets_body_font_is_custom();
}

static void font_rule_case(const char *path, const bb_theme_pack *pack, bool want_ok,
                           void (*patch)(const char *path))
{
	char out[BB_THEME_PATH_MAX];
	write_dummy_cfnt(path, 1024u);
	if (patch) patch(path);
	(void)out;
	assert(theme_assets_font_probe(path, BB_THEME_CAP_FONT_FILE, NULL) == want_ok);
	assert(pack_font_loads(pack) == want_ok);   /* the loader checks the same bytes it hands to the SDK */
}

static void p_table_ok(const char *p)
{
	poke_le(p, F_CMAP_BEGIN, 0x41u, 2); poke_le(p, F_CMAP_END, 0x43u, 2); poke_le(p, F_CMAP_METHOD, 1u, 2);
	poke_le(p, F_CMAP_DATA, 0u, 2); poke_le(p, F_CMAP_DATA + 2, 63u, 2); poke_le(p, F_CMAP_DATA + 4, 0xFFFFu, 2);
}
static void p_scan_ok(const char *p)
{
	poke_le(p, F_CMAP_METHOD, 2u, 2); poke_le(p, F_CMAP_DATA, 2u, 2);
	poke_le(p, F_CMAP_DATA + 2, 0x41u, 2); poke_le(p, F_CMAP_DATA + 4, 5u, 2);
	poke_le(p, F_CMAP_DATA + 6, 0x42u, 2); poke_le(p, F_CMAP_DATA + 8, 63u, 2);
}
static void p_direct_ok(const char *p) { poke_le(p, F_CMAP_END, 9u, 2); poke_le(p, F_CMAP_DATA, 54u, 2); }
static void p_cwdh_ok(const char *p) { poke_le(p, F_CWDH_LAST, 4u, 2); }
static void p_cmap_backwards(const char *p) { poke_le(p, F_CMAP_BEGIN, 9u, 2); poke_le(p, F_CMAP_END, 3u, 2); }
static void p_table_too_long(const char *p) { p_table_ok(p); poke_le(p, F_CMAP_END, 0x41u + 99u, 2); }
static void p_table_glyph_past_total(const char *p) { p_table_ok(p); poke_le(p, F_CMAP_DATA + 2, 64u, 2); }
static void p_scan_count_too_big(const char *p) { p_scan_ok(p); poke_le(p, F_CMAP_DATA, 100u, 2); }
static void p_scan_glyph_past_total(const char *p) { p_scan_ok(p); poke_le(p, F_CMAP_DATA + 8, 64u, 2); }
static void p_direct_past_total(const char *p) { p_direct_ok(p); poke_le(p, F_CMAP_DATA, 55u, 2); }
static void p_cmap_method(const char *p) { poke_le(p, F_CMAP_METHOD, 7u, 2); }
static void p_cwdh_past_block(const char *p) { poke_le(p, F_CWDH_LAST, 40u, 2); }
static void p_cwdh_backwards(const char *p) { poke_le(p, F_CWDH_LAST, 4u, 2); poke_le(p, F_CWDH_LAST - 2, 5u, 2); }
static void p_cwdh_past_total(const char *p)
{
	/* Two glyphs in all, a CWDH that fits its own (enlarged) block but names glyph 5. */
	poke_le(p, F_COLS, 1u, 2); poke_le(p, F_ROWS, 2u, 2);
	poke_le(p, F_CWDH_SZ, 64u, 4); poke_le(p, F_CWDH_LAST, 5u, 2);
}
static void p_cwdh_root_absent(const char *p) { poke_le(p, 40, 0u, 4); }   /* libctru follows the root unconditionally */
static void p_cmap_root_absent(const char *p) { poke_le(p, 44, 0u, 4); }
static void p_finf_size_wraps(const char *p) { poke_le(p, 24, 0xFFFFFFF0u, 4); }   /* 20 + size wraps in 32 bits */
static void p_sheets_over_block(const char *p) { poke_le(p, 64, 848u, 4); }   /* sheet data (128 + 848) runs into the CWDH body at 968 */
static void p_sheet_unaligned(const char *p) { poke_le(p, 80, 130u, 4); }   /* the first sheet at an address that is not 8-byte aligned */
static void p_stride_unaligned(const char *p)   /* two small sheets whose size is not a multiple of 8 */
{
	poke_le(p, 76, 16u, 2); poke_le(p, 78, 16u, 2); poke_le(p, 68, 2u, 2); poke_le(p, 64, 130u, 4);
}
static void p_stride_aligned(const char *p) { poke_le(p, 76, 16u, 2); poke_le(p, 78, 16u, 2); poke_le(p, 68, 2u, 2); poke_le(p, 64, 136u, 4); }
static void p_default_glyph(const char *p) { poke_le(p, F_ALT, 64u, 2); }
static void p_sheets_past_file(const char *p) { poke_le(p, 68, 8u, 2); }

/* A damaged CMAP/CWDH body must be refused by both checks, whatever its header says. */
static void test_font_content_rules(const char *tmp_dir)
{
	char dir[256], path[320];
	snprintf(dir, sizeof(dir), "%s/font-rules", tmp_dir);
	assert(mkdir(dir, 0755) == 0);
	snprintf(path, sizeof(path), "%s/assets", dir); assert(mkdir(path, 0755) == 0);
	snprintf(path, sizeof(path), "%s/theme.ini", dir);
	write_text(path, "[theme]\nname = Font Rules\nbase = room-day\nfont = custom\n");
	snprintf(path, sizeof(path), "%s/assets/font.bcfnt", dir);
	write_dummy_cfnt(path, 1024u);
	bb_theme_pack pack;
	char err[96] = {0};
	assert(theme_pack_load_dir(dir, "font-rules", &pack, err, sizeof(err)));

	font_rule_case(path, &pack, true, NULL);
	font_rule_case(path, &pack, true, p_table_ok);
	font_rule_case(path, &pack, true, p_scan_ok);
	font_rule_case(path, &pack, true, p_direct_ok);
	font_rule_case(path, &pack, true, p_cwdh_ok);
	font_rule_case(path, &pack, false, p_cmap_backwards);
	font_rule_case(path, &pack, false, p_table_too_long);
	font_rule_case(path, &pack, false, p_table_glyph_past_total);
	font_rule_case(path, &pack, false, p_scan_count_too_big);
	font_rule_case(path, &pack, false, p_scan_glyph_past_total);
	font_rule_case(path, &pack, false, p_direct_past_total);
	font_rule_case(path, &pack, false, p_cmap_method);
	font_rule_case(path, &pack, false, p_cwdh_past_block);
	font_rule_case(path, &pack, false, p_cwdh_backwards);
	font_rule_case(path, &pack, false, p_cwdh_past_total);
	font_rule_case(path, &pack, false, p_default_glyph);
	font_rule_case(path, &pack, false, p_sheet_unaligned);
	font_rule_case(path, &pack, false, p_stride_unaligned);
	font_rule_case(path, &pack, true, p_stride_aligned);
	font_rule_case(path, &pack, false, p_cwdh_root_absent);
	font_rule_case(path, &pack, false, p_cmap_root_absent);
	font_rule_case(path, &pack, false, p_finf_size_wraps);
	font_rule_case(path, &pack, false, p_sheets_over_block);
	font_rule_case(path, &pack, false, p_sheets_past_file);
}

static void test_v2_builtins_fonts_and_room_assets(const char *tmp_dir, const char *repo_root)
{
	/* 1. All 4 built-in themes load from assets/romfs/themes/<id>/theme.ini in order. */
	char romfs_themes[512];
	snprintf(romfs_themes, sizeof(romfs_themes), "%s/assets/romfs/themes", repo_root);
	assert(theme_pack_load_builtins_dir(romfs_themes) == BB_THEME_BUILTIN_COUNT);

	const bb_theme_pack *day = theme_pack_get(BB_THEME_BASE_ROOM_DAY);
	const bb_theme_pack *night = theme_pack_get(BB_THEME_BASE_ROOM_NIGHT);
	const bb_theme_pack *psx = theme_pack_get(BB_THEME_BASE_PSX3D);
	const bb_theme_pack *simple = theme_pack_get(BB_THEME_BASE_SIMPLE);
	assert(day->is_builtin && !strcmp(day->id, "room-day") && !strcmp(day->saved_id, "day") && !strcmp(day->name, "Room (Day)"));
	assert(night->is_builtin && !strcmp(night->id, "room-night") && !strcmp(night->saved_id, "night") && !strcmp(night->name, "Room (Night)"));
	assert(psx->is_builtin && !strcmp(psx->id, "psx3d") && !strcmp(psx->saved_id, "psx3d") && !strcmp(psx->name, "PSX3D"));
	assert(simple->is_builtin && !strcmp(simple->id, "simple") && !strcmp(simple->saved_id, "simple") && !strcmp(simple->name, "Simple"));

	/* Warm aged notebook paper + Kalam hand font + sketch/marker for Room themes; clean for PSX3D & Simple. */
	assert(day->colors.surface == BB_THEME_RGB(0xEB, 0xD3, 0x96));
	assert(day->colors.surface_alt == BB_THEME_RGB(0xD5, 0xB5, 0x6A));
	assert(day->font == BB_THEME_FONT_HAND);
	assert(day->bottom.button_style == BB_THEME_BTN_SKETCH);
	assert(day->bottom.highlight_style == BB_THEME_HL_MARKER);

	assert(night->colors.surface == BB_THEME_RGB(0xD4, 0xBC, 0x88));
	assert(night->colors.surface_alt == BB_THEME_RGB(0xB9, 0x9B, 0x5E));
	assert(night->font == BB_THEME_FONT_HAND);
	assert(night->bottom.button_style == BB_THEME_BTN_SKETCH);
	assert(night->bottom.highlight_style == BB_THEME_HL_MARKER);

	assert(psx->font == BB_THEME_FONT_CLEAN);
	assert(simple->font == BB_THEME_FONT_CLEAN);

	/* 2. Shipped RomFS hand.bcfnt (Kalam Bold) passes CFNT header probe & size cap. */
	char hand_path[512];
	size_t hand_bytes = 0;
	snprintf(hand_path, sizeof(hand_path), "%s/assets/romfs/font/hand.bcfnt", repo_root);
	assert(theme_assets_font_probe(hand_path, BB_THEME_CAP_FONT_FILE, &hand_bytes));
	assert(hand_bytes > 1024u && hand_bytes <= BB_THEME_CAP_FONT_FILE);
	/* A short read of the one read that feeds both the check and the load is a refused font, never a half-read buffer. */
	g_short_read = true;
	assert(!theme_assets_font_probe(hand_path, BB_THEME_CAP_FONT_FILE, NULL) && !g_short_read);
	assert(theme_assets_font_probe(hand_path, BB_THEME_CAP_FONT_FILE, NULL));

	/* 3. Safety fallback when RomFS themes folder is missing or unreadable. */
	assert(theme_pack_load_builtins_dir("/nonexistent/romfs/themes") == 0);
	assert(!strcmp(theme_pack_builtin(BB_THEME_BASE_ROOM_DAY)->name, "Room (Day)"));
	assert(theme_pack_builtin(BB_THEME_BASE_ROOM_DAY)->font == BB_THEME_FONT_HAND);
	assert(theme_pack_load_builtins_dir(romfs_themes) == BB_THEME_BUILTIN_COUNT);

	/* 4. Custom SD theme with valid font.bcfnt, room.bbr, props.bbr, and poster.png. */
	char vdir[256], sub[384], out[BB_THEME_PATH_MAX];
	snprintf(vdir, sizeof(vdir), "%s/custom-room", tmp_dir);
	assert(mkdir(vdir, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/assets", vdir); assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/theme.ini", vdir);
	write_text(sub, "[theme]\nname = Custom Room\nbase = room-day\ntop_mode = room\nfont = custom\n");
	snprintf(sub, sizeof(sub), "%s/assets/font.bcfnt", vdir); write_dummy_cfnt(sub, 4096);
	snprintf(sub, sizeof(sub), "%s/assets/room.bbr", vdir); write_dummy_bbr(sub, "BBR1", 1024);
	snprintf(sub, sizeof(sub), "%s/assets/props.bbr", vdir); write_dummy_bbr(sub, "BBR1", 256);
	snprintf(sub, sizeof(sub), "%s/assets/poster.png", vdir); write_dummy_png(sub, 128, 128, 0);

	bb_theme_pack pack;
	char err[96] = {0};
	assert(theme_pack_load_dir(vdir, "custom-room", &pack, err, sizeof(err)));
	assert(pack.font == BB_THEME_FONT_CUSTOM);
	assert(theme_pack_font_path(&pack, out, sizeof(out)) && strstr(out, "assets/font.bcfnt"));
	assert(theme_pack_room_path(&pack, out, sizeof(out)) && strstr(out, "assets/room.bbr"));
	assert(theme_pack_props_path(&pack, out, sizeof(out)) && strstr(out, "assets/props.bbr"));
	assert(theme_pack_poster_path(&pack, out, sizeof(out)) && strstr(out, "assets/poster.png"));

	uint32_t gen0 = theme_assets_font_gen();
	assert(theme_assets_load(&pack));
	uint32_t gen1 = theme_assets_font_gen();
	assert(gen1 > gen0);
	assert(theme_assets_has_body_font() && theme_assets_body_font_is_custom());
	assert(theme_assets_has_tex(BB_THEME_TEX_POSTER));
	/* The poster is menu-only. The chosen face survives release and restore. */
	theme_assets_release_top();
	uint32_t gen2 = theme_assets_font_gen();
	assert(gen2 == gen1);
	assert(theme_assets_has_body_font());
	assert(!theme_assets_has_tex(BB_THEME_TEX_POSTER));
	theme_assets_restore_top();
	uint32_t gen3 = theme_assets_font_gen();
	assert(gen3 == gen2);
	assert(theme_assets_has_body_font() && theme_assets_body_font_is_custom());
	assert(theme_assets_has_tex(BB_THEME_TEX_POSTER));

	/* Non-room top_mode ignores custom room.bbr and falls back to built-in path. */
	bb_theme_pack non_room = pack;
	non_room.top_mode = BB_THEME_TOP_SOLID;
	assert(theme_pack_room_path(&non_room, out, sizeof(out)) && !strcmp(out, "romfs:/room/room.bbr"));

	/* 5. Corrupt & oversized font.bcfnt, room.bbr, and poster.png fall back cleanly. */
	char bdir[256];
	snprintf(bdir, sizeof(bdir), "%s/bad-v2", tmp_dir);
	assert(mkdir(bdir, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/assets", bdir); assert(mkdir(sub, 0755) == 0);
	snprintf(sub, sizeof(sub), "%s/theme.ini", bdir);
	write_text(sub, "[theme]\nname = Bad V2\nbase = room-day\ntop_mode = room\nfont = clean\n");
	snprintf(sub, sizeof(sub), "%s/assets/font.bcfnt", bdir); write_dummy_bbr(sub, "NOPE", 256); /* wrong magic */
	snprintf(sub, sizeof(sub), "%s/assets/room.bbr", bdir); write_dummy_bbr(sub, "JUNK", 256); /* wrong magic */
	snprintf(sub, sizeof(sub), "%s/assets/poster.png", bdir); write_dummy_png(sub, 256, 256, 0); /* > 128x128 */

	assert(theme_pack_load_dir(bdir, "bad-v2", &pack, err, sizeof(err)));
	assert(!pack_font_loads(&pack));
	assert(theme_pack_room_path(&pack, out, sizeof(out)) && !strcmp(out, "romfs:/room/room.bbr"));
	assert(!theme_pack_poster_path(&pack, out, sizeof(out)));
	assert(theme_assets_load(&pack));
	assert(!theme_assets_has_body_font());
	assert(!theme_assets_has_tex(BB_THEME_TEX_POSTER));

	/* Oversized font (> 640 KiB) rejected cleanly. */
	snprintf(sub, sizeof(sub), "%s/assets/font.bcfnt", bdir);
	write_dummy_cfnt(sub, BB_THEME_CAP_FONT_FILE + 64u);
	assert(!pack_font_loads(&pack));

	/* Corrupt CFNT: valid magic/size but out-of-bounds TGLP sheetData rejected by both validators. */
	write_dummy_cfnt(sub, 1024u);
	{
		FILE *cf = fopen(sub, "r+b");
		assert(cf != NULL);
		uint8_t bad_sz[4] = { 0xFFu, 0xFFu, 0x0Fu, 0x00u }; /* sheetSize = ~1 MiB > 1024 */
		assert(fseek(cf, 64, SEEK_SET) == 0);
		assert(fwrite(bad_sz, 1, 4, cf) == 4);
		fclose(cf);
	}
	assert(!pack_font_loads(&pack));
	assert(!theme_assets_font_probe(sub, BB_THEME_CAP_FONT_FILE, NULL));

	/* Corrupt CFNT: nBlocks = 1 (missing TGLP/CWDH/CMAP) rejected. */
	write_dummy_cfnt(sub, 1024u);
	{
		FILE *cf = fopen(sub, "r+b");
		assert(cf != NULL);
		uint8_t bad_nb[4] = { 1u, 0u, 0u, 0u };
		assert(fseek(cf, 16, SEEK_SET) == 0);
		assert(fwrite(bad_nb, 1, 4, cf) == 4);
		fclose(cf);
	}
	assert(!pack_font_loads(&pack));
	assert(!theme_assets_font_probe(sub, BB_THEME_CAP_FONT_FILE, NULL));

	/* Corrupt CFNT: undersized sheet_sz (< sw * sh * bpp / 8) rejected by both validators. */
	write_dummy_cfnt(sub, 1024u);
	{
		FILE *cf = fopen(sub, "r+b");
		assert(cf != NULL);
		uint8_t tiny_sz[4] = { 16u, 0u, 0u, 0u }; /* 16 B < 32*32*4/8 = 512 B */
		assert(fseek(cf, 64, SEEK_SET) == 0);
		assert(fwrite(tiny_sz, 1, 4, cf) == 4);
		fclose(cf);
	}
	assert(!pack_font_loads(&pack));
	assert(!theme_assets_font_probe(sub, BB_THEME_CAP_FONT_FILE, NULL));

	/* Corrupt CFNT: bad CWDH next pointer (out of bounds) rejected by probe. */
	write_dummy_cfnt(sub, 1024u);
	{
		FILE *cf = fopen(sub, "r+b");
		assert(cf != NULL);
		uint8_t bad_next[4];
		put_le32(bad_next, 99999u);
		/* CWDH body is at 1024 - 64 + 8 = 968; next is at +4 = 972 */
		assert(fseek(cf, 972, SEEK_SET) == 0);
		assert(fwrite(bad_next, 1, 4, cf) == 4);
		fclose(cf);
	}
	assert(!theme_assets_font_probe(sub, BB_THEME_CAP_FONT_FILE, NULL));

	/* Corrupt CFNT: self-looping CMAP next pointer rejected by cycle check. */
	write_dummy_cfnt(sub, 1024u);
	{
		FILE *cf = fopen(sub, "r+b");
		assert(cf != NULL);
		uint8_t self_next[4];
		put_le32(self_next, 1000u); /* CMAP body is at 1024 - 32 + 8 = 1000 */
		/* CMAP next is at body + 8 = 1008 */
		assert(fseek(cf, 1008, SEEK_SET) == 0);
		assert(fwrite(self_next, 1, 4, cf) == 4);
		fclose(cf);
	}
	assert(!theme_assets_font_probe(sub, BB_THEME_CAP_FONT_FILE, NULL));

	/* RomFS hand-drawn notebook UI textures exist and probe cleanly. */
	static const char *const boxes[] = {
		"sketch_box_1.png"
	};
	for (size_t i = 0; i < sizeof(boxes) / sizeof(boxes[0]); i++) {
		snprintf(sub, sizeof(sub), "%s/assets/romfs/ui/%s", repo_root, boxes[i]);
		assert(theme_assets_png_probe(sub, 16u * 1024u, 128, 64, NULL, NULL, NULL));
	}
	/* Hand-drawn buttons are the plain letter in the theme font now: no circled badge pictures ship */
	static const char *const gone[] = {
		"sketch_circle.png", "sketch_badge_a.png", "sketch_badge_b.png",
		"sketch_badge_x.png", "sketch_badge_y.png", "sketch_badge_l.png", "sketch_badge_r.png"
	};
	for (size_t i = 0; i < sizeof(gone) / sizeof(gone[0]); i++) {
		snprintf(sub, sizeof(sub), "%s/assets/romfs/ui/%s", repo_root, gone[i]);
		assert(access(sub, F_OK) != 0);
	}
	static const char *const markers[] = { "marker_swipe_1.png", "marker_swipe_2.png" };
	for (size_t i = 0; i < sizeof(markers) / sizeof(markers[0]); i++) {
		snprintf(sub, sizeof(sub), "%s/assets/romfs/ui/%s", repo_root, markers[i]);
		assert(theme_assets_png_probe(sub, 16u * 1024u, 256, 32, NULL, NULL, NULL));
	}
	static const char *const icons[] = {
		"play", "open", "share", "settings", "back", "fav", "sort", "info",
		"slots", "load", "change", "reset", "trash", "import",
		"pause", "ff", "rewind", "notes", "eraser", "check", "cross", "quit"
	};
	for (size_t i = 0; i < sizeof(icons) / sizeof(icons[0]); i++) {
		int iw = 0, ih = 0;
		assert(theme_assets_icon_slot_by_name(icons[i]) >= 0);
		snprintf(sub, sizeof(sub), "%s/assets/romfs/ui/icons/%s.png", repo_root, icons[i]);
		assert(theme_assets_png_probe(sub, BB_THEME_CAP_ICON_FILE,
		                              BB_THEME_CAP_ICON_MAX_DIM, BB_THEME_CAP_ICON_MAX_DIM,
		                              &iw, &ih, NULL));
		assert(iw == 32 && ih == 32);
	}

	theme_assets_shutdown();
	theme_pack_reset_builtins();
}

/* Customize > Button style / Font override the theme; changing one reloads the assets. */
static void test_button_style_and_font_overrides(const char *repo_root)
{
	char romfs_themes[512];
	snprintf(romfs_themes, sizeof(romfs_themes), "%s/assets/romfs/themes", repo_root);
	assert(theme_pack_load_builtins_dir(romfs_themes) == BB_THEME_BUILTIN_COUNT);
	theme_assets_shutdown();

	assert(r15_button_style_pref() == -1);
	test_button_style = 1;
	assert(r15_button_style_pref() == 1);
	test_button_style = 0;
	assert(r15_button_style_pref() == 0);
	test_button_style = -1;

	/* Changing either override makes the next sync reload; an unchanged one does not. */
	g_cfg.theme = BB_THEME_BASE_PSX3D;
	assert(theme_assets_sync_active());
	uint32_t n = theme_assets_load_count();
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == n);
	assert(!theme_assets_has_body_font());   /* PSX3D: the clean system font */

	test_ui_font = "hand";                        /* Handwritten on a clean theme */
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == n + 1);
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == n + 1);
	test_ui_font = "clean";                        /* Clean again */
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == n + 2);
	assert(!theme_assets_has_body_font());

	test_button_style = 0;                   /* Hand-drawn buttons on a clean theme */
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == n + 3);
	test_button_style = 1;
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == n + 4);
	assert(!theme_assets_has_tex(BB_THEME_TEX_SKETCH_BOX_1));
	test_button_style = -1;
	test_ui_font = "";
	assert(theme_assets_sync_active());
	assert(theme_assets_load_count() == n + 5);

	/* Room (Day) is a hand theme: Clean buttons drop its sketch art and Clean font its hand font. */
	g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
	test_button_style = 1;
	test_ui_font = "clean";
	assert(theme_assets_sync_active());
	assert(!theme_assets_has_tex(BB_THEME_TEX_SKETCH_BOX_1));
	assert(!theme_assets_has_body_font());
	test_button_style = -1;
	test_ui_font = "";

	theme_assets_shutdown();
	theme_pack_reset_builtins();
}

/* Customize > Paper: four presets on top of any theme; the theme keeps its top screen, fonts, buttons and row grid. */
static void test_paper_overrides(const char *repo_root)
{
	char romfs_themes[512];
	snprintf(romfs_themes, sizeof(romfs_themes), "%s/assets/romfs/themes", repo_root);
	assert(theme_pack_load_builtins_dir(romfs_themes) == BB_THEME_BUILTIN_COUNT);
	theme_assets_shutdown();
	static const struct {
		bb_theme_paper_style paper;
		bb_theme_border_style border;
		bool double_margin;
		uint32_t surface, ink, margin, highlight;
	} want[BB_THEME_PAPER_PREF_COUNT] = {
		{ BB_THEME_PAPER_RULED, BB_THEME_BORDER_WOOD, false,
		  BB_THEME_RGB(0xEB, 0xD3, 0x96), BB_THEME_RGB(0x1E, 0x14, 0x0C), BB_THEME_RGBA(0xC2, 0x4E, 0x46, 0x94), BB_THEME_RGBA(0xF0, 0xBE, 0x38, 0xD8) },
		{ BB_THEME_PAPER_GRID, BB_THEME_BORDER_SOLID, false,
		  BB_THEME_RGB(0x18, 0x34, 0x6E), BB_THEME_RGB(0xF0, 0xF6, 0xFF), BB_THEME_RGBA(0xD6, 0x78, 0x60, 0xD2), BB_THEME_RGBA(0xBA, 0x5C, 0x16, 0xDC) },
		{ BB_THEME_PAPER_RULED, BB_THEME_BORDER_SOLID, false,
		  BB_THEME_RGB(0x1B, 0x1A, 0x1C), BB_THEME_RGB(0xF8, 0xF7, 0xF2), BB_THEME_RGBA(0xB0, 0x44, 0x42, 0xC8), BB_THEME_RGBA(0x96, 0x7A, 0x1A, 0xD6) },
		{ BB_THEME_PAPER_RULED, BB_THEME_BORDER_SOLID, true,
		  BB_THEME_RGB(0x16, 0x3A, 0x2E), BB_THEME_RGB(0xF6, 0xF4, 0xE4), BB_THEME_RGBA(0xCE, 0x68, 0x60, 0xD2), BB_THEME_RGBA(0xBA, 0x8C, 0x26, 0xB8) },
	};
	for (int base = 0; base < BB_THEME_BUILTIN_COUNT; base++) {
		g_cfg.theme = base;
		const bb_theme_pack *plain = theme_pack_get(base);
		test_paper_style = -1;
		assert(theme_pack_active() == plain);   /* Theme: the pack itself, untouched */
		bb_theme_pack keep = *plain;
		for (int p = 0; p < BB_THEME_PAPER_PREF_COUNT; p++) {
			test_paper_style = p;
			const bb_theme_pack *eff = theme_pack_active();
			assert(eff && eff != plain);
			assert(eff->bottom.paper_style == want[p].paper);
			assert(eff->bottom.border_style == want[p].border);
			assert(eff->bottom.double_margin == want[p].double_margin);
			assert(eff->colors.surface == want[p].surface && eff->colors.ink == want[p].ink);
			assert(eff->colors.margin_line == want[p].margin && eff->colors.rail_divider == want[p].margin);
			assert(eff->colors.select_fill == want[p].highlight);
			/* what the theme keeps */
			assert(eff->top_mode == keep.top_mode && eff->base == keep.base && eff->font == keep.font);
			assert(eff->terms == keep.terms && eff->display_font == keep.display_font);
			assert(eff->bottom.button_style == keep.bottom.button_style);
			assert(eff->bottom.highlight_style == keep.bottom.highlight_style);
			assert(eff->bottom.row_height == keep.bottom.row_height);
			assert(eff->bottom.rule_offset_y == keep.bottom.rule_offset_y);
			assert(eff->bottom.rail_side_default == keep.bottom.rail_side_default);
			assert(eff->bottom.border_width == keep.bottom.border_width);
			assert(!strcmp(eff->id, keep.id) && !strcmp(eff->saved_id, keep.saved_id) && !strcmp(eff->dir, keep.dir));
			assert(eff->asset_mask == keep.asset_mask && eff->is_builtin == keep.is_builtin);
			assert(eff->colors.top_bg == keep.colors.top_bg && eff->colors.room_light == keep.colors.room_light &&
			       eff->colors.room_shade == keep.colors.room_shade && eff->colors.top_grid == keep.colors.top_grid);
			/* the theme's own pack is never modified */
			assert(!memcmp(plain, &keep, sizeof(keep)));
		}
		test_paper_style = 7;                   /* out of range: the theme */
		assert(theme_pack_active() == plain);
		test_paper_style = -1;
	}

	/* Notebook is exactly Room (Day)'s own paper: choosing it on Room (Day) changes nothing on the bottom screen. */
	g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
	test_paper_style = 0;
	assert(!memcmp(&theme_pack_active()->colors, &theme_pack_get(BB_THEME_BASE_ROOM_DAY)->colors, offsetof(bb_theme_colors, top_bg)));
	assert(theme_pack_active()->bottom.paper_style == theme_pack_get(BB_THEME_BASE_ROOM_DAY)->bottom.paper_style);
	assert(theme_pack_active()->bottom.border_style == theme_pack_get(BB_THEME_BASE_ROOM_DAY)->bottom.border_style);

	/* On dark papers every ink is light and every surface dark: no dark-on-dark text, buttons or markers. */
	for (int p = 1; p < BB_THEME_PAPER_PREF_COUNT; p++) {
		g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
		test_paper_style = p;
		const bb_theme_colors *c = &theme_pack_active()->colors;
		assert(r15_color_luma(c->surface) < 80);
		assert(r15_color_luma(c->ink) > 200 && r15_color_luma(c->btn_ink) > 200 && r15_color_luma(c->btn_border) > 180);
		assert(r15_color_luma(c->ink_muted) > 140 && r15_color_luma(c->badge_text) > 200 && r15_color_luma(c->pad_ink) > 200);
		assert(r15_color_luma(c->badge_bg) < 40 && r15_color_luma(c->btn_badge_bg) < 40);
		assert(r15_color_luma(c->select_text) > 200 && r15_color_luma(c->select_bar) > 120);
		assert(r15_color_luma(c->select_fill) < r15_color_luma(c->select_text));
	}
	test_paper_style = -1;

	/* Changing the paper makes the next asset sync reload; an unchanged one does not. */
	g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
	assert(theme_assets_sync_active());
	uint32_t n = theme_assets_load_count();
	assert(theme_assets_sync_active() && theme_assets_load_count() == n);
	test_paper_style = 1;
	assert(theme_assets_sync_active() && theme_assets_load_count() == n + 1);
	assert(theme_assets_sync_active() && theme_assets_load_count() == n + 1);
	test_paper_style = -1;
	assert(theme_assets_sync_active() && theme_assets_load_count() == n + 2);

	theme_assets_shutdown();
	theme_pack_reset_builtins();
}

/* Blue grid: every row's text baseline (r15_rule_y) is a strong horizontal line, for every row height
 * and rule offset a theme can ask for; two fine lines split each row; the vertical grid hangs off the divider. */
static void test_blue_grid_alignment(const char *repo_root)
{
	char romfs_themes[512];
	snprintf(romfs_themes, sizeof(romfs_themes), "%s/assets/romfs/themes", repo_root);
	assert(theme_pack_load_builtins_dir(romfs_themes) == BB_THEME_BUILTIN_COUNT);
	assert(R15_GRID_STEP == 8.0f && R15_GRID_STRONG_EVERY == 3 && R15_GRID_SUBDIV == 3);
	for (int row_h = BB_THEME_ROW_H_MIN; row_h <= BB_THEME_ROW_H_MAX; row_h++) {
		for (int off = BB_THEME_RULE_Y_MIN; off <= BB_THEME_RULE_Y_MAX; off++) {
			bb_theme_pack pack = *theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
			pack.bottom.row_height = row_h;
			pack.bottom.rule_offset_y = off;
			pack.bottom.paper_style = BB_THEME_PAPER_GRID;
			for (int rail = 0; rail < 2; rail++) {
				r15_frame_geo frame;
				r15_frame_layout(&pack, rail, -1, &frame);
				int top = (int)frame.inner.y, bottom = (int)(frame.inner.y + frame.inner.h);
				int strong[64], fine[96], ns = 0, nf = 0;
				int first = r15_grid_first_strong(r15_rule_y(&pack, 0), row_h, top);
				assert(first <= top && first > top - row_h);
				for (int sy = first; sy < bottom; sy += row_h) {
					if (sy >= top) { assert(ns < 64); strong[ns++] = sy; }
					for (int k = 1; k < R15_GRID_SUBDIV; k++) {
						int y = r15_grid_sub_y(sy, row_h, k);
						assert(y > sy && y < sy + row_h);
						if (y >= top && y < bottom) { assert(nf < 96); fine[nf++] = y; }
					}
				}
				/* every text baseline sits exactly on a strong line (and the baseline is the rule) */
				for (int i = 0; r15_rule_y(&pack, i) < bottom; i++) {
					int y = r15_rule_y(&pack, i), hit = 0;
					assert(r15_baseline_y(&pack, i) + R15_BASELINE_LIFT == y);
					for (int j = 0; j < ns; j++) hit += strong[j] == y;
					assert(hit == 1);
				}
				/* the grid goes on above the first rule, in whole rows, and no fine line touches a strong one */
				for (int j = 1; j < ns; j++) assert(strong[j] - strong[j - 1] == row_h);
				assert(strong[0] - row_h < top);
				for (int j = 0; j < nf; j++)
					for (int m = 0; m < ns; m++) assert(fine[j] != strong[m]);
				/* cells of ~8 px: 6..9 for every legal row height */
				int a = r15_grid_sub_y(first, row_h, 1) - first, b = r15_grid_sub_y(first, row_h, 2) - r15_grid_sub_y(first, row_h, 1);
				int c = row_h - (r15_grid_sub_y(first, row_h, 2) - first);
				assert(a >= 6 && a <= 9 && b >= 6 && b <= 9 && c >= 6 && c <= 9);
			}
		}
	}
	/* strong lines read brighter than fine ones, yet quiet: a small step toward the muted ink */
	uint32_t fine = BB_THEME_RGBA(0x26, 0x46, 0x83, 0xFF), muted = BB_THEME_RGB(0xAA, 0xC2, 0xE8);
	uint32_t strong = r15_color_mix(fine, muted, R15_GRID_STRONG_MIX);
	assert((strong >> 24) == 0xFFu);
	assert(r15_color_luma(strong) > r15_color_luma(fine) && r15_color_luma(strong) < r15_color_luma(muted));
	assert(r15_color_mix(fine, muted, 0) == fine && r15_color_mix(fine, muted, 255) == (muted & 0x00ffffffu) + 0xff000000u);
	theme_pack_reset_builtins();
}

static void copy_file(const char *src, const char *dst)
{
	FILE *in = fopen(src, "rb"), *out = fopen(dst, "wb");
	assert(in && out);
	char buf[8192];
	size_t n;
	while ((n = fread(buf, 1, sizeof(buf), in)) > 0) assert(fwrite(buf, 1, n, out) == n);
	fclose(in);
	fclose(out);
}

static int icons_loaded(void)
{
	int n = 0;
	for (int i = 0; i < BB_THEME_CAP_ICON_MAX_COUNT; i++) n += theme_assets_has_icon(i);
	return n;
}

static bool has_icon_named(const char *name) { return theme_assets_has_icon(theme_assets_icon_slot_by_name(name)); }

/* The shipped fonts: six choices, three added (Mono, Pixel, Rounded) with their licences; Classic is the title font. */
static void test_shipped_fonts(const char *repo_root)
{
	static const char *const files[] = { "hand", "title", "mono", "pixel", "rounded" };
	char path[512];
	for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
		size_t bytes = 0;
		snprintf(path, sizeof(path), "%s/assets/romfs/font/%s.bcfnt", repo_root, files[i]);
		assert(theme_assets_font_probe(path, BB_THEME_CAP_FONT_FILE, &bytes));
		assert(bytes <= 550u * 1024u);   /* one sheet */
	}
	static const char *const licences[] = { "Kalam-OFL.txt", "JetBrainsMono-OFL.txt", "PixelifySans-OFL.txt", "Nunito-OFL.txt", "OFL.txt" };
	for (size_t i = 0; i < sizeof(licences) / sizeof(licences[0]); i++) {
		snprintf(path, sizeof(path), "%s/assets/romfs/font/%s", repo_root, licences[i]);
		FILE *f = fopen(path, "rb");
		char text[256] = { 0 };
		assert(f && fread(text, 1, sizeof(text) - 1, f) > 0 && strstr(text, "Copyright"));
		fclose(f);
	}
	/* the ids and the file each loads */
	assert(BB_CUSTOMIZE_FONT_BUILTIN == 6);
	assert(bb_customize_font_index("classic") == 2 && !strcmp(bb_customize_fonts[2].file, "title"));
	assert(bb_customize_font_index("clean") == 1 && bb_customize_fonts[1].file == NULL);
	assert(bb_customize_font_index("") == -1 && bb_customize_font_index("sd:x") == -1 && bb_customize_font_index("Mono") == -1);
	/* a drop-in name can never leave its folder */
	assert(bb_customize_name_ok("My Font-2.x_y") && bb_customize_sd_name("sd:alpha") && !strcmp(bb_customize_sd_name("sd:alpha"), "alpha"));
	static const char *const bad[] = { "", ".hid", " lead", "trail ", "a..b", "a/b", "a\\b", "a:b", "q?", "12345678901234567890123456789012x" };
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) assert(!bb_customize_name_ok(bad[i]));
	assert(bb_customize_name_ok("12345678901234567890123456789012") && !bb_customize_sd_name("sd:") && !bb_customize_sd_name("hand"));
}

/* Standalone Fonts/ and Icons/ drop-ins, and Customize > Font / Icons choosing between them, the built-ins and the theme. */
static void test_dropins_fonts_and_icons(const char *tmp_dir, const char *repo_root)
{
	char cwd[512], base[512], p[1024], q[1024], fonts[600], icons[600], romfs_themes[512];
	assert(getcwd(cwd, sizeof(cwd)));
	snprintf(base, sizeof(base), "%s/dropins", tmp_dir);
	assert(!mkdir(base, 0755));
	snprintf(fonts, sizeof(fonts), "%s/Fonts", base);
	snprintf(icons, sizeof(icons), "%s/Icons", base);
	assert(!mkdir(fonts, 0755) && !mkdir(icons, 0755));
	snprintf(p, sizeof(p), "%s/assets/romfs", repo_root);
	assert(!chdir(base) && !symlink(p, "romfs:"));   /* romfs:/... paths resolve here */
	snprintf(romfs_themes, sizeof(romfs_themes), "%s/assets/romfs/themes", repo_root);
	assert(theme_pack_load_builtins_dir(romfs_themes) == BB_THEME_BUILTIN_COUNT);

	/* --- Fonts: valid ones are listed sorted; unsafe, invalid, linked and surplus files are not --- */
	char src[600];
	snprintf(src, sizeof(src), "%s/assets/romfs/font/mono.bcfnt", repo_root);
	snprintf(p, sizeof(p), "%s/My Font.bcfnt", fonts); copy_file(src, p);
	snprintf(p, sizeof(p), "%s/alpha.bcfnt", fonts); copy_file(src, p);
	snprintf(p, sizeof(p), "%s/Zed_2.bcfnt", fonts); copy_file(src, p);
	snprintf(q, sizeof(q), "%s/link.bcfnt", fonts); assert(!symlink(p, q));
	static const char *const unsafe[] = { "bad name!.bcfnt", "+x.bcfnt", ".hidden.bcfnt", "a..b.bcfnt",
		"123456789012345678901234567890123.bcfnt", "readme.txt", "noext" };
	for (size_t i = 0; i < sizeof(unsafe) / sizeof(unsafe[0]); i++) { snprintf(p, sizeof(p), "%s/%s", fonts, unsafe[i]); copy_file(src, p); }
	snprintf(p, sizeof(p), "%s/broken.bcfnt", fonts); write_text(p, "not a font at all, only text, but long enough to pass a size check ......................................");
	snprintf(p, sizeof(p), "%s/folder.bcfnt", fonts); assert(!mkdir(p, 0755));
	assert(theme_pack_sd_font_count() == 0 && theme_pack_sd_icons_count() == 0);

	/* --- Icon packs --- */
	static const struct { const char *pack, *file; } icon_files[] = {
		{ "Zeta", "open" }, { "alpha", "play" }, { "alpha", "back" }, { "my pack", "fav" }, { "bad!name", "open" },
	};
	for (size_t i = 0; i < sizeof(icon_files) / sizeof(icon_files[0]); i++) {
		snprintf(p, sizeof(p), "%s/%s", icons, icon_files[i].pack); mkdir(p, 0755);
		snprintf(p, sizeof(p), "%s/%s/%s.png", icons, icon_files[i].pack, icon_files[i].file);
		write_dummy_png(p, 24, 24, 0);
	}
	snprintf(p, sizeof(p), "%s/empty", icons); assert(!mkdir(p, 0755));
	snprintf(p, sizeof(p), "%s/notes", icons); assert(!mkdir(p, 0755));
	snprintf(p, sizeof(p), "%s/notes/readme.txt", icons); write_text(p, "no pictures");
	snprintf(p, sizeof(p), "%s/big", icons); assert(!mkdir(p, 0755));
	snprintf(p, sizeof(p), "%s/big/open.png", icons); write_dummy_png(p, 24, 24, 40u * 1024u);
	snprintf(p, sizeof(p), "%s/lnk", icons); assert(!mkdir(p, 0755));
	snprintf(p, sizeof(p), "%s/alpha/play.png", icons); snprintf(q, sizeof(q), "%s/lnk/open.png", icons); assert(!symlink(p, q));
	snprintf(p, sizeof(p), "%s/alpha", icons); snprintf(q, sizeof(q), "%s/linkpack", icons); assert(!symlink(p, q));
	snprintf(p, sizeof(p), "%s/file.png", icons); write_dummy_png(p, 24, 24, 0);

	assert(theme_pack_scan_extras(fonts, icons) == 3 + 3);
	assert(theme_pack_sd_font_count() == 3);
	assert(!strcmp(theme_pack_sd_font_name(0), "alpha") && !strcmp(theme_pack_sd_font_name(1), "My Font") &&
	       !strcmp(theme_pack_sd_font_name(2), "Zed_2") && !theme_pack_sd_font_name(3) && !theme_pack_sd_font_name(-1));
	assert(theme_pack_sd_icons_count() == 3);
	assert(!strcmp(theme_pack_sd_icons_name(0), "alpha") && !strcmp(theme_pack_sd_icons_name(1), "my pack") &&
	       !strcmp(theme_pack_sd_icons_name(2), "Zeta") && !theme_pack_sd_icons_name(3));
	assert(theme_pack_sd_font_path("My Font", p, sizeof(p)));
	snprintf(q, sizeof(q), "%s/My Font.bcfnt", fonts);
	assert(!strcmp(p, q));
	assert(theme_pack_sd_icon_path("alpha", "play", p, sizeof(p)));
	snprintf(q, sizeof(q), "%s/alpha/play.png", icons);
	assert(!strcmp(p, q));
	assert(!theme_pack_sd_font_path("ghost", p, sizeof(p)) && !theme_pack_sd_font_path("../x", p, sizeof(p)));
	assert(!theme_pack_sd_icon_path("ghost", "play", p, sizeof(p)) && !theme_pack_sd_icon_path("alpha", "../play", p, sizeof(p)));

	/* a missing or empty folder is no list; surplus files keep the first 16 by name */
	assert(theme_pack_scan_extras("/nonexistent/fonts", NULL) == 0 && theme_pack_sd_font_count() == 0);
	char many[600];
	snprintf(many, sizeof(many), "%s/Many", base);
	assert(!mkdir(many, 0755));
	for (int i = 20; i >= 1; i--) { snprintf(p, sizeof(p), "%s/f%02d.bcfnt", many, i); copy_file(src, p); }
	assert(theme_pack_scan_extras(many, many) == 16);
	assert(theme_pack_sd_font_count() == 16 && !strcmp(theme_pack_sd_font_name(0), "f01") && !strcmp(theme_pack_sd_font_name(15), "f16"));
	assert(theme_pack_scan_extras(fonts, icons) == 6);

	/* --- Customize > Font --- */
	g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
	test_button_style = -1; test_icon_pack = ""; test_ui_font = "";
	assert(theme_assets_sync_active() && theme_assets_has_body_font() && !theme_assets_body_font_is_custom());   /* the theme's hand font */
	static const char *const builtin_fonts[] = { "classic", "mono", "pixel", "rounded", "hand" };
	for (size_t i = 0; i < sizeof(builtin_fonts) / sizeof(builtin_fonts[0]); i++) {
		uint32_t gen = theme_assets_font_gen();
		test_ui_font = builtin_fonts[i];
		assert(theme_assets_sync_active() && theme_assets_has_body_font() && !theme_assets_body_font_is_custom());
		assert(theme_assets_font_gen() != gen);          /* a new face: kept measurements are stale */
		gen = theme_assets_font_gen();
		uint32_t loads = theme_assets_load_count();
		assert(theme_assets_sync_active() && theme_assets_font_gen() == gen && theme_assets_load_count() == loads);
	}
	test_ui_font = "clean";
	assert(theme_assets_sync_active() && !theme_assets_has_body_font());
	test_ui_font = "sd:My Font";
	assert(theme_assets_sync_active() && theme_assets_has_body_font() && theme_assets_body_font_is_custom());
	test_ui_font = "sd:ghost";                           /* taken off the card: the theme's font */
	assert(theme_assets_sync_active() && theme_assets_has_body_font() && !theme_assets_body_font_is_custom());
	g_cfg.theme = BB_THEME_BASE_PSX3D;                   /* ... which on PSX3D is the system font */
	assert(theme_assets_sync_active() && !theme_assets_has_body_font());
	test_ui_font = "mono";
	assert(theme_assets_sync_active() && theme_assets_has_body_font());   /* any font over a clean theme */
	test_ui_font = "";
	assert(theme_assets_sync_active() && !theme_assets_has_body_font());

	/* A chosen SD font that is there but will not read or check falls back to a built-in face, never to the theme's own
	 * SD font; one that is gone from the card still gives way to the theme's. */
	{
		char tbase[700], tdir[760], tfile[820];
		snprintf(tbase, sizeof(tbase), "%s/Themes", base);
		assert(!mkdir(tbase, 0755));
		snprintf(tdir, sizeof(tdir), "%s/fontful", tbase); assert(!mkdir(tdir, 0755));
		snprintf(tfile, sizeof(tfile), "%s/assets", tdir); assert(!mkdir(tfile, 0755));
		snprintf(tfile, sizeof(tfile), "%s/theme.ini", tdir);
		write_text(tfile, "[theme]\nformat = 1\nid = fontful\nname = Fontful\nbase = room-day\nfont = custom\n");
		snprintf(tfile, sizeof(tfile), "%s/assets/font.bcfnt", tdir); copy_file(src, tfile);
		const char *dirs[1] = { tbase };
		assert(theme_pack_scan_dirs(dirs, 1) == 1);
		g_cfg.theme = BB_THEME_BUILTIN_COUNT;
		test_ui_font = "";
		assert(theme_assets_sync_active() && theme_assets_has_body_font() && theme_assets_body_font_is_custom());   /* the theme's SD font */
		test_ui_font = "sd:ghost";
		assert(theme_assets_sync_active() && theme_assets_has_body_font() && theme_assets_body_font_is_custom());   /* gone: the theme's */
		snprintf(p, sizeof(p), "%s/frail.bcfnt", fonts); copy_file(src, p);
		assert(theme_pack_scan_extras(fonts, icons) == 7);
		write_text(p, "damaged after the scan: this is no font any more, only text that is long enough to read ........");
		test_ui_font = "sd:frail";
		assert(theme_assets_sync_active() && theme_assets_has_body_font() && !theme_assets_body_font_is_custom());   /* built-in */
		test_ui_font = "";
		g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
		assert(theme_assets_sync_active());
	}

	/* --- Customize > Icons, independent of the theme and of Button style --- */
	g_cfg.theme = BB_THEME_BASE_ROOM_DAY;
	test_button_style = -1; test_icon_pack = "";
	assert(theme_assets_sync_active() && has_icon_named("open") && has_icon_named("play") && theme_assets_budget()->icons == 0);   /* Theme: the sketches */
	test_icon_pack = "clean";
	assert(theme_assets_sync_active() && icons_loaded() == 0);              /* vector icons over any button */
	test_button_style = 0; assert(theme_assets_sync_active() && icons_loaded() == 0);   /* Clean icons, Hand-drawn buttons */
	test_icon_pack = ""; assert(theme_assets_sync_active() && has_icon_named("open"));
	test_button_style = 1; assert(theme_assets_sync_active() && icons_loaded() == 0);   /* Theme icons follow Clean buttons */
	test_icon_pack = "hand"; assert(theme_assets_sync_active() && has_icon_named("open") && has_icon_named("trash") && theme_assets_budget()->icons == 0);   /* Hand-drawn icons, Clean buttons */
	g_cfg.theme = BB_THEME_BASE_PSX3D;
	assert(theme_assets_sync_active() && has_icon_named("open"));           /* ... on a clean theme too */
	g_cfg.theme = BB_THEME_BASE_ROOM_DAY;

	test_icon_pack = "sd:alpha";                                            /* Clean buttons: the pack alone, vector icons elsewhere */
	assert(theme_assets_sync_active() && has_icon_named("play") && has_icon_named("back") && !has_icon_named("open") && icons_loaded() == 2);
	assert(theme_assets_budget()->icons == (uint32_t)BB_THEME_ATLAS_W * BB_THEME_ATLAS_H * 2u);   /* counted against the icon budget */
	test_button_style = 0;                                                  /* Hand-drawn buttons: the sketches fill in what is missing */
	assert(theme_assets_sync_active() && has_icon_named("play") && has_icon_named("open") && has_icon_named("trash"));
	assert(theme_assets_budget()->icons == (uint32_t)BB_THEME_ATLAS_W * BB_THEME_ATLAS_H * 2u);
	uint32_t loads = theme_assets_load_count();
	assert(theme_assets_sync_active() && theme_assets_load_count() == loads);   /* unchanged: no reload */
	test_icon_pack = "sd:Zeta";
	assert(theme_assets_sync_active() && theme_assets_load_count() == loads + 1);
	test_icon_pack = "sd:ghost"; test_button_style = 1;                     /* a pack that is gone: the Theme rule (Clean buttons) */
	assert(theme_assets_sync_active() && icons_loaded() == 0 && theme_assets_budget()->icons == 0);
	test_button_style = -1;
	assert(theme_assets_sync_active() && has_icon_named("open"));           /* ... or the theme's sketches */
	test_icon_pack = "sd:alpha"; assert(theme_assets_sync_active());
	test_icon_pack = "clean";
	assert(theme_assets_sync_active() && icons_loaded() == 0 && theme_assets_budget()->icons == 0);   /* nothing left behind */
	test_icon_pack = "";

	theme_assets_shutdown();
	theme_pack_reset_builtins();
	assert(!unlink("romfs:") && !chdir(cwd));
}

int main(int argc, char **argv)
{
	assert(argc == 3);
	const char *tmp_dir = argv[1];
	const char *repo_root = argv[2];
	test_validation_and_colors();
	test_ini_parser_and_inheritance();
	test_legacy_sync_and_sd_discovery(tmp_dir);
	test_assets_and_budget(tmp_dir, repo_root);
	test_boot_and_switch_asset_sync(tmp_dir);
	test_v2_builtins_fonts_and_room_assets(tmp_dir, repo_root);
	test_font_content_rules(tmp_dir);
	test_button_style_and_font_overrides(repo_root);
	test_paper_overrides(repo_root);
	test_blue_grid_alignment(repo_root);
	test_shipped_fonts(repo_root);
	test_dropins_fonts_and_icons(tmp_dir, repo_root);
	test_r15_chrome();
	printf("theme engine + r15 chrome host tests: PASS\n");
	return 0;
}
