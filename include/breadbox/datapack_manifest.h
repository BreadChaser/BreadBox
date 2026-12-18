/* Manifest schema shared by the app and the resident data-pack parser. */
#ifndef BB_DATAPACK_MANIFEST_H
#define BB_DATAPACK_MANIFEST_H

#include <stdbool.h>
#include <stddef.h>

#define DP_MANIFEST_MAX 4096
#define DP_PACK_MAX 999999
#define DP_SECTIONS_MAX 8
#define DP_SETTINGS_MAX (512u << 10)

enum dp_kind { DP_PS1, DP_GBA, DP_GB,
#ifdef BB_CHEAT_EXTENDED_KEY
 DP_NES,
#endif
 DP_SETTINGS, DP_UNKNOWN };

typedef struct {
	char name[32], file[64], sha[65];
	unsigned format, size, version, schema, defaults;
} dp_section;

typedef struct {
	unsigned pack, app_min, count;
	bool builtin;
	char date[11];
	dp_section sections[DP_SECTIONS_MAX];
} dp_manifest;

typedef struct {
	bool (*parse)(const char *json, size_t n, dp_manifest *out);
	enum dp_kind (*kind)(const dp_section *section);
} bb_datapack_manifest_api;

#endif
