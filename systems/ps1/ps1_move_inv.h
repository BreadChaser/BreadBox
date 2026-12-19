/* Internal inventory, per-run identity cache, shared-card family, and card
 * integrity helpers shared by ps1_move.c and ps1_move_inv.c. */
#ifndef BB_PS1_MOVE_INV_H
#define BB_PS1_MOVE_INV_H
#include "ps1_move.h"
#include <string.h>
#include <strings.h>
#if BB_PS1_FOLDERS

/* strcasestr for ASCII needles. */
const char *ps1_casestr(const char *haystack, const char *needle);
/* A postcard Toss journal boot could not finish ("<postcard file>.toss-journal", a folder beside it). */
static inline bool ps1_toss_journal(const char *name)
{
	size_t n = strlen(name), t = sizeof ".toss-journal" - 1;
	return n > t && !strcasecmp(name + n - t, ".toss-journal");
}

enum {
	PS1_DIR_SAVES = 0,
	PS1_DIR_STATES = 1,
	PS1_DIR_GAMES = 2,
	PS1_DIR_CHEATS = 3,
	PS1_DIR_BACKUPS = 4,
	PS1_DIR_COUNT = 5
};

typedef struct {
	unsigned char dir; /* PS1_DIR_SAVES..PS1_DIR_BACKUPS */
	char *name;
} ps1_inv_file_t;

typedef struct {
	bool has_any;
	bool unreadable;
	bool owner_uncertain;
	unsigned menu_generation;
	ps1_inv_file_t *files;
	unsigned nfiles, cap_files;
	char **moved_folders;
	unsigned nmoved, cap_moved;
	char **seen_keys;
	unsigned nseen, cap_seen;
} ps1_legacy_inv_t;

typedef struct {
	char path[512];
	ps1_identity_t id;
	bool legacy_ready;  /* true when legacy_res & present_mask already computed */
	bool own_present;
	bool unreadable;
	bool journal, has_old_ring;
	uint64_t present_mask;
	uint64_t seen_primary, seen_bak;
	unsigned menu_generation;   /* bb_menu_saves_generation when planned: a menu that held saves since makes it stale */
} ps1_cache_entry_t;

/* Build / free a 1-pass flat inventory of PlayStation legacy directories + Saves/PlayStation/. */
ps1_legacy_inv_t *ps1_inv_build(bool with_moved_folders);
void ps1_inv_free(ps1_legacy_inv_t *inv);

/* Check whether an entry exists in inv for dir (case-insensitive). */
bool ps1_inv_has_file(const ps1_legacy_inv_t *inv, unsigned dir, const char *leaf);
bool ps1_inv_has_moved_tag(const ps1_legacy_inv_t *inv, const char *tag);
bool ps1_inv_mark_seen(ps1_legacy_inv_t *inv, const char *save_name);

/* Run-cache helpers (persist across ps1_plan_scope(false) into Phase 2 ps1_move_path). */
void ps1_cache_clear(void);
bool ps1_plan_mine(void);   /* this thread opened Setup's plan scope (ps1_move.c): only it uses the run cache */
ps1_cache_entry_t *ps1_cache_find(const char *path);
ps1_cache_entry_t *ps1_cache_put(const char *path);
void ps1_cache_remove(const char *path);


#endif
#endif
