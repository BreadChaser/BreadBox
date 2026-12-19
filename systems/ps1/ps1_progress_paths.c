/* PlayStation active-folder path mapping for a launch and its session (card, postcard, Continue, cheat,
 * settings and backup paths). Folder builds run it from the resident module (storage_folders part; the app keeps
 * trampolines and the three snprintf-shaped formatters of ps1_folder_calls.c), so it is persistent like the rest of
 * the module and is reached during play, suspend and exit. */
#pragma GCC optimize("Oz")
#include "ps1_progress_paths.h"
#if BB_PS1_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#include "bb_slots.h"
#include "bb_slot_store.h"
#include "bb_progress_files.h"
#include "cold_code.h"
#include "ps1_move.h"
#include "history.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#if defined(__3DS__) && !defined(BB_RESIDENT_MODULE_BUILD)
BB_MENU_OBJECT_TEXT_CONST;
#endif
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif
typedef struct {
	char folder[512];
	char slot_dir[530];   /* the session's playthrough: <folder>/Slot N, the slot the launch route bound */
	char key[512];
	char backup_group[300];
	unsigned char private_cards;
	unsigned char number; /* N of slot_dir */
	bool slots;           /* a Save Slots playthrough: not the original Slot 1 of a game that never had another */
} ps1_active_route_t;

static ps1_active_route_t *ps1_route BB_LATE_BSS;

static bool is_routed_dir(const char *dir)
{
	return dir && !strncmp(dir, BB_PROGRESS_ROOT "/", sizeof(BB_PROGRESS_ROOT));
}

#ifndef BB_RESIDENT_MODULE_BUILD
/* Weak only for host suites that link these paths without the slot reader (the module always has it): a Slots.ini or
 * layout marker is then not known, so it fails closed below; none: Slot 1. */
extern bool bbp_slot_peek(const char *folder, bb_slot_manifest *out) __attribute__((weak));
#define slot_peek(folder, m) (bbp_slot_peek && bbp_slot_peek(folder, m))
#else
#define slot_peek(folder, m) bbp_slot_peek(folder, m)
#endif

/* 1: the slot engine manages folder (its Slots.ini or layout marker), 0: not, -1: unknown (a read error). */
static int slot_managed(const char *folder)
{
	static const char *const names[2] = {BBP_SLOT_MANIFEST_NAME, BBP_SLOT_MANAGED};
	for (unsigned i = 0; i < 2; i++) {
		char p[BBG_PATH];
		struct stat st;
		if (snprintf(p, sizeof p, "%s/%s", folder, names[i]) >= (int)sizeof p) return -1;
		if (!stat(p, &st)) return 1;
		if (errno != ENOENT) return -1;
	}
	return 0;
}

/* The playthrough of folder whose files a path names (Save Slots). The session's: the slot the launch route bound
 * (bbp_bound_playthrough). A menu read (Home's Continue, the room, a look before a launch): the bound slot, else the
 * published Active slot (Slots.ini); a folder without slot records: the implicit Slot 1. false: not known (Slots.ini
 * or the layout marker there but unreadable, or the Active slot holds no playthrough): no path, nothing guessed. */
static bool folder_playthrough(const char *folder, unsigned *number, uint32_t *generation, unsigned *used)
{
	*used = 0;
	if (bbp_bound_playthrough(folder, number, generation))
		return true;
	bb_slot_manifest m;
	if (slot_peek(folder, &m)) {
		*number = bb_slot_active(&m);
		*generation = m.slot[*number - 1].generation;
		*used = 0x80;   /* this read's occupied slots */
		for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++)
			if (m.slot[i].generation) *used |= 1u << i;
		return *generation != 0;
	}
	return slot_managed(folder) == 0;   /* Slot 1, first generation (bbp_bound_playthrough's answer) */
}

/* The original Slot 1 of a game that never had another playthrough: no slot records at all, or a Slots.ini whose last
 * generation is still the first (a rename only) and no slot layout marker (written by every slot folder action: a
 * Create, a Copy, a Delete). Such a game keeps 0.9.5's shared cards. Anything else (another slot, one made and
 * deleted, a marker, a Slots.ini that cannot be read, a read error) is not. */
static bool single_playthrough(const char *folder, unsigned number, uint32_t generation)
{
	if (number != BBP_FIRST_PLAYTHROUGH || generation != BBP_INITIAL_GENERATION)
		return false;
	int managed = slot_managed(folder);
	if (managed <= 0)
		return managed == 0;
	char marker[BBG_PATH];
	struct stat st;
	bb_slot_manifest m;
	return snprintf(marker, sizeof marker, "%s/" BBP_SLOT_MANAGED, folder) < (int)sizeof marker &&
		stat(marker, &st) && errno == ENOENT && slot_peek(folder, &m) && m.last_generation == BBP_INITIAL_GENERATION;
}

/* <folder>/Slot N of folder's playthrough (folder_playthrough). -1: not known, or too long. seen (or NULL), from the
 * same read: [0] N, [1] 0x80 | the occupied slots' bits when a Slots.ini was read, else 0. */
int ps1_progress_slot_dir(char *out, size_t cap, const char *folder, unsigned seen[2])
{
	const ps1_active_route_t *r = ps1_route;
	unsigned number, used;
	uint32_t generation;
	if (r && r->slot_dir[0] && folder && !strcmp(folder, r->folder)) {
		if (seen) {
			seen[0] = r->number;
			seen[1] = 0;
		}
		return snprintf(out, cap, "%s", r->slot_dir);
	}
	if (!is_routed_dir(folder) || !folder_playthrough(folder, &number, &generation, &used)) {
		if (cap) out[0] = 0;
		return -1;
	}
	if (seen) {
		seen[0] = number;
		seen[1] = used;
	}
	return bbp_progress_slot_dir(out, cap, folder, number);
}

static bool read_private_cards(ps1_active_route_t *route)
{
	if (!route->folder[0]) return true;
	char path[BBG_PATH];
	struct stat st;
	if (snprintf(path, sizeof path, "%s/" BBP_SLOT_JOURNAL, route->folder) >= (int)sizeof path ||
	    !stat(path, &st) || errno != ENOENT) return false;
	if (snprintf(path, sizeof path, "%s/" BBP_PS1_PRIVATE_CARDS, route->folder) >= (int)sizeof path)
		return false;
	FILE *f = fopen(path, "rb");
	if (!f) return errno == ENOENT;
	int mask = fgetc(f), extra = fgetc(f);
	bool good = mask > 0 && mask <= 3 && extra == EOF && !ferror(f);
	if (fclose(f)) good = false;
	if (good) route->private_cards = mask;
	return good;
}

BB_MENU_CODE bool ps1_progress_activate(const char *key, const char *folder, const char *backup_group)
{
	ps1_progress_clear();
	if (!key || !*key || !is_routed_dir(folder))
		return false;
	ps1_active_route_t *r = calloc(1, sizeof *r);
	if (!r)
		return false;
	if (snprintf(r->key, sizeof r->key, "%s", key) >= (int)sizeof r->key) {
		free(r);
		return false;
	}
	if (snprintf(r->folder, sizeof r->folder, "%s", folder) >= (int)sizeof r->folder) {
		free(r);
		return false;
	}
	if (backup_group && *backup_group &&
	    snprintf(r->backup_group, sizeof r->backup_group, "%s", backup_group) >= (int)sizeof r->backup_group) {
		free(r);
		return false;
	}
	/* the slot the route bound for this session; a slot-managed folder the route did not bind is never played as an
	 * implicit Slot 1 (fail closed) */
	unsigned number;
	uint32_t generation;
	int length = bbp_bound_playthrough(folder, &number, &generation) || slot_managed(folder) == 0 ?
		bbp_progress_slot_dir(r->slot_dir, sizeof r->slot_dir, folder, number) : -1;
	if (length < 0 || length >= (int)sizeof r->slot_dir || !read_private_cards(r)) {
		free(r);
		return false;
	}
	r->number = number;
	r->slots = !single_playthrough(folder, number, generation);
	ps1_route = r;
	history_set_alias(r->key, r->backup_group[0] ? r->backup_group : NULL);
	return true;
}

void ps1_progress_clear(void)
{
	history_set_alias(NULL, NULL);
	free(ps1_route);
	ps1_route = NULL;
}

const char *ps1_progress_active_dir(void)
{
	return ps1_route && ps1_route->folder[0] ? ps1_route->folder : NULL;
}

const char *ps1_progress_active_key(void)
{
	return ps1_route && ps1_route->key[0] ? ps1_route->key : NULL;
}

const char *ps1_progress_active_backup_group(void)
{
	return ps1_route && ps1_route->backup_group[0] ? ps1_route->backup_group : NULL;
}

static bool parse_st_slot(const char *ext, unsigned *slot_out)
{
	if (!ext || strncmp(ext, ".st", 3))
		return false;
	const char *d = ext + 3;
	if (*d < '0' || *d > '9')
		return false;
	unsigned slot = (unsigned)(*d++ - '0');
	if (slot && *d >= '0' && *d <= '9')
		slot = slot * 10u + (unsigned)(*d++ - '0');
	if (*d || slot > BB_PS1_QUICK)
		return false;
	*slot_out = slot;
	return true;
}

int ps1_progress_slot_path(char *out, size_t cap, const char *prefix, int slot, bool thm)
{
	const char *suf = thm ? ".thm" : "";
	if (is_routed_dir(prefix)) {
		if (slot < 0)
			return snprintf(out, cap, "%s/Continue.state%s", prefix, suf);
		if (slot == BB_PS1_QUICK)
			return snprintf(out, cap, "%s/Quick.state%s", prefix, suf);
		if (slot < BB_SLOTS)
			return snprintf(out, cap, "%s/Postcard %d.state%s", prefix, slot + 1, suf);
		if (cap)
			out[0] = 0;
		return -1;
	}
	if (slot < 0)
		return snprintf(out, cap, "%s" BBP_LOOSE_AUTO_EXT "%s", prefix, suf);
	return snprintf(out, cap, "%s" BBP_LOOSE_STATE_EXT_FMT "%s", prefix, slot, suf);
}

int ps1_route_progress(char *out, size_t cap, const char *dir, const char *key, const char *ext)
{
	const ps1_active_route_t *r = ps1_route;
	if (r && r->folder[0] && dir && key && ext && !strcmp(key, r->key)) {
		if (!strcmp(dir, BBP_SAVES_DIR) && !strcmp(ext, ".srm"))
			return snprintf(out, cap, "%s/Memory card 1.mcr", r->slot_dir);
		if (!strcmp(dir, BBP_STATES_DIR)) {
			if (!ext[0])
				return snprintf(out, cap, "%s", r->slot_dir);
			if (!strcmp(ext, BBP_LOOSE_AUTO_EXT))
				return ps1_progress_slot_path(out, cap, r->slot_dir, -1, false);
			unsigned slot = 0;
			if (parse_st_slot(ext, &slot))
				return ps1_progress_slot_path(out, cap, r->slot_dir, (int)slot, false);
		}
	}
	return snprintf(out, cap, "%s/%s%s", dir, key, ext);
}

/* The card port's number (1 or 2) when core_path is a shared card (saves/pcsx-cardN.mcd), else 0. */
static unsigned shared_port(const char *core_path)
{
	const size_t root_size = sizeof(BBP_SAVES_DIR);
	if (!core_path || strncmp(core_path, BBP_SAVES_DIR "/", root_size))
		return 0;
	const char *leaf = core_path + root_size;
	return !strcasecmp(leaf, "pcsx-card1.mcd") ? 1 : !strcasecmp(leaf, "pcsx-card2.mcd") ? 2 : 0;
}

/* A card the core names (a port in "Shared Between All Games" or "Game Code" mode) is no game's progress: the file is
 * named after the port or the disc's serial, and every game or image in that mode opens it. It stays at its 0.9.5 path
 * with its own backups, unless Save Slots gave this game a private copy of a shared port. */
int ps1_progress_card_route(char *out, size_t cap, const char *core_path)
{
	const ps1_active_route_t *r = ps1_route;
	unsigned port = shared_port(core_path);
	if (!r || !port)
		return 0;   /* no session folder, or not a shared port (Libretro, Game Code: their own paths) */
	if (!(r->private_cards & (1u << (port - 1))))
		/* a Save Slots playthrough without its own copy of a shared card never opens the shared file (its playthroughs
		 * would share one card); the 0.9.5 game and the original Slot 1 of a game that never had another playthrough
		 * share it as 0.9.5 does (single_playthrough) */
		return r->slots ? -1 : 0;
	int n = snprintf(out, cap, "%s/" BBP_PS1_SLOT_CARD_FMT, r->slot_dir, port);
	return n >= 0 && (size_t)n < cap ? 1 : -1;   /* a private path that cannot be named is never the shared file */
}

bool ps1_progress_card_path(char *out, size_t cap, const char *core_path)
{
	return ps1_progress_card_route(out, cap, core_path) > 0;
}

const char *ps1_progress_card_backup_group(const char *core_path)
{
	const ps1_active_route_t *r = ps1_route;
	unsigned port = shared_port(core_path);
	return r && port && (r->private_cards & (1u << (port - 1))) && r->backup_group[0] ? r->backup_group : NULL;
}

bool ps1_progress_is_routed(const char *path)
{
	return is_routed_dir(path);
}

BB_MENU_CODE const char *ps1_progress_state_path(char *out, size_t cap, const bbp_game *game, const char *path)
{
	if (!game || !game->progress_dir)
		return path;
	if (game->system || !game->key || !is_routed_dir(game->progress_dir))
		return NULL;
	const char root[] = BBP_STATES_DIR "/";
	const size_t root_size = sizeof root - 1;
	if (strncmp(path, root, root_size))
		return path;
	const char *name = path + root_size;
	size_t key_bytes = strlen(game->key);
	if (strncmp(name, game->key, key_bytes))
		return path;
	const char *ext = name + key_bytes;
	char slot_dir[530];
	int length = ps1_progress_slot_dir(slot_dir, sizeof slot_dir, game->progress_dir, NULL);
	if (length < 0 || length >= (int)sizeof slot_dir)
		return NULL;   /* the slot is not known: no path */
	if (!*ext) {
		length = snprintf(out, cap, "%s", slot_dir);
	} else if (!strcmp(ext, BBP_LOOSE_AUTO_EXT)) {
		length = snprintf(out, cap, "%s/Continue.state", slot_dir);
	} else if (!strncmp(ext, ".st", 3)) {
		unsigned slot = 0;
		if (!parse_st_slot(ext, &slot))
			return NULL;
		length = ps1_progress_slot_path(out, cap, slot_dir, (int)slot, false);
	} else {
		return path;
	}
	return length >= 0 && (size_t)length < cap ? out : NULL;
}

bool ps1_progress_cheat_in_folder(char *out, size_t cap, const char *dir, const char *ext)
{
	if (!is_routed_dir(dir) || !ext)
		return false;
	/* the cheat list is the game's; its switches are the playthrough's (Save Slots) */
	bool game_wide = !strcmp(ext, ".cht") || !strcmp(ext, ".txt");
	const char *rel = !strcmp(ext, ".cht") ? "Cheats.cht" : !strcmp(ext, ".txt") ? "Cheats.txt" :
		!strcmp(ext, ".codes") ? "Cheats on.ini" : !strcmp(ext, ".on") ? "Cheats on.legacy" : NULL;
	char slot_dir[530];
	if (!rel || (!game_wide && ps1_progress_slot_dir(slot_dir, sizeof slot_dir, dir, NULL) < 0))
		return false;
	int n = snprintf(out, cap, "%s/%s", game_wide ? dir : slot_dir, rel);
	return n >= 0 && (size_t)n < cap;
}

bool ps1_progress_cheat_path(char *out, size_t cap, const char *key, const char *ext)
{
	const char *active = ps1_progress_active_key();
	return key && active && !strcmp(key, active) &&
		ps1_progress_cheat_in_folder(out, cap, ps1_progress_active_dir(), ext);
}

void ps1_progress_cheat_or_loose(char *out, size_t cap, const char *key, const char *ext)
{
	if (!ps1_progress_cheat_path(out, cap, key, ext))
		bbp_path(out, cap, BBP_CHEATS, BBP_LOOSE(key), 0, ext);
}

const char *ps1_progress_ring_group(const char *prefix)
{
	if (is_routed_dir(prefix)) {
		const char *bg = ps1_progress_active_backup_group();
		if (bg)
			return bg;
	}
	const char *game = strrchr(prefix, '/');
	return game ? game + 1 : prefix;
}

const char *ps1_progress_slot_ring_ext(const char *path, char buf[16])
{
	const char *leaf = strrchr(path, '/');
	leaf = leaf ? leaf + 1 : path;
	if (!strcasecmp(leaf, "Quick.state")) return ".st12";
	if (!strncasecmp(leaf, "Postcard ", 9)) {
		const char *d = leaf + 9;
		size_t n = strspn(d, "0123456789");
		if (n >= 1 && n <= 2 && !strcasecmp(d + n, ".state")) {
			int num = atoi(d);
			if (num >= 1 && num <= BB_SLOTS) {
				snprintf(buf, 16, ".st%d", num - 1);
				return buf;
			}
		}
	}
	return strrchr(path, '.');
}

BB_MENU_CODE bool ps1_progress_list_slots(const char *prefix, unsigned *mask_out, unsigned char *present_out)
{
	DIR *d = opendir(prefix);
	if (!d)
		return false;
	struct dirent *e;
	for (errno = 0; (e = readdir(d)); errno = 0) {
		const char *n = e->d_name;
		if (strncasecmp(n, "Postcard ", 9))
			continue;
		const char *digits = n + 9;
		if (!*digits || digits[0] == '0')
			continue;
		size_t len = strspn(digits, "0123456789");
		if (!len || len > 2 || strncasecmp(digits + len, ".state", 6))
			continue;
		const char *tail = digits + len + 6;
		unsigned bit = !*tail ? (1u << SAFE_CURRENT) :
			!strcasecmp(tail, ".bak") ? (1u << SAFE_BACKUP) :
			!strcasecmp(tail, ".tmp") ? (1u << SAFE_TEMP) : 0;
		if (!bit)
			continue;
		int num = atoi(digits);
		if (num >= 1 && num <= BB_SLOTS) {
			int slot = num - 1;
			*mask_out |= 1u << slot;
			if (present_out)
				present_out[slot] |= (unsigned char)bit;
		}
	}
	bool failed = errno != 0;
	closedir(d);
	return !failed;
}

BB_MENU_CODE bool ps1_progress_find_deleted(const char *group, void *entry_out, int *slot_out)
{
	const char *dir = ps1_progress_active_dir();
	const char *key = ps1_progress_active_key();
	const char *bg = ps1_progress_active_backup_group();
	if (!dir || !key || !bg || !group || strcmp(group, key))
		return false;
	const char *prefix = ps1_route->slot_dir;
	hist_entry_t *entries = malloc(HIST_RING * sizeof *entries);
	int count = entries ? history_list(bg, false, entries, HIST_RING) : 0;
	bool found = false;
	for (int i = 0; i < count; i++) {
		unsigned slot = 0, present = 0;
		char expected[16], path[512];
		if (entries[i].kind != HIST_DELETE || strncmp(entries[i].ext, ".st", 3) ||
		    sscanf(entries[i].ext + 3, "%u", &slot) != 1 || slot >= BB_SLOTS)
			continue;
		snprintf(expected, sizeof expected, ".st%u", slot);
		if (strcmp(entries[i].ext, expected))
			continue;
		ps1_progress_slot_path(path, sizeof path, prefix, (int)slot, false);
		if (safe_candidates(path, &present) == SAFE_NAME_ABSENT) {
			memcpy(entry_out, &entries[i], sizeof entries[i]);
			*slot_out = (int)slot;
			found = true;
			break;
		}
	}
	free(entries);
	return found;
}

typedef struct { char key[512], folder[512], path[512]; } ps1_settings_binding;
static ps1_settings_binding *ps1_settings BB_LATE_BSS;

bool ps1_settings_bind(const char *key, const char *folder)
{
	free(ps1_settings);
	ps1_settings = NULL;
	if (!key || !folder)
		return true;
	ps1_settings_binding *b = calloc(1, sizeof *b);
	const bbp_game route = {.system = "ps1", .key = key, .progress_dir = folder};
	int n = b && is_routed_dir(folder) && bbp_new_state_base(folder) ?
		bbp_path(b->path, sizeof b->path, BBP_GAME_SETTINGS, &route, 0, NULL) : -1;
	if (n < 0 || n >= (int)sizeof b->path || snprintf(b->key, sizeof b->key, "%s", key) >= (int)sizeof b->key ||
	    snprintf(b->folder, sizeof b->folder, "%s", folder) >= (int)sizeof b->folder) {
		free(b);
		return false;
	}
	ps1_settings = b;
	return true;
}

const char *ps1_settings_folder(const char *key)
{
	const ps1_settings_binding *b = ps1_settings;
	return b && key && !strcmp(key, b->key) ? b->folder : NULL;
}

int ps1_route_settings(char *out, size_t cap, const char *key)
{
	const ps1_settings_binding *b = ps1_settings;
	if (b && key && !strcmp(key, b->key))
		return snprintf(out, cap, "%s", b->path);
	return snprintf(out, cap, BBP_LOOSE_SETTINGS_FMT, key);
}

int ps1_route_backup_group(char *out, size_t cap, const char *key)
{
	const char *group = ps1_progress_active_backup_group();
	return snprintf(out, cap, "%s", group ? group : key);
}
#endif
