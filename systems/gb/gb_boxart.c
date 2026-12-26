#include "gb_boxart.h"
#include "cold_code.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

#ifndef GB_BOXART_NAMES
#define GB_BOXART_NAMES "romfs:/covers/gb-names.txt"
#endif
#ifndef GBC_BOXART_NAMES
#define GBC_BOXART_NAMES "romfs:/covers/gbc-names.txt"
#endif

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
#else
#include "boxart_alias.h"
#include "gb_boxart_aliases.inc"
#endif

static int add_cand(char out[][BOXART_NAME], int n, int max, int db, int path_db, const char *name)
{
	char entry[BOXART_NAME];
	if (!name || !*name) return n;
	if (db != path_db && db >= 0 && db < 10) snprintf(entry, sizeof(entry), "%c|%.250s", '0' + db, name);
	else snprintf(entry, sizeof(entry), "%s", name);
	for (int i = 0; i < n; i++)
		if (!strcmp(out[i], entry)) return n;
	if (n < max) snprintf(out[n++], BOXART_NAME, "%s", entry);
	return n;
}

static const char *lookup_alias(bool color, const char *clean)
{
#ifdef BB_USE_RESIDENT_MODULE
	return bb_resident_exports_get()->cover_alias->lookup(color ? BB_COVER_ALIAS_GBC : BB_COVER_ALIAS_GB, clean);
#else
	return color ? boxart_alias_find(gbc_aliases, sizeof(gbc_aliases) / sizeof(*gbc_aliases), clean)
	             : boxart_alias_find(gb_aliases, sizeof(gb_aliases) / sizeof(*gb_aliases), clean);
#endif
}

#include "../common/cart_zip_art.h"
static int file_candidates(const char *path, const char *code, char out[][BOXART_NAME], int max)
{
	(void)code;
	if (!path || max < 1) return 0;
	const char *base = strrchr(path, '/');
	base = base ? base + 1 : path;
	const char *ext = strrchr(base, '.');
	if (!ext || ext == base) return 0;
	bool color = !strcasecmp(ext, ".gbc");
	if (!color && strcasecmp(ext, ".gb")) return 0;
	char stem[BOXART_NAME], name[BOXART_NAME];
	if ((size_t)(ext - base) >= sizeof(stem)) return 0;
	memcpy(stem, base, (size_t)(ext - base));
	stem[ext - base] = 0;
	boxart_sanitize(stem, name, sizeof(name));
	if (!*name) return 0;

	int primary_db = color ? 1 : 0;
	int secondary_db = color ? 0 : 1;
	const char *primary_table = color ? GBC_BOXART_NAMES : GB_BOXART_NAMES;
	const char *secondary_table = color ? GB_BOXART_NAMES : GBC_BOXART_NAMES;

	int n = 0;
	/* An equivalent spelling is tried before the caller's exact fallback. */
	const char *picture = lookup_alias(color, name);
	if (picture) n = add_cand(out, n, max, primary_db, primary_db, picture);

	if (boxart_name_known(primary_table, name))
		return add_cand(out, n, max, primary_db, primary_db, name);
	if (boxart_name_known(secondary_table, name))
		return add_cand(out, n, max, secondary_db, primary_db, name);

	char found[BOXART_MAX_CANDIDATES][BOXART_NAME];
	int nf = boxart_candidates(primary_table, "", name, NULL, found, max);
	if (nf > 0 && strcmp(found[0], name) != 0) {
		for (int i = 0; i < nf; i++)
			n = add_cand(out, n, max, primary_db, primary_db, found[i]);
		return n;
	}

	/* Primary table missed: check the other GB/GBC database (e.g. GBC-enhanced .gb or misnamed .gbc). */
	int sf = boxart_candidates(secondary_table, "", name, NULL, found, max);
	if (sf > 0 && strcmp(found[0], name) != 0)
		for (int i = 0; i < sf; i++)
			n = add_cand(out, n, max, secondary_db, primary_db, found[i]);
	return add_cand(out, n, max, primary_db, primary_db, name);
}

int gb_boxart_candidates(const char *path, const char *code, char out[][BOXART_NAME], int max)
{
 return cart_zip_art(path,code,out,max,true,file_candidates);
}
