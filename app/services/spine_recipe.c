/* Keep I/O and boot-loaded module dispatch in the cover lane. */
#include "spine_recipe.h"
#include "cold_code.h"
#include <stdio.h>
#include <string.h>

#ifdef BB_NES_STUDIO
BB_MENU_OBJECT;
BB_MENU_OBJECT_TEXT_CONST;
#endif

#ifdef __3DS__
#ifdef BB_NES_STUDIO
#include "resident_module.h"

static bool api_parse_fields(const char *fields, bb_spine_recipe *out)
{
	const bb_resident_exports *e = bb_resident_exports_get();
	return e && e->spine_recipe->parse(fields, out, sscanf);
}

bool bb_spine_recipe_render(const bb_spine_recipe *recipe, const uint32_t *cover, int width, int height,
                            uint32_t panel[BB_SPINE_WIDTH * BB_SPINE_LENGTH])
{
	const bb_resident_exports *e = bb_resident_exports_get();
	return e && e->spine_recipe->render(recipe, cover, width, height, panel);
}
#endif
#else
static bool api_parse_fields(const char *fields, bb_spine_recipe *out)
{
	return bb_spine_parse_fields(fields, out, sscanf);
}
#endif

#if !defined(__3DS__) || defined(BB_NES_STUDIO)
bool bb_spine_user_path(char *out, size_t cap, const char *rom_path, bool nested)
{
	const char *base = strrchr(rom_path, '/');
	base = base ? base + 1 : rom_path;
	const char *ext = strrchr(base, '.');
	size_t stem = ext ? (size_t)(ext - base) : strlen(base);
	if (!stem) return false;
	int n = snprintf(out, cap, "%.*s%s%.*s.png", (int)(base - rom_path), rom_path,
	                 nested ? "covers/" : "", (int)stem, base);
	return n > 0 && (size_t)n < cap;
}

bool bb_spine_recipe_read(const char *filename, const char *key, bb_spine_recipe *out)
{
	char line[512];
	FILE *f = fopen(filename, "rb");
	if (!f) return false;
	bool found = false;
	if (!fgets(line, sizeof(line), f) || strcmp(line, "BBS1\n")) goto done;
	for (unsigned row = 0; row < 2048 && fgets(line, sizeof(line), f); row++) {
		char *sep = strchr(line, '\t');
		if (!sep || !strchr(sep, '\n')) goto done;
		*sep++ = 0;
		if (strcmp(line, key)) continue;
		found = api_parse_fields(sep, out);
		break;
	}
done:
	fclose(f);
	return found;
}
#endif
