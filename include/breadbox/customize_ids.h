/* Customize > Font and Customize > Icons: the ids saved in config.ini (ui_font=, icon_pack=) and the rule for
 * the names of standalone SD drop-ins. Header-only so the app (config) and the resident theme_assets module
 * agree without sharing code. "" is Theme; "sd:<name>" is a file or folder the player dropped on the SD card. */
#ifndef BREADBOX_CUSTOMIZE_IDS_H
#define BREADBOX_CUSTOMIZE_IDS_H

#include <stdbool.h>
#include <string.h>

enum {
	BB_CUSTOMIZE_ID_MAX = 40,    /* "sd:" + a name of at most BB_CUSTOMIZE_NAME_MAX, and the end */
	BB_CUSTOMIZE_NAME_MAX = 32,
	BB_CUSTOMIZE_DROPIN_MAX = 16 /* fonts, and icon packs, listed from an SD folder */
};

/* The built-in fonts and the one built-in icon style (besides Clean): romfs:/font/<file>.bcfnt. */
typedef struct { const char *id, *label, *file; } bb_customize_font_entry;
enum { BB_CUSTOMIZE_FONT_BUILTIN = 6 };
#if defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD) && !defined(BB_HOST_TEST)
extern const bb_customize_font_entry bb_customize_fonts[BB_CUSTOMIZE_FONT_BUILTIN];
#else
static const bb_customize_font_entry bb_customize_fonts[BB_CUSTOMIZE_FONT_BUILTIN] = {
	{ "hand",    "Handwritten", "hand"    },
	{ "clean",   "Clean",       NULL      },   /* the 3DS system font: no file */
	{ "classic", "Classic",     "title"   },
	{ "mono",    "Mono",        "mono"    },
	{ "pixel",   "Pixel",       "pixel"   },
	{ "rounded", "Rounded",     "rounded" },
};
#endif

/* A safe drop-in name: 1..32 of letters, digits, '_', '-', '.' and inner spaces; not starting with '.' or
 * a space, not ending in a space, no "..", no separators: it can never leave its folder. */
static inline bool bb_customize_name_ok(const char *name)
{
	if (!name || !name[0] || name[0] == '.' || name[0] == ' ') return false;
	size_t n = strlen(name);
	if (n > BB_CUSTOMIZE_NAME_MAX || name[n - 1] == ' ') return false;
	for (size_t i = 0; i < n; i++) {
		char c = name[i];
		bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
		          c == '_' || c == '-' || c == '.' || c == ' ';
		if (!ok || (c == '.' && i + 1 < n && name[i + 1] == '.')) return false;
	}
	return true;
}

/* The saved id of a drop-in name ("sd:<name>"), or NULL on a bad name. */
static inline const char *bb_customize_sd_name(const char *id)
{
	return (id && !strncmp(id, "sd:", 3) && bb_customize_name_ok(id + 3)) ? id + 3 : NULL;
}

/* Index into bb_customize_fonts of a saved font id (0..5), or -1 (Theme, "sd:" and anything unknown). */
static inline int bb_customize_font_index(const char *id)
{
	if (!id || !id[0]) return -1;
	for (int i = 0; i < BB_CUSTOMIZE_FONT_BUILTIN; i++)
		if (!strcmp(id, bb_customize_fonts[i].id)) return i;
	return -1;
}

#endif /* BREADBOX_CUSTOMIZE_IDS_H */
