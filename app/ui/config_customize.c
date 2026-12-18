// Customize > Font and Customize > Icons: the two preferences config.ini keeps as text ids (outside psx3d_config).
//   ui_font=   ""(Theme) hand | clean | classic | mono | pixel | rounded | sd:<name>  (legacy 0 = hand, 1 = clean)
//   icon_pack= ""(Theme) hand | clean | sd:<folder>
// An unknown or unsafe id reads as Theme. The player's presence-is-intent list stays in config.c; this file only
// asks it (config_user_changed / config_user_forget) so config.c keeps well under the size gate. A late object
// (Makefile LATE_OFILES): it links after everything pinned, so it moves no existing code.
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "cold_code.h"
#include "config_customize.h"

#if defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD) && !defined(BB_HOST_TEST)
const bb_customize_font_entry bb_customize_fonts[BB_CUSTOMIZE_FONT_BUILTIN] = {
	{ "hand",    "Handwritten", "hand"    },
	{ "clean",   "Clean",       NULL      },
	{ "classic", "Classic",     "title"   },
	{ "mono",    "Mono",        "mono"    },
	{ "pixel",   "Pixel",       "pixel"   },
	{ "rounded", "Rounded",     "rounded" },
};
#endif

static char font_id[BB_CUSTOMIZE_ID_MAX] BB_LATE_BSS;
static char icon_id[BB_CUSTOMIZE_ID_MAX] BB_LATE_BSS;

static bool font_id_ok(const char *id)
{
	return bb_customize_font_index(id) >= 0 || bb_customize_sd_name(id);
}
static bool icon_id_ok(const char *id)
{
	return !strcmp(id, "hand") || !strcmp(id, "clean") || bb_customize_sd_name(id);
}
static void store(char *dst, const char *id)
{
	size_t n = id ? strlen(id) : 0;
	if (n >= BB_CUSTOMIZE_ID_MAX) n = 0;
	if (n) memcpy(dst, id, n);
	dst[n] = '\0';
}

const char *config_ui_font_id(void) { return font_id; }
const char *config_icon_pack_id(void) { return icon_id; }

void config_ui_font_set_id(const char *id)
{
	if (id && font_id_ok(id)) {
		store(font_id, id);
		config_user_changed("ui_font");
	} else {
		font_id[0] = '\0';
		config_user_forget("ui_font");
	}
	config_save();
}
void config_icon_pack_set_id(const char *id)
{
	if (id && icon_id_ok(id)) {
		store(icon_id, id);
		config_user_changed("icon_pack");
	} else {
		icon_id[0] = '\0';
		config_user_forget("icon_pack");
	}
	config_save();
}

// One config.ini line. True when the key is one of ours (config.c then skips its own handling of it).
bool config_customize_parse(const char *k, const char *v)
{
	if (!strcmp(k, "ui_font")) {
		if (!strcmp(v, "0")) v = "hand";
		else if (!strcmp(v, "1")) v = "clean";
		store(font_id, font_id_ok(v) ? v : NULL);
		return true;
	}
	if (!strcmp(k, "icon_pack")) {
		store(icon_id, icon_id_ok(v) ? v : NULL);
		return true;
	}
	return false;
}

// The lines the player's choices add to config.ini (Theme writes nothing).
void config_customize_write(FILE *f)
{
	if (font_id[0]) fprintf(f, "ui_font=%s\n", font_id);
	if (icon_id[0]) fprintf(f, "icon_pack=%s\n", icon_id);
}

// Both back to Theme without saving (the caller saves): a fresh start and the Customize reset.
void config_customize_clear(void)
{
	font_id[0] = icon_id[0] = '\0';
	config_user_forget("ui_font");
	config_user_forget("icon_pack");
}

// The settings the PlayStation reset keeps: kept as they were across it.
void config_customize_keep(char font[BB_CUSTOMIZE_ID_MAX], char icon[BB_CUSTOMIZE_ID_MAX])
{
	memcpy(font, font_id, BB_CUSTOMIZE_ID_MAX);
	memcpy(icon, icon_id, BB_CUSTOMIZE_ID_MAX);
}
void config_customize_restore(const char font[BB_CUSTOMIZE_ID_MAX], const char icon[BB_CUSTOMIZE_ID_MAX])
{
	memcpy(font_id, font, BB_CUSTOMIZE_ID_MAX);
	memcpy(icon_id, icon, BB_CUSTOMIZE_ID_MAX);
}

// Whether config.c's PlayStation reset keeps this key (the app's own look, not a PlayStation setting).
bool config_customize_key(const char *k)
{
	return !strcmp(k, "ui_font") || !strcmp(k, "icon_pack");
}
