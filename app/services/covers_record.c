#include "covers_internal.h"
#include "covers_match.h"
#include "cold_code.h"

BB_MENU_OBJECT;
#ifdef __3DS__
BB_MENU_TEXT_STRINGS;
#endif

// The system whose games are the shell's own library rows (cover ids under 65536), for their spine logos.
BB_MENU_CODE static const bb_system_t *row_system(void)
{
	for (unsigned i = 0; i < bb_system_count; i++)
		if (bb_systems[i]->spine_art && bb_systems[i]->spine_art->library_rows) return bb_systems[i];
	return NULL;
}

// External IDs never overlap PS1 indexes. Copy the full names and first disc path used by the cover lookup.
BB_MENU_CODE const game_t *cover_game(int id, cover_record *record)
{
	if (id < 0) return NULL;
	record->path[0] = record->group[0] = 0;
	record->system = NULL;
	const char *title, *key, *group, *path;
	bb_entry entry;
	bb_cover_item item = {0};
	char indexed_path[PATH_LEN], indexed_key[256];
	if (id < 65536) {
		const game_t *game = library_get(id);
		if (!game) return NULL;
		title = game->title;
		key = game->cover_key;
		group = NULL;   // a row's group is a scan-time title, freed when the scan settles: never part of an identity
		record->system = row_system();
		path = game->ndiscs > 0 ? game->discs[0] : NULL;
	} else {
		unsigned sys = (unsigned)id / 65536 - 1;
		if (sys >= bb_system_count) return NULL;
		const bb_system_t *system = bb_systems[sys];
		record->system = system;
		if (system->cover_item) {
			item = (bb_cover_item){0};
			if (!system->cover_item(id % 65536, &item)) return NULL;
			title = item.title;
			key = item.key;
			group = item.code;
			path = item.path;
		} else {
			if (!bb_index_get(system, id % 65536, indexed_path, sizeof(indexed_path), &entry))
				return NULL;
#ifdef BB_COVER_MULTIDB
			int db = covers_database_for_path(system->cover_db, system->extensions, indexed_path);
			int len = db >= 0 ? snprintf(indexed_key, sizeof(indexed_key), "%s/%d/%s", system->id, db,
			                             entry.cover[0] ? entry.cover : entry.title) :
			                    snprintf(indexed_key, sizeof(indexed_key), "%s/%s", system->id,
			                             entry.cover[0] ? entry.cover : entry.title);
#else
			int len = snprintf(indexed_key, sizeof(indexed_key), "%s/%s", system->id,
			                   entry.cover[0] ? entry.cover : entry.title);
#endif
			if (len < 0 || (size_t)len >= sizeof(indexed_key)) return NULL;
			title = entry.title;
			key = indexed_key;
			group = NULL;
			path = indexed_path;
		}
	}
	if (!key) return NULL;
	snprintf(record->title, sizeof(record->title), "%s", title ? title : "");
	if (strlen(key) >= sizeof(record->key) ||
	    (group && strlen(group) >= sizeof(record->group)) ||
	    (path && strlen(path) >= sizeof(record->path))) return NULL;
	strcpy(record->key, key);
	if (group) strcpy(record->group, group);
	if (path) strcpy(record->path, path);
	record->game = (game_t){
		.title = record->title, .cover_key = record->key,
		.group = group ? record->group : NULL,
		.ndiscs = path != NULL, .discs = {path ? record->path : NULL},
	};
	return &record->game;
}
