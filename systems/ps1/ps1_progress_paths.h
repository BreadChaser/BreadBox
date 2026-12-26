/* PlayStation progress path formatting and active game-folder routing.
 *
 * ps1_format_progress() is called from pinned PlayStation code (emu.c) during
 * play, suspend and exit, so this object stays in normal cold/gap code and
 * never enters the resident menu tail. */
#ifndef BB_PS1_PROGRESS_PATHS_H
#define BB_PS1_PROGRESS_PATHS_H
#include <stdbool.h>
#include <stddef.h>
#include "bb_paths.h"

/* The same released save name gives the same folder tag in either layout. */
#define PS1_FOLDER_TAG_FMT "PS1-%08X"
static inline uint32_t ps1_save_name_hash(const char *s)
{
	uint32_t h = 2166136261u;   /* FNV-1a */
	for (; *s; s++)
		h = (h ^ (unsigned char)*s) * 16777619u;
	return h;
}

int ps1_format_progress(char *out, size_t cap, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));

#if BB_PS1_FOLDERS
#include "bb_progress_owner.h"

/* A card's identity among its game's backups: "." and its file name without the extension (".Memory card 1",
 * ".Memory card 2"). A moved game's cards (its own card, and a shared port Save Slots made private) share the game's
 * group, so each is found and restored only by its own name; the move carries the 0.9.5 copies of the game's card under
 * that name. Shared and Game Code cards stay at their 0.9.5 paths with their own groups. */
static inline void ps1_card_backup_ext(char out[16], const char *path)
{
	/* no libc calls: the resident module compiles this before its import shim */
	const char *leaf = path, *dot = NULL;
	for (const char *p = path; *p; p++) {
		if (*p == '/') leaf = p + 1, dot = NULL;
		else if (*p == '.') dot = p;
	}
	unsigned n = 0;
	out[n++] = '.';
	for (const char *p = leaf; *p && p != dot && n < 15; p++)
		out[n++] = *p;
	out[n] = 0;
}

/* Per-game settings of a moved game: bind key's Settings.ini inside folder (a
 * verified game folder under BB_PROGRESS_ROOT), or drop the binding (key or
 * folder NULL).
 * false: folder is not a game folder or the path does not fit; nothing is bound. */
bool ps1_settings_bind(const char *key, const char *folder);
/* The bound folder when key is the bound game, else NULL (cheats before launch). */
const char *ps1_settings_folder(const char *key);
/* gamecfg.c's settings path (release: snprintf(out, cap, fmt, key)): the bound
 * Settings.ini for the bound key, else the 0.9.5 file. */
int ps1_format_settings(char *out, size_t cap, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));
/* The Continue writer's backup group (release: snprintf(out, cap, "%s", key)):
 * the active game folder's group while a routed launch runs. */
int ps1_format_backup_group(char *out, size_t cap, const char *fmt, ...)
	__attribute__((format(printf, 3, 4)));
/* The bodies of the three snprintf-shaped formatters (ps1_folder_calls.c keeps those in the app, since a
 * trampoline cannot pass on "..."): make_path's "%s/%s%s", gamecfg's settings name, the Continue group. */
int ps1_route_progress(char *out, size_t cap, const char *dir, const char *key, const char *ext);
int ps1_route_settings(char *out, size_t cap, const char *key);
int ps1_route_backup_group(char *out, size_t cap, const char *key);


/* Bind or clear the verified game folder for the active PlayStation launch.
 * folder must live under BB_PROGRESS_ROOT "/"; backup_group under
 * BBP_PROGRESS_BACKUPS_DIR "/". */
bool ps1_progress_activate(const char *key, const char *folder, const char *backup_group);
void ps1_progress_clear(void);
/* The launch's move or resync (ps1_launch_folder_for_save), bound for the session:
 * NEW binds the folder; LEGACY binds nothing (the 0.9.5 paths). */
bbp_route_result ps1_launch_progress_for_save(const char *path, const char *save_name);
const char *ps1_progress_active_dir(void);
const char *ps1_progress_active_key(void);
const char *ps1_progress_active_backup_group(void);

/* Map a loose PlayStation state basename or primary file into the game's
 * Slot 1 folder. Resolved paths and ring files pass through unchanged.
 * Returns NULL for an invalid or unrepresentable routed state. */
const char *ps1_progress_state_path(char *out, size_t cap, const bbp_game *game, const char *path);

/* Format a PlayStation state or thumbnail path when prefix may be either a
 * loose states/<game> prefix or a routed <folder>/Slot 1 directory. */
int ps1_progress_slot_path(char *out, size_t cap, const char *prefix, int slot, bool thm);
/* <folder>/Slot N, the playthrough whose files a path of folder names (Save Slots): the session's bound slot; for a
 * menu read the bound slot, else the published Active slot, else (no slot records) Slot 1. -1: not known (an unreadable
 * Slots.ini or layout marker, an Active slot without a playthrough): no path, nothing guessed. seen (or NULL), from that
 * same read: [0] N, [1] 0x80 | the occupied slots' bits when Slots.ini was read (0: the bound or implicit slot). */
int ps1_progress_slot_dir(char *out, size_t cap, const char *folder, unsigned seen[2]);
/* Save Slots (app code, read only, ps1_slot_ports.c): the card ports a moved game's effective settings share with every
 * game (bit 0 port 1, bit 1 port 2: "Shared Between All Games"): the folder's own settings file, then the all-games
 * value, then defaults.ini (stock: port 2 shared). true with mask 0 is an answer. false: not known (not a PlayStation
 * game folder, its settings file unreadable or partly read, or a settings change of it not written yet): the caller
 * refuses or asks again, never takes it as 0. */
bool ps1_import_ports(const char *folder, unsigned *mask_out, bool *needs_libretro);
bool ps1_settings_identity(const char *path, const char *base, char *name, size_t cap, char serial[10]);
bool ps1_slot_disc_identity(const char *path, const char *base, char *name, size_t cap, char serial[10]);
bool ps1_slot_shared_ports(const char *folder, unsigned *mask_out);

/* A card the core names (Shared or Game Code mode) stays at its 0.9.5 path: true only for a shared port Save Slots gave
 * this game a private copy of (<folder>/Slot 1/Memory card N.mcr). */
bool ps1_progress_card_path(char *out, size_t cap, const char *core_path);
/* The card a shared port opens in this session: 1 the playthrough's private copy (in out), 0 the shared file (no
 * session folder, not a shared port, or a 0.9.5 game or implicit Slot 1 without a private copy), -1 none: a Save Slots
 * playthrough without its own copy, or a private path that cannot be named (the card is not opened). */
int ps1_progress_card_route(char *out, size_t cap, const char *core_path);

/* Backup group for a routed core card (NULL: the card's own 0.9.5 group). */
const char *ps1_progress_card_backup_group(const char *core_path);

/* Format per-game cheat paths inside the active game folder (codes in the
 * game folder, current switches in Slot 1). Returns false when not routed. */
bool ps1_progress_cheat_in_folder(char *out, size_t cap, const char *folder, const char *ext);
bool ps1_progress_cheat_path(char *out, size_t cap, const char *key, const char *ext);
void ps1_progress_cheat_or_loose(char *out, size_t cap, const char *key, const char *ext);

/* Helpers for savestates.c on routed <folder>/Slot 1 directories. */
bool ps1_progress_is_routed(const char *path);
const char *ps1_progress_ring_group(const char *prefix);
/* A Continue prefix's ring group: a moved game's backup group (the loose group's spelling is the release build's). */
#define PS1_RING_GROUP(prefix, loose) ((void)(loose), ps1_progress_ring_group(prefix))
const char *ps1_progress_slot_ring_ext(const char *path, char buf[16]);
bool ps1_progress_list_slots(const char *prefix, unsigned *mask_out, unsigned char *present_out);
bool ps1_progress_find_deleted(const char *group, void *entry_out, int *slot_out);
#else
#include <stdio.h>
#include <string.h>
static inline int ps1_progress_slot_path(char *out, size_t cap, const char *prefix, int slot, bool thm)
{
	return slot < 0
		? snprintf(out, cap, "%s" BBP_LOOSE_AUTO_EXT "%s", prefix, thm ? ".thm" : "")
		: snprintf(out, cap, "%s" BBP_LOOSE_STATE_EXT_FMT "%s", prefix, slot, thm ? ".thm" : "");
}
static inline const char *ps1_progress_active_dir(void) { return NULL; }
static inline bool ps1_progress_is_routed(const char *path) { (void)path; return false; }
static inline const char *ps1_progress_ring_group(const char *prefix)
{
	const char *g = strrchr(prefix, '/');
	return g ? g + 1 : prefix;
}
#define PS1_RING_GROUP(prefix, loose) (loose)
static inline const char *ps1_progress_slot_ring_ext(const char *path, char buf[16])
{
	(void)buf;
	return strrchr(path, '.');
}
static inline bool ps1_progress_list_slots(const char *p, unsigned *m, unsigned char *pr)
{
	(void)p; (void)m; (void)pr;
	return false;
}
static inline bool ps1_progress_find_deleted(const char *g, void *e, int *s)
{
	(void)g; (void)e; (void)s;
	return false;
}
#endif
#endif
