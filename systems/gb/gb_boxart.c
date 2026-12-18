#include "gb_boxart.h"
#include "cold_code.h"
#include <stdio.h>
#include <string.h>
#include <strings.h>

#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
#else
#include "boxart_alias.h"
#include "gb_boxart_aliases.inc"
#endif

int gb_boxart_candidates(const char *path, const char *code, char out[][BOXART_NAME], int max)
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
	/* An equivalent spelling is tried before the caller's exact fallback. */
#ifdef BB_USE_RESIDENT_MODULE
 const char *picture = bb_resident_exports_get()->cover_alias->lookup(color ? BB_COVER_ALIAS_GBC : BB_COVER_ALIAS_GB, name);
#else
	const char *picture = color ? boxart_alias_find(gbc_aliases, sizeof(gbc_aliases)/sizeof(*gbc_aliases), name)
	                            : boxart_alias_find(gb_aliases, sizeof(gb_aliases)/sizeof(*gb_aliases), name);
#endif
	if (picture) snprintf(out[0], BOXART_NAME, "%s", picture);
	if (!picture || max > 1)
		snprintf(out[picture != NULL], BOXART_NAME, "%s", name);
	return picture && max > 1 ? 2 : 1;
}
