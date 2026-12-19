/* The path service (include/breadbox/bb_paths.h): where each file of one game goes. Today's layout, byte for byte:
 * the PlayStation's loose folders and one sub-folder per system everywhere else. */
#include "bb_paths.h"
#include "bb_progress_files.h"
#if BB_PROGRESS_PATHS
#pragma GCC optimize("Oz")
#include "bb_slots.h"
#include "bb_system.h"
#endif
#include "cold_code.h"
#include "fs_path.h"
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#ifdef __3DS__
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;
#endif

/* A folder of the layout: saves, states, games, cheats; a system adds its own sub-folder. */
static int folder_path(char *out, size_t cap, const char *folder, const bbp_game *g)
{
	return g->system ? snprintf(out, cap, "%s/%s/%s", BBP_ROOT, folder, g->system) : snprintf(out, cap, "%s/%s", BBP_ROOT, folder);
}

static int saved(char *out, size_t cap, const char *folder, const bbp_game *g, const char *ext, const char *arg)
{
	if (g->system) return snprintf(out, cap, "%s/%s/%s/%s%s%s", BBP_ROOT, folder, g->system, g->key, ext, arg);
	return snprintf(out, cap, "%s/%s/%s%s%s", BBP_ROOT, folder, g->key, ext, arg);
}

static int postcard(char *out, size_t cap, const bbp_game *g, const char *slot, const char *arg)
{
	char ext[24];
	snprintf(ext, sizeof ext, "%s%s", g->system ? ".state" : ".st", slot);
	return saved(out, cap, "states", g, ext, arg);
}

static int playlog_mark(char *out, size_t cap, const bbp_game *g)
{
	int n = snprintf(out, cap, "%s/%s.playlog-id", BBP_SAVES_DIR, g->key);
	for (size_t i = sizeof BBP_SAVES_DIR; i < cap && out[i]; i++)
		if (out[i] == ':') out[i] = '_';
	return n;
}

#if BB_PROGRESS_PATHS
/* The native FAT listing doesn't expose short aliases and uses a wider case
 * fold for UTF-16 names. This inventory proves absence for generated IDs only. */
bool bbp_generated_key(const char *key)
{
	return key && *key &&
		key[strspn(key, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_.")] == 0 &&
		strcmp(key, ".") && strcmp(key, "..");
}

int bbp_progress_slot_dir(char *out, size_t cap, const char *game, unsigned n)
{
	return snprintf(out, cap, "%s/Slot %u", game, n);
}

static int playthrough_group(char *out, size_t cap, const bbp_game *g, uint32_t generation)
{
	const char *owner = g->history_key ? g->history_key : g->key;
	if (!bbp_new_state_base(g->progress_dir) || !bbp_generated_key(owner) || !bbp_generated_key(g->system)) {
		if (cap) out[0] = 0;
		return -1;
	}
	return snprintf(out, cap, "%s/%s-%s-%lu", BBP_PROGRESS_BACKUPS_DIR, g->system, owner,
		(unsigned long)generation);
}
#endif

int bbp_backup_key(char *out, size_t cap, const bbp_game *g)
{
#if BB_PROGRESS_PATHS
	if (g->system && g->progress_dir) {
		/* the bound playthrough's ring (Save Slots: Slot 2 never writes Slot 1's history); unbound: Slot 1's. The
		 * shared runner (GB, NES) gives the save service its slot's own folder: the game folder is its parent. */
		unsigned number;
		uint32_t generation;
		char game[384];   /* the bound record's folder size */
		const char *slot = strrchr(g->progress_dir, '/');
		size_t n = slot ? (size_t)(slot - g->progress_dir) : 0;
		bool in_slot = slot && !strncmp(slot, "/Slot ", 6) && slot[6] >= '1' && slot[6] <= '0' + BBP_PLAYTHROUGH_COUNT &&
			!slot[7] && n < sizeof game;
		if (in_slot) memcpy(game, g->progress_dir, n), game[n] = 0;
		bbp_bound_playthrough(in_slot ? game : g->progress_dir, &number, &generation);
		return playthrough_group(out, cap, g, generation);
	}
	if (g->system && g->history_key) return snprintf(out, cap, "%s", g->history_key);
#else
	if (g->history_key) return snprintf(out, cap, "%s", g->history_key);
#endif
	if (g->system) return snprintf(out, cap, "%s-%s", g->system, g->key);
	return snprintf(out, cap, "%s", g->key);
}

#if BB_PROGRESS_PATHS
enum {
	BBP_FAMILY_DRAWINGS = 1u << 0,
	BBP_FAMILY_SETTINGS = 1u << 1,
	BBP_FAMILY_DRAWINGS_BLOCKED = 1u << 2,
	BBP_FAMILY_SETTINGS_BLOCKED = 1u << 3
};
static uint8_t families_moved BB_LATE_BSS;

/* Weak link to the system registry: in the real app, returns each registered system's display name
 * (trimmed at " /" or " (" so "Game Boy / Color" becomes "Game Boy"). Standalone host tests fall back to the id. */
const bb_system_t *bb_system_by_id(const char *id) __attribute__((weak));

static bool family_is_moved(unsigned bit)
{
	return (__atomic_load_n(&families_moved, __ATOMIC_ACQUIRE) & bit) != 0;
}

BB_MENU_CODE void bbp_families_use(bool drawings, bool settings)
{
	uint8_t cur = __atomic_load_n(&families_moved, __ATOMIC_ACQUIRE);
	uint8_t mask = (uint8_t)((cur & (BBP_FAMILY_DRAWINGS_BLOCKED | BBP_FAMILY_SETTINGS_BLOCKED)) |
		(drawings ? BBP_FAMILY_DRAWINGS : 0) | (settings ? BBP_FAMILY_SETTINGS : 0));
	__atomic_store_n(&families_moved, mask, __ATOMIC_RELEASE);
}

BB_MENU_CODE void bbp_families_set_blocked(bool drawings, bool settings)
{
	uint8_t cur = __atomic_load_n(&families_moved, __ATOMIC_ACQUIRE);
	uint8_t mask = (uint8_t)((cur & (BBP_FAMILY_DRAWINGS | BBP_FAMILY_SETTINGS)) |
		(drawings ? BBP_FAMILY_DRAWINGS_BLOCKED : 0) | (settings ? BBP_FAMILY_SETTINGS_BLOCKED : 0));
	__atomic_store_n(&families_moved, mask, __ATOMIC_RELEASE);
}

bool bbp_family_blocked(bool settings)
{
	return family_is_moved(settings ? BBP_FAMILY_SETTINGS_BLOCKED : BBP_FAMILY_DRAWINGS_BLOCKED);
}

BB_MENU_CODE bool bbp_family_ready(bool settings)
{
	if (bbp_family_blocked(settings)) return false;
	mkdir(settings ? bbp_settings_dir() : bbp_drawings_dir(), 0777);
	return true;
}

const char *bbp_drawings_dir(void)
{
	return family_is_moved(BBP_FAMILY_DRAWINGS) ? BBP_DRAWINGS_NEW_DIR : BBP_DOODLES_DIR;
}

const char *bbp_board_file(void)
{
	return family_is_moved(BBP_FAMILY_DRAWINGS) ? BBP_DRAWINGS_NEW_DIR "/board.dat" : BBP_BOARD_FILE;
}

const char *bbp_settings_dir(void)
{
	return family_is_moved(BBP_FAMILY_SETTINGS) ? BBP_SETTINGS_NEW_DIR : BBP_CONFIG_DIR;
}

const char *bbp_config_file(void)
{
	return family_is_moved(BBP_FAMILY_SETTINGS) ? BBP_SETTINGS_NEW_DIR "/BreadBox.ini" : BBP_CONFIG_FILE;
}

const char *bbp_touch_side_marker(void)
{
	return family_is_moved(BBP_FAMILY_SETTINGS) ? BBP_SETTINGS_NEW_DIR "/touch-side-migrated-v2" : BBP_UNIFIED_SIDE_MARKER;
}

const char *bbp_touch_intro_marker(void)
{
	return family_is_moved(BBP_FAMILY_SETTINGS) ? BBP_SETTINGS_NEW_DIR "/touch-controls-seen-v2" : BBP_TOUCH_INTRO_MARKER;
}

static void settings_system_name(char *out, size_t cap, const char *sys)
{
	const bb_system_t *s = bb_system_by_id ? bb_system_by_id(sys) : NULL;
	const char *name = s && s->name && s->name[0] ? s->name : sys;
	size_t len = strlen(name);
	const char *cut = strstr(name, " /");
	if (cut && (size_t)(cut - name) < len) len = (size_t)(cut - name);
	cut = strstr(name, " (");
	if (cut && (size_t)(cut - name) < len) len = (size_t)(cut - name);
	snprintf(out, cap, "%.*s", (int)len, name);
}
#endif

bool bbp_rtc_path(char *out, size_t cap, const char *battery)
{
	const size_t suffix = sizeof BBP_BATTERY_EXT - 1;
	size_t length = strlen(battery);
	if (length < suffix || strcmp(battery + length - suffix, BBP_BATTERY_EXT))
		return false;
	/* "<name>.sav" -> "<name>.rtc": the clock is named by the same record as the save, never guessed */
	int written = snprintf(out, cap, "%.*s" BBP_RTC_EXT, (int)(length - suffix), battery);
	return written >= 0 && (size_t)written < cap;
}

static int backup_group_path(char *out, size_t cap, const bbp_game *g)
{
	size_t prefix = sizeof(BBP_BACKUPS_DIR "/") - 1;
	snprintf(out, cap, "%s/", BBP_BACKUPS_DIR);
	int length = bbp_backup_key(prefix < cap ? out + prefix : NULL, prefix < cap ? cap - prefix : 0, g);
	return length < 0 ? length : (int)prefix + length;
}

#if BB_PROGRESS_PATHS
enum { BBP_USE_LEGACY = -2 };

static bool playthrough_kind(bbp_kind kind)
{
	const uint32_t kinds = (1u << BBP_BATTERY) | (1u << BBP_RTC) | (1u << BBP_STATE_BASE) |
		(1u << BBP_POSTCARD) | (1u << BBP_CONTINUE) | (1u << BBP_BACKUP_GROUP) |
		(1u << BBP_FOLDER_SAVES) | (1u << BBP_FOLDER_STATES) | (1u << BBP_CHEATS_ON);
	return (unsigned)kind < 32 && (kinds & (1u << kind));
}

const char bbp_special_state_names[][9] = {"Continue", "Undo", "Quick"};

static int local_postcard(char *out, size_t cap, const char *dir, unsigned n, const char *suffix)
{
	if (n >= BB_SLOT_CONTINUE && n <= BB_SLOT_QUICK)
		return snprintf(out, cap, "%s/%s" BBP_STATE_FILE_STEM "%s", dir, bbp_special_state_names[n - BB_SLOT_CONTINUE], suffix);
	int card = n > BB_SLOT_LAST ? -1 : bb_slot_card((int)n);
	if (card < 0) return -1;
	return snprintf(out, cap, "%s/" BBP_POSTCARD_PREFIX "%d" BBP_STATE_FILE_STEM "%s", dir, bb_slot_shown(card), suffix);
}

bool bbp_new_state_base(const char *base)
{
	return !strncmp(base, BB_PROGRESS_ROOT "/", sizeof(BB_PROGRESS_ROOT));
}

int bbp_progress_owner_path(char *out, size_t cap, const char *dir, const char *suffix)
{
	return snprintf(out, cap, "%s/game%s", dir, !*suffix || !strcmp(suffix, ".owner") ? ".id" : suffix);
}

BB_MENU_CODE void bbp_owner_hex(const uint8_t digest[32], char out[65])
{
	static const char hex[] = "0123456789ABCDEF";
	for (unsigned i = 0; i < 32; i++) {
		out[i * 2] = hex[digest[i] >> 4];
		out[i * 2 + 1] = hex[digest[i] & 15];
	}
	out[64] = 0;
}

int bbp_playthrough_path(char *out, size_t cap, bbp_kind kind, const bbp_playthrough *slot,
	unsigned n, const char *suffix)
{
	const bbp_game *g = slot->game;
	if (!playthrough_kind(kind)) goto invalid;
	if (!g->system || !g->progress_dir) {
		if (slot->number != BBP_FIRST_PLAYTHROUGH || slot->generation) goto invalid;
		return bbp_path(out, cap, kind, g, n, suffix);
	}
	if (!slot->number || slot->number > BBP_PLAYTHROUGH_COUNT || !slot->generation ||
	    !bbp_new_state_base(g->progress_dir) || (suffix && strpbrk(suffix, "\\/:*?\"<>|")))
		goto invalid;
	if (kind == BBP_BACKUP_GROUP) return playthrough_group(out, cap, g, slot->generation);
	char dir[512];
	int length = bbp_progress_slot_dir(dir, sizeof dir, g->progress_dir, slot->number);
	if (length < 0 || length >= (int)sizeof dir) goto invalid;
	if (kind == BBP_POSTCARD || kind == BBP_CONTINUE)
		return local_postcard(out, cap, dir, kind == BBP_CONTINUE ? BB_SLOT_CONTINUE : n, suffix ? suffix : "");
	if (kind == BBP_BATTERY || kind == BBP_RTC) {
		char recorded[128];
		const char *name = g->save_name;
		if (!name && bbp_first_folder_save_name && bbp_first_folder_save_name(g->progress_dir, recorded, sizeof recorded))
			name = recorded;   /* a first Play's folder still being made: the name it will record */
		if (!name && bbp_recorded_save_name) {
			if (!bbp_recorded_save_name(g->progress_dir, recorded, sizeof recorded)) goto invalid;
			name = recorded;
		}
		if (!name || !*name) goto invalid;           /* no recorded name: no save or clock path */
		return snprintf(out, cap, "%s/%s%s", dir, name, kind == BBP_BATTERY ? BBP_BATTERY_EXT : BBP_RTC_EXT);
	}
	if (kind == BBP_CHEATS_ON)
		return snprintf(out, cap, "%s/Cheats on.ini", dir);
	return snprintf(out, cap, "%s", dir);
invalid:
	if (cap) out[0] = 0;
	return -1;
}

#ifdef __3DS__
#include <3ds.h>
#else
#include <pthread.h>
#endif

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE void bbp_settings_lock(bool take)
{
#ifdef __3DS__
	static LightLock lock BB_LATE_BSS = __LOCK_INITIALIZER;
	if (take) LightLock_Lock(&lock);
	else LightLock_Unlock(&lock);
#else
	static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
	if (take) pthread_mutex_lock(&lock);
	else pthread_mutex_unlock(&lock);
#endif
}
#endif

/* One menu writer publishes the record once. Save and index workers share
 * its lock for the entire binding, including the directory comparison.
 * No allocations or filesystem calls while holding the lock. */
typedef struct {
#ifdef __3DS__
	LightLock lock;
#else
	pthread_mutex_t lock;
#endif
	unsigned number;
	uint32_t generation;
	char dir[384];
} bound_record;
static BB_LATE_BSS bound_record *bound;

static void binding_lock(bound_record *b)
{
#ifdef __3DS__
	LightLock_Lock(&b->lock);
#else
	pthread_mutex_lock(&b->lock);
#endif
}

static void binding_unlock(bound_record *b)
{
#ifdef __3DS__
	LightLock_Unlock(&b->lock);
#else
	pthread_mutex_unlock(&b->lock);
#endif
}

bool bbp_bind_playthrough(const char *progress_dir, unsigned number, uint32_t generation)
{
	bool ok = progress_dir && number && number <= BBP_PLAYTHROUGH_COUNT && generation &&
		strlen(progress_dir) < sizeof bound->dir;
	bound_record *b = __atomic_load_n(&bound, __ATOMIC_ACQUIRE);
	if (!b) {
		if (!ok) return true;                              /* nothing bound yet: nothing to unbind */
		b = calloc(1, sizeof *b);
		if (!b) return false;                              /* not bound: the launch route refuses the launch */
#ifdef __3DS__
		LightLock_Init(&b->lock);
#else
		if (pthread_mutex_init(&b->lock, NULL)) { free(b); return false; }
#endif
		__atomic_store_n(&bound, b, __ATOMIC_RELEASE);
	}
	binding_lock(b);
	memset(b->dir, 0, sizeof b->dir);
	if (ok) memcpy(b->dir, progress_dir, strlen(progress_dir));
	b->number = ok ? number : 0;
	b->generation = ok ? generation : 0;
	binding_unlock(b);
	return ok || !progress_dir;
}

bool bbp_bound_playthrough(const char *progress_dir, unsigned *number, uint32_t *generation)
{
	*number = BBP_FIRST_PLAYTHROUGH;
	*generation = BBP_INITIAL_GENERATION;
	bound_record *b = __atomic_load_n(&bound, __ATOMIC_ACQUIRE);
	if (!progress_dir || !b) return false;
	binding_lock(b);
	bool match = b->number && !strncmp(b->dir, progress_dir, sizeof b->dir);
	if (match) { *number = b->number; *generation = b->generation; }
	binding_unlock(b);
	return match;
}

static int local_path(char *out, size_t cap, bbp_kind kind, const bbp_game *game, unsigned n, const char *suffix)
{
	const char *dir = game->progress_dir, *file;
	if (playthrough_kind(kind)) {
		bbp_playthrough slot = {game, BBP_FIRST_PLAYTHROUGH, BBP_INITIAL_GENERATION};
		bbp_bound_playthrough(dir, &slot.number, &slot.generation);
		return bbp_playthrough_path(out, cap, kind, &slot, n, suffix);
	}
	if (!bbp_new_state_base(dir) || strpbrk(suffix, "\\/:*?\"<>|")) return -1;
	switch (kind) {
	case BBP_IDENTITY:
		return bbp_progress_owner_path(out, cap, dir, suffix);
	case BBP_FOLDER_GAMES:
	case BBP_FOLDER_CHEATS:
		return snprintf(out, cap, "%s", dir);
	case BBP_GAME_SETTINGS:
	case BBP_CONFIG_GAME:
	case BBP_PROFILE: file = !strcmp(suffix, "controls") ? "Controls.ini" : "Settings.ini"; break;
	case BBP_CHEATS:
		file = "Cheats.cht"; break;
	case BBP_SLOTS_FILE:
		file = BBP_SLOT_MANIFEST_NAME; break;
	case BBP_NOTEBOOK:
		file = BBP_NOTEBOOK_DIR; break;
	default:
		return BBP_USE_LEGACY;
	}
	return snprintf(out, cap, "%s/%s", dir, file);
}
#endif

int bbp_shared_state_path(char *out, size_t cap, const char *base, unsigned n, const char *suffix)
{
#if BB_PROGRESS_PATHS
	if (bbp_new_state_base(base))
		return local_postcard(out, cap, base, n, suffix);
#endif
	return snprintf(out, cap, BBP_STATE_PATH_FMT "%s", base, n, suffix);
}

__attribute__((section(".bb_menu.text.sd_path")))
int bbp_path(char *out, size_t cap, bbp_kind kind, const bbp_game *g, unsigned n, const char *arg)
{
	char slot[12];
	if (!arg) arg = "";
#if BB_PROGRESS_PATHS
	/* Only cartridge adapters opt into per-game folders in this build. */
	if (g && g->system && g->progress_dir) {
		int length = local_path(out, cap, kind, g, n, arg);
		if (length != BBP_USE_LEGACY) {
			if (length < 0 && cap) out[0] = 0;
			return length;
		}
	}
#endif
	switch (kind) {
	case BBP_BATTERY:
	case BBP_RTC: {
		const char *ext = kind == BBP_RTC ? BBP_RTC_EXT : (g->system ? BBP_BATTERY_EXT : ".srm");
#if BB_PROGRESS_PATHS
		if (g->system && g->save_dir) {
#else
		if (g->save_dir) {
#endif
			char name[512];
			if (snprintf(name, sizeof name, "%s%s", g->key, ext) >= (int)sizeof name ||
			    !fs_path_join(out, cap, g->save_dir, name)) return (int)cap;
			return (int)strlen(out);
		}
		return saved(out, cap, "saves", g, ext, "");
	}
	case BBP_IDENTITY: return saved(out, cap, "saves", g, arg, "");
	case BBP_STATE_BASE: return saved(out, cap, "states", g, "", "");
	case BBP_POSTCARD: snprintf(slot, sizeof slot, "%u", n); return postcard(out, cap, g, slot, arg);
	case BBP_CONTINUE:
		return g->system ? postcard(out, cap, g, "10", arg) : saved(out, cap, "states", g, BBP_LOOSE_AUTO_EXT, arg);
	case BBP_GAME_SETTINGS: return snprintf(out, cap, BBP_LOOSE_SETTINGS_FMT, g->key);
	case BBP_PROFILE: return snprintf(out, cap, "%s/%s/%s-%s.ini", BBP_GAMES_DIR, g->system, g->key, arg);
	case BBP_PROFILE_SYSTEM:
#if BB_PROGRESS_PATHS
		if (family_is_moved(BBP_FAMILY_SETTINGS)) {
			char name[64];
			settings_system_name(name, sizeof name, g->system);
			if (!strcmp(arg, "settings")) return snprintf(out, cap, "%s/%s.ini", BBP_SETTINGS_NEW_DIR, name);
			if (!strcmp(arg, "controls")) return snprintf(out, cap, "%s/%s Controls.ini", BBP_SETTINGS_NEW_DIR, name);
			return snprintf(out, cap, "%s/%s %s.ini", BBP_SETTINGS_NEW_DIR, name, arg);
		}
#endif
		return snprintf(out, cap, "%s/%s-%s.ini", BBP_CONFIG_DIR, g->system, arg);
	case BBP_CONFIG_GAME: return snprintf(out, cap, "%s/%s.ini", BBP_CONFIG_DIR, g->key);
	case BBP_CONFIG_SYSTEM:
#if BB_PROGRESS_PATHS
		if (family_is_moved(BBP_FAMILY_SETTINGS)) {
			char name[64];
			settings_system_name(name, sizeof name, g->system);
			return snprintf(out, cap, "%s/%s.ini", BBP_SETTINGS_NEW_DIR, name);
		}
#endif
		return snprintf(out, cap, BBP_SYSTEM_CONFIG("%s"), g->system);
	case BBP_CHEATS: return saved(out, cap, "cheats", g, g->system ? ".cht" : arg, "");
	case BBP_BACKUP_GROUP: return backup_group_path(out, cap, g);
	case BBP_RECORDING: return snprintf(out, cap, "%s/%s", BBP_RECORDINGS_DIR, g->key);
	case BBP_PLAYLOG_MARK: return playlog_mark(out, cap, g);
	case BBP_FOLDER_SAVES:
#if BB_PROGRESS_PATHS
		return g->system && g->save_dir ? snprintf(out, cap, "%s", g->save_dir) : folder_path(out, cap, "saves", g);
#else
		return g->save_dir ? snprintf(out, cap, "%s", g->save_dir) : folder_path(out, cap, "saves", g);
#endif
	case BBP_FOLDER_STATES: return folder_path(out, cap, "states", g);
	case BBP_FOLDER_GAMES: return folder_path(out, cap, "games", g);
	case BBP_FOLDER_CHEATS: return folder_path(out, cap, "cheats", g);
	case BBP_FOLDER_CONFIG: return snprintf(out, cap, "%s", bbp_settings_dir());
	case BBP_ROM_CACHE: return snprintf(out, cap, "%s/%s/%s%s", BBP_CACHE_DIR, g->system, g->key, arg);
	case BBP_ROM_CACHE_DIR: return snprintf(out, cap, "%s/%s", BBP_CACHE_DIR, g->system);
	case BBP_ID_CACHE: return snprintf(out, cap, "%s/%s" BBP_CART_ID_DIR_SUFFIX "/%s%s", BBP_CACHE_DIR, g->system, g->key, arg);
	case BBP_ID_CACHE_DIR: return snprintf(out, cap, "%s/%s" BBP_CART_ID_DIR_SUFFIX, BBP_CACHE_DIR, g->system);
	case BBP_CHEATS_ON:
	case BBP_SLOTS_FILE:
	case BBP_NOTEBOOK:
		if (cap) out[0] = 0;
		return -1;
	}
	if (cap) out[0] = 0;
	return 0;
}

static bool made(const char *dir)
{
	return !mkdir(dir, 0777) || errno == EEXIST;
}


bool bbp_make_folders(bbp_kind folder, const bbp_game *g, bool stop_on_error)
{
	static const struct { bbp_kind kind; const char *dir; } base[] = {
		{ BBP_FOLDER_SAVES, BBP_SAVES_DIR }, { BBP_FOLDER_STATES, BBP_STATES_DIR }, { BBP_FOLDER_GAMES, BBP_GAMES_DIR },
		{ BBP_FOLDER_CHEATS, BBP_CHEATS_DIR }, { BBP_FOLDER_CONFIG, BBP_CONFIG_DIR },
	};
	char dir[512];
	for (unsigned i = 0; i < sizeof base / sizeof *base; i++)
		if (base[i].kind == folder) {
#if BB_PROGRESS_PATHS
			if (g->system && g->progress_dir && folder != BBP_FOLDER_CONFIG) return true; /* the resolver made it */
			const char *root = folder == BBP_FOLDER_CONFIG ? bbp_settings_dir() : base[i].dir;
			bool ok = made(root);
#else
			bool ok = made(base[i].dir);
#endif
			if ((ok || !stop_on_error) && g->system && folder != BBP_FOLDER_CONFIG) {
				bbp_path(dir, sizeof dir, folder, g, 0, NULL);
				ok = made(dir) && ok;
			}
			return ok;
		}
	return false;
}
