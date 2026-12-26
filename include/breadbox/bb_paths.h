/* Where BreadBox keeps its files on the SD card: the ONE place that knows.
 *
 * Callers ask for a kind of file ("this game's battery save", "postcard 3", "the settings file", "the log") and
 * never write a folder or file name. Moving a kind to another folder changes
 * this header and bb_paths.c, nothing else.
 *
 * Two parts:
 *  - fixed names (BBP_*_DIR, BBP_*_FILE): the same text everywhere, so they are string literals (static tables,
 *    sizeof checks, and code pinned in the layout need them at compile time);
 *  - files of one game: bbp_path() with a bbp_game and a kind.
 *
 * Files the data pack lane fetches to the card (cheat lists, presets) get their entries in the "fetched data"
 * block below; nothing else in this file needs to change for them. */
#ifndef BB_PATHS_H
#define BB_PATHS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bb_progress_build.h"
#ifndef BBP_ROOT   /* host tests that keep the files in a folder of their own define BBP_ROOT first */
#include "app_policy.h"
#define BBP_ROOT           APP_SD_ROOT
#endif

/* For parent walks, slash points at a '/' in path. Neither the empty prefix
 * of /file nor the mounted device of sdmc:/file is a directory to create. */
static inline bool bbp_root_slash(const char *path, const char *slash)
{
	return slash == path || slash[-1] == ':';
}

/* ---- fixed folders ------------------------------------------------------------------------------------------ */
#define BBP_ROOT_PATH      APP_SD_PATH   /* the same place for the 3DS file service (no "sdmc:") */
#define BBP_PARENT_DIR     "sdmc:/3ds"   /* the folder the app folder sits in */
#define BBP_BIOS_SUFFIX    "/bios"
#define BBP_BIOS_DIR       BBP_ROOT BBP_BIOS_SUFFIX
#define BBP_BIOS_PATH      BBP_ROOT_PATH BBP_BIOS_SUFFIX
#define BBP_SAVES_DIR      BBP_ROOT "/saves"
#define BBP_STATES_DIR     BBP_ROOT "/states"
#define BBP_GAMES_DIR      BBP_ROOT "/games"
#define BBP_CONFIG_DIR     BBP_ROOT "/config"
#define BBP_CHEATS_DIR     BBP_ROOT "/cheats"
#define BBP_BACKUPS_DIR    BBP_ROOT "/backups"
#define BBP_DOODLES_DIR    BBP_ROOT "/doodles"   /* the owner calls it Drawings: waits for a copy-based move (a rename would hide it from 0.9.5) */
#define BBP_UPDATES_DIR    BBP_ROOT "/updates"
#define BBP_IMPORT_REL     "import/psx3d"
#define BBP_IMPORT_DIR     BBP_ROOT "/" BBP_IMPORT_REL
#define BBP_COVERS_DIR     BBP_ROOT "/covers"
#define BBP_CACHE_NAME     "Cache"
#define BBP_CACHE_DIR      BBP_ROOT "/" BBP_CACHE_NAME
#define BBP_COVER_CACHE_DIR BBP_CACHE_DIR "/covers"
#define BBP_LOGOS_DIR      BBP_CACHE_DIR "/logos"
#define BBP_SHELF_DIR      BBP_CACHE_DIR "/shelf"
#define BBP_LOGS_REL       "/Logs"
#define BBP_LOGS_DIR       BBP_ROOT BBP_LOGS_REL
#define BBP_DEV_DIR        BBP_ROOT "/Dev"
#define BBP_PRESETS_DIR    BBP_ROOT "/presets"
#define BBP_RECORDINGS_DIR BBP_DEV_DIR "/recordings"
#define BBP_BENCH_DIR      BBP_DEV_DIR "/bench"
#ifndef BBP_THEMES_DIR
#define BBP_THEMES_DIR     BBP_ROOT "/Themes"
#endif
/* Standalone drop-ins (no theme.ini): <name>.bcfnt fonts and <pack>/<icon>.png icon packs (docs/theming.md). */
#ifndef BBP_FONTS_DIR
#define BBP_FONTS_DIR      BBP_ROOT "/Fonts"
#endif
#ifndef BBP_ICONS_DIR
#define BBP_ICONS_DIR      BBP_ROOT "/Icons"
#endif

/* Downloaded game data. The release updater has its own independent folder. */
#define BBP_PRESETS_PREVIOUS_DIR BBP_PRESETS_DIR ".old"
#define BBP_DATA_DIR          BBP_CACHE_DIR "/Data"
#define BBP_DATA_CURRENT_DIR  BBP_DATA_DIR "/current"
#define BBP_DATA_PREVIOUS_DIR BBP_DATA_DIR "/previous"
#define BBP_DATA_NEW_DIR      BBP_DATA_DIR "/new"
#define BBP_DATA_RETIRED_DIR  BBP_DATA_DIR "/retired"
#define BBP_DATA_STATE_FILE   BBP_DATA_DIR "/state.txt"
#define BBP_DATA_DOWNLOAD_FILE BBP_DATA_DIR "/download.tmp"
#define BBP_DATA_FIXTURE_DIR  BBP_DATA_DIR "/fixture"

/* Paths used only to recognize files from older cards. */
#define BBP_LEGACY_CACHE_NAME    "cache"
#define BBP_LEGACY_CACHE_DIR     BBP_ROOT "/" BBP_LEGACY_CACHE_NAME
#define BBP_CART_ID_DIR_SUFFIX   "-id"
#define BBP_LEGACY_CART_CACHE_FMT BBP_LEGACY_CACHE_DIR "/%s%s"
#define BBP_LEGACY_PLAYLIST_DIR  BBP_ROOT "/m3u"
#define BBP_LEGACY_LOGOS_DIR     BBP_ROOT "/logos"
#define BBP_LEGACY_LOGO_FMT      BBP_LEGACY_LOGOS_DIR "/%s.png"
#define BBP_LEGACY_RECORDINGS_DIR BBP_ROOT "/recordings"
#define BBP_LEGACY_RECORDING_FMT BBP_LEGACY_RECORDINGS_DIR "/%s"
#define BBP_LEGACY_LIBRARY_INDEX BBP_ROOT "/library-index"
#define BBP_LEGACY_LIBRARY_TXT   BBP_ROOT "/library.txt"
#define BBP_LEGACY_LAST_PICTURE  BBP_SAVES_DIR "/last-picture.thm"
#define BBP_LEGACY_SHELF_BOXES   BBP_LEGACY_CACHE_DIR "/shelf-boxes.dat"
#define BBP_LEGACY_SHELF_GRAIN   BBP_LEGACY_CACHE_DIR "/shelf-grain-1.l8"
#define BBP_LEGACY_COVERS_STATE  BBP_COVERS_DIR "/state.txt"
#define BBP_LEGACY_COVERS_THUMBS BBP_COVERS_DIR "/thumbs.pk"

/* ---- fixed files -------------------------------------------------------------------------------------------- */
#define BBP_CONFIG_FILE          BBP_ROOT "/config.ini"
#define BBP_SCAN_FMT             BBP_COVER_CACHE_DIR "/scan-%016llx-%d.rgba"
#define BBP_BOX_ART_FMT          BBP_CONFIG_DIR "/%s.art"
#define BBP_BOX_ONLINE_FMT       BBP_CONFIG_DIR "/match-%016llx.png"
#define BBP_BIOS_INDEX_FILE      BBP_CONFIG_DIR "/firmware-index"
#define BBP_SYSTEM_CONFIG(sys)  BBP_CONFIG_DIR "/" sys ".ini"
#define BBP_GAMES_INI_FILE       BBP_ROOT "/games.ini"
#define BBP_SWITCHES_FILE        BBP_ROOT "/switches.txt"
#define BBP_SWITCHES_TMP_FILE    BBP_ROOT "/switches.update.tmp"
#define BBP_SWITCHES_BAK_FILE    BBP_ROOT "/switches.update.bak"
#define BBP_UPDATES_PREF_FILE    BBP_ROOT "/updates.txt"
#define BBP_DOODLE_FMT           "%s/%08lx.bbd"
#define BBP_BOARD_FILE           BBP_ROOT "/board.dat"
#define BBP_SETUP_MOVE_RECEIPT   BBP_ROOT "/setup-save-batch-v1"
#define BBP_LIBRARY_INDEX_FILE   BBP_CACHE_DIR "/library-index"
#define BBP_LIBRARY_TXT_FILE     BBP_CACHE_DIR "/library.txt"
#define BBP_LAST_PICTURE_FILE    BBP_CACHE_DIR "/last-picture.thm"
#define BBP_FORWARDER_LEDGER_FILE BBP_ROOT "/forwarders.ledger"
#define BBP_PLAYLOG_FILE         BBP_SAVES_DIR "/playlog.ini"
#define BBP_FAVOURITES_FILE      BBP_SAVES_DIR "/favourites.ini"
#define BBP_LOG_NAME             "log.txt"
#define BBP_LOG_STEM             "log."
#define BBP_LOG_EXT              ".txt"
#define BBP_LOG_FILE             BBP_LOGS_DIR "/" BBP_LOG_NAME
#define BBP_LOG_FILE_FMT         BBP_LOGS_DIR "/%s"
#define BBP_LEGACY_LOG_FILE      BBP_ROOT "/" BBP_LOG_NAME
#define BBP_LOG_N_FMT            BBP_LOGS_DIR "/" BBP_LOG_STEM "%d" BBP_LOG_EXT
#define BBP_LOG_ROTATED(n)       BBP_LOGS_DIR "/" BBP_LOG_STEM #n BBP_LOG_EXT
#define BBP_NOTICE_NAME          "postcard-failed"   /* the notice store's file name; its parts add ".1", ".2", ".stage" */
#define BBP_NOTICE_FILE          BBP_LOGS_DIR "/" BBP_NOTICE_NAME
#define BBP_STORAGE_STAMP_DIR   BBP_CACHE_DIR "/layout-096"
#define BBP_NOTICE_MIGRATION_DIR BBP_LOGS_DIR "/notice-layout-096"
#define BBP_LEGACY_NOTICE_FILE   BBP_ROOT "/" BBP_NOTICE_NAME
#define BBP_SHELF_BOXES_FILE     BBP_SHELF_DIR "/shelf-boxes.dat"
#define BBP_SHELF_GRAIN_FILE     BBP_SHELF_DIR "/shelf-grain-1.l8"
#define BBP_COVERS_STATE_FILE    BBP_COVER_CACHE_DIR "/state.txt"
#define BBP_COVERS_THUMBS_FILE   BBP_COVER_CACHE_DIR "/thumbs.pk"
#define BBP_COVERS_DOWNLOAD_FILE BBP_COVER_CACHE_DIR "/download.tmp"
#define BBP_COVERS_DOWNLOAD_FMT  BBP_COVER_CACHE_DIR "/download%d.tmp"
/* History can supply an alternate root when importing or running host fixtures. */
#define BBP_BACKUP_DIR_PATH(out, cap, root, group) fs_path_join((out), (cap), (root), (group))
#define BBP_BACKUP_NAME_FMT     "%08u-%s-%lld%s"
#define BBP_BATTERY_EXT         ".sav"
#define BBP_RTC_EXT             ".rtc"
#define BBP_LOOSE_AUTO_EXT        ".sta"
#define BBP_LOOSE_STATE_EXT_FMT   ".st%d"
#define BBP_STATE_FILE_STEM     ".state"
#define BBP_STATE_EXT_FMT       BBP_STATE_FILE_STEM "%u"
#define BBP_STATE_PATH_FMT      "%s" BBP_STATE_EXT_FMT
#define BBP_BATTERY_FMT(sys)    BBP_OLD_SAVES(sys) "/%s.sav"
#define BBP_STATE_BASE_FMT(sys) BBP_OLD_STATES(sys) "/%s"
#define BBP_LOOSE_SETTINGS_FMT    BBP_GAMES_DIR "/%s.ini"
/* These call sites have fixed instruction and literal layout. The formatting
 * macros preserve that code while keeping the path policy here. */
#define BBP_FORMAT_LOOSE_PROGRESS(out, cap, dir, key, ext) \
	snprintf((out), (cap), "%s/%s%s", (dir), (key), (ext))
#define BBP_FORMAT_LOOSE_SETTINGS(out, cap, key) \
	snprintf((out), (cap), BBP_LOOSE_SETTINGS_FMT, (key))
#define BBP_FORMAT_CART_BATTERY(out, cap, system, key) \
	snprintf((out), (cap), BBP_BATTERY_FMT(system), (key))
#define BBP_FORMAT_CART_STATE_BASE(out, cap, system, key) \
	snprintf((out), (cap), BBP_STATE_BASE_FMT(system), (key))
#define BBP_COVER_SYSTEM_FMT    BBP_COVERS_DIR "/%s"
#define BBP_SHELF_SYSTEM_FMT    BBP_SHELF_DIR "/%s"
#define BBP_SHELF_PACK_FMT      BBP_SHELF_SYSTEM_FMT "/spines.pk"
#define BBP_SPINE_LOGO_FMT      BBP_SHELF_SYSTEM_FMT "/%016llx%s"
#define BBP_BENCH_RESULT_FMT    BBP_BENCH_DIR "/%s"
#define BBP_RECORDING_FMT       BBP_RECORDINGS_DIR "/%s"
#define BBP_RECORDING_REL       "recordings/"
#define BBP_DSP_FIRMWARE_FILE   BBP_PARENT_DIR "/dspfirm.cdc"
#define BBP_LEGACY_CONFIG_FILE  APP_LEGACY_PSX3D_ROOT "/config.ini"
#define BBP_LEGACY_PLAYLOG_FILE APP_LEGACY_PSX3D_ROOT "/saves/playlog.ini"
#define BBP_LOGO_FMT             BBP_LOGOS_DIR "/%s%s"
#define BBP_UPDATE_STAGE_FILE    BBP_UPDATES_DIR "/BreadBox.cia.part"
#define BBP_UPDATE_RECEIPT_FILE  BBP_UPDATES_DIR "/updated.txt"
#define BBP_UPDATE_STATUS_FILE   BBP_UPDATES_DIR "/status.txt"
#define BBP_UPDATE_ACCEPTED_FILE BBP_UPDATES_DIR "/accepted.json"
#define BBP_UPDATE_BACKOFF_FILE  BBP_UPDATES_DIR "/failed.txt"
#define BBP_UPDATE_PHASE_FILE    BBP_UPDATES_DIR "/phase.txt"
#define BBP_DEV_UPDATE_FILE      BBP_DEV_DIR "/update.cia.part"
#define BBP_SHARE_CIA_FILE       BBP_ROOT "/" APP_NAME ".cia"
#define BBP_UNIFIED_SIDE_MARKER BBP_CONFIG_DIR "/touch-side-migrated-v2"
#define BBP_TOUCH_SIDE_MARKER    BBP_CONFIG_DIR "/touch-side-migrated-v1"
#define BBP_TOUCH_INTRO_MARKER   BBP_CONFIG_DIR "/touch-controls-seen-v2"
#define BBP_IMPORT_FINISHED_FILE BBP_IMPORT_DIR "/finished"
/* developer and probe files (their code sits behind dev flags or remote commands) */
#define BBP_RC5_PROBE_FILE       BBP_DEV_DIR "/rc5-recovery-probe"
#define BBP_SD_BENCH_FILE        BBP_DEV_DIR "/sd-throughput.tmp"
#define BBP_CDTIME_FILE          BBP_DEV_DIR "/cdtime.txt"
#define BBP_LEGACY_CDTIME_FILE   BBP_ROOT "/cdtime.txt"
#define BBP_BENCH_TXT_FILE       BBP_DEV_DIR "/bench.txt"
#define BBP_LEGACY_BENCH_TXT_FILE BBP_ROOT "/bench.txt"
#define BBP_BENCH_TSV_FILE       BBP_BENCH_DIR "/results.tsv"
#define BBP_BENCH_MD_FILE        BBP_BENCH_DIR "/results.md"
#define BBP_DEV_FILE(name)       BBP_DEV_DIR "/" name   /* a probe file with a fixed name */
#define BBP_NO_SDMC(path)        ((path) + 5)           /* the same place for the 3DS file service (drops "sdmc:") */
#define BBP_BENCH_PNG_FMT        BBP_BENCH_DIR "/%s-%02d.png"

/* ---- the 0.9.5 folders of one system, as literals ------------------------------------------------------------
 * For tables that must be constants (the GBA family import and the folder scan list the five folders a system's
 * files sit in). They describe the layout the 0.9.5 card has; they are what the move of an existing card reads. */
#define BBP_OLD_SAVES(sys)  BBP_SAVES_DIR "/" sys
#define BBP_OLD_STATES(sys) BBP_STATES_DIR "/" sys
#define BBP_OLD_GAMES(sys)  BBP_GAMES_DIR "/" sys
#define BBP_OLD_CHEATS(sys) BBP_CHEATS_DIR "/" sys
#define BBP_OLD_ROM_CACHE(sys) BBP_LEGACY_CACHE_DIR "/" sys
#define BBP_ROM_CACHE_SYSTEM(sys) BBP_CACHE_DIR "/" sys

/* ---- files of one game ------------------------------------------------------------------------------------- */
/* system: the system's id string (as in its descriptor); NULL = the PlayStation's loose folders, whose files are
 * named by the disc 1 file name straight inside saves/, states/, games/ and cheats/.
 * key: the save name (loose) or the game's identity key. */
typedef struct bbp_game {
	const char *system, *key;
	const char *save_dir;   /* explicit cartridge battery directory from a libretro launch */
	const char *history_key; /* adapters that already have the group's name, such as GBA */
#if BB_PROGRESS_PATHS
	const char *progress_dir; /* cartridge adapter has resolved and verified the folder */
	const char *save_name;    /* "<name>.sav" / "<name>.rtc" in each slot. NULL: the name recorded in progress_dir,
	                           * asked of the owner-state module (bbp_recorded_save_name); a folder recording none
	                           * has no save or clock path */
#endif
} bbp_game;
#if BB_PROGRESS_PATHS
/* The save name recorded in a game folder (owner-state module). False: it cannot be read, and no battery or clock
 * path is made. */
bool bbp_recorded_save_name(const char *progress_dir, char *out, size_t cap) __attribute__((weak));
/* The first slot is known empty only while its new folder is being made. */
bool bbp_first_folder_empty(const char *state_base, const char *battery) __attribute__((weak));
/* The save name a first Play's folder will record while the save worker still makes it (bb_first_folder.c). */
bool bbp_first_folder_save_name(const char *progress_dir, char *out, size_t cap) __attribute__((weak));
#endif

static inline bool bbp_empty_first_slot(const char *base, const char *battery)
{
#if BB_PROGRESS_PATHS
	return bbp_first_folder_empty && bbp_first_folder_empty(base, battery);
#else
	(void)base; (void)battery;
	return false;
#endif
}

typedef enum bbp_kind {
	BBP_BATTERY,        /* battery save, or memory card 1 */
	BBP_RTC,            /* the battery's clock file */
	BBP_IDENTITY,       /* ownership and receipt records beside the battery; arg = their suffix (".id", ".owner") */
	BBP_STATE_BASE,     /* the name postcard files are made from (no slot) */
	BBP_POSTCARD,       /* postcard n; arg = "", ".thm" or ".time" */
	BBP_CONTINUE,       /* the Continue point; arg as BBP_POSTCARD */
	BBP_GAME_SETTINGS,  /* loose layout: the game's own settings file */
	BBP_PROFILE,        /* one settings section of a game; arg = "settings" or "controls" */
	BBP_PROFILE_SYSTEM, /* the same section for the whole system (key unused) */
	BBP_CONFIG_GAME,    /* a game's settings file kept in the config folder by identity */
	BBP_CONFIG_SYSTEM,  /* the system's own file in the config folder */
	BBP_CHEATS,         /* the player's own cheats; loose layout: arg = ".cht", ".txt", ".on" or ".codes" */
	BBP_BACKUP_GROUP,   /* the folder of this game's backup ring (uses history_key when supplied) */
	BBP_RECORDING,      /* a dev recording's folder */
	BBP_PLAYLOG_MARK,   /* a game's play history marker (':' in the key becomes '_') */
	BBP_FOLDER_SAVES,   /* the folder this system's battery files sit in (loose: the shared one) */
	BBP_FOLDER_STATES,
	BBP_FOLDER_GAMES,
	BBP_FOLDER_CHEATS,
	BBP_FOLDER_CONFIG,
	BBP_ROM_CACHE,      /* an unzipped ROM; key = hash text, arg = its suffix */
	BBP_ROM_CACHE_DIR,  /* the folder of those */
	BBP_ID_CACHE,       /* cart fingerprint records; key = hash text, arg = their suffix */
	BBP_ID_CACHE_DIR,   /* the folder of those */
	BBP_CHEATS_ON,      /* per-slot cheat switches ("Slot N/Cheats on.ini") */
	BBP_SLOTS_FILE,     /* per-game slot names ("Slots.ini") */
	BBP_NOTEBOOK        /* per-game notes folder ("Notebook", created only on the first note) */
} bbp_kind;

/* Global families (drawings, settings): the new folder answers once its move has a receipt, until then the old files do.
 * ONE place decides; callers never write either folder name. bbp_families_start() (boot) reads the receipts. */
#define BBP_DRAWINGS_NEW_DIR BBP_ROOT "/Drawings"
#define BBP_SETTINGS_NEW_DIR BBP_ROOT "/Settings"
#define BBP_NATIVE_FAMILIES_DIR BBP_ROOT "/.native-families"
#if !defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS
#define bbp_settings_lock(take) ((void)0)
#endif
#if BB_PROGRESS_PATHS
const char *bbp_drawings_dir(void);       /* where drawing pages are read and written now */
const char *bbp_board_file(void);         /* the pin board file now */
const char *bbp_settings_dir(void);       /* Settings/ once moved, else config/ */
const char *bbp_config_file(void);        /* Settings/BreadBox.ini once moved, else config.ini */
const char *bbp_touch_side_marker(void);  /* one-time touch-side migration marker */
const char *bbp_touch_intro_marker(void); /* one-time touch-controls intro marker */
void bbp_families_use(bool drawings, bool settings); /* set by bb_families.c from the receipts */
void bbp_families_set_blocked(bool drawings, bool settings); /* true: unrecovered/populated dest, writes refused */
bool bbp_family_blocked(bool settings);
/* A writer of the family's files: false while the family is blocked, else its folder exists (mkdir) and it may write. */
bool bbp_family_ready(bool settings);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Both workers take this before choosing a settings path and hold it through publication. */
void bbp_settings_lock(bool take);
void bbp_families_start(void);            /* boot, before loading settings: recover and reconcile the Settings snapshot */
/* The first-start step's worker: plan and move the global families (Drawings, Settings). */
bool bbp_families_plan(unsigned *drawings_planned, unsigned *drawings_receipted,
                       unsigned *settings_planned, unsigned *settings_receipted);
unsigned bbp_families_move(void (*progress)(unsigned done, unsigned total, void *context), void *context);
#else
#define bbp_families_start() ((void)0)
#endif
#else
#define bbp_drawings_dir() BBP_DOODLES_DIR
#define bbp_board_file() BBP_BOARD_FILE
#define bbp_settings_dir() BBP_CONFIG_DIR
#define bbp_config_file() BBP_CONFIG_FILE
#define bbp_touch_side_marker() BBP_UNIFIED_SIDE_MARKER
#define bbp_touch_intro_marker() BBP_TOUCH_INTRO_MARKER
#define bbp_families_start() ((void)0)
#define bbp_family_blocked(settings) false
#define bbp_family_ready(settings) (mkdir((settings) ? BBP_CONFIG_DIR : BBP_DOODLES_DIR, 0777), true)
#endif

/* Prepare the new cache and log folders before the workers start (O(1) boot pass).
 * Per-file cover/shelf/cart cache migration finishes cooperatively after boot. */
typedef enum {
	BB_STORAGE_DONE = 0,   /* layout stamp present; migration complete */
	BB_STORAGE_PAUSED = 1, /* stopped early by should_stop; resume later */
	BB_STORAGE_ERROR = 2,  /* I/O error; stamp withheld so next boot retries */
} bb_storage_result;
/* True only when the root listing proves there was no library index to load. */
bool bbp_storage_prepare(void);
bool bbp_storage_migration_pending(void);
bb_storage_result bbp_storage_finish_background(bool (*should_stop)(void));

/* Writes the path into out like snprintf: returns its full length, a result >= cap was cut. */
int bbp_path(char *out, size_t cap, bbp_kind kind, const bbp_game *game, unsigned n, const char *arg);

/* On FAT this is the same directory as BBP_SAVES_DIR. The new game
 * directories and the original save families have distinct names. */
#define BB_PROGRESS_ROOT BBP_ROOT "/Saves"

/* The system folders under Saves that the new layout owns. Every adapter names its folder with one of these, and the
 * boot walks open only these (on FAT "Saves" is also the 0.9.5 "saves" folder, which holds the old files). A new
 * adapter adds its name here and to BBP_SYSTEM_FOLDERS. */
#define BBP_SYSTEM_FOLDER_GBA "Game Boy Advance"
#define BBP_SYSTEM_FOLDER_GB "Game Boy"
#define BBP_SYSTEM_FOLDER_NES "Nintendo Entertainment System"
#define BBP_SYSTEM_FOLDER_PS1 "PlayStation"
/* One string, each name ended by a NUL (no pointer table to relocate). */
#define BBP_SYSTEM_FOLDERS BBP_SYSTEM_FOLDER_GBA "\0" BBP_SYSTEM_FOLDER_GB "\0" BBP_SYSTEM_FOLDER_NES "\0" BBP_SYSTEM_FOLDER_PS1 "\0"

#if BB_PROGRESS_PATHS
#define BBP_SAVE_IMPORT_DIR BB_PROGRESS_ROOT "/Import"
#define BBP_PROGRESS_BACKUPS_DIR BB_PROGRESS_ROOT "/Backups"
#define BBP_REMOVED_SLOTS_NAME "Removed slots"
#define BBP_SLOT_MANIFEST_NAME "Slots.ini"
#define BBP_SLOT_JOURNAL ".bb-slot-install"
#define BBP_SLOT_MANAGED ".bb-slot-layout"
#define BBP_PS1_PRIVATE_CARDS "Private cards.id"
#define BBP_PS1_SLOT_CARD_FMT "Memory card %u.mcr"
#define BBP_NOTEBOOK_DIR "Notebook"   /* a game's notes: inside its folder, beside the Slot folders (not moved or touched by a slot) */
enum { BBP_FIRST_PLAYTHROUGH = 1, BBP_INITIAL_GENERATION = 1, BBP_PLAYTHROUGH_COUNT = 3 };
typedef struct bbp_playthrough {
	const bbp_game *game;
	unsigned number;
	uint32_t generation; /* immutable within the game, even when a slot number is reused */
} bbp_playthrough;
/* The caller supplies a verified owner and slot generation. An unmoved
 * game only has its original logical Slot 1 (generation zero). */
int bbp_playthrough_path(char *out, size_t cap, bbp_kind kind, const bbp_playthrough *slot,
	unsigned postcard, const char *suffix);
/* Save Slots: the one playthrough the path service answers for a game folder (bbp_path's battery, clock, postcards,
 * Continue, cheat switches and backup group). Any other folder answers Slot 1. Bind only a playthrough that
 * bb_slot_bind verified, on the menu thread, while no session holds that game (its lease): the previous session's
 * writes are then finished, so no file of one slot is ever written under another's name. NULL dir unbinds (also the
 * session's end, on the save thread: one writer at a time, as a launch drains that thread first). False: not
 * bound (an invalid slot, or no memory): the caller must not start a session that would write. */
bool bbp_bind_playthrough(const char *progress_dir, unsigned number, uint32_t generation);
/* The bound slot of progress_dir: false (and Slot 1, the first generation) when another or no folder is bound. */
bool bbp_bound_playthrough(const char *progress_dir, unsigned *number, uint32_t *generation);
/* A shared save session retains its resolved folder in the existing state
 * base buffer. Older sessions retain their loose filename prefix. */
bool bbp_new_state_base(const char *base);
bool bbp_scan_state_slots(const char *base, uint32_t *present, uint32_t *recovery);
void bbp_owner_hex(const uint8_t digest[32], char out[65]);


#endif

/* Format the numbered file inside a state base as resolved by the save service. */
int bbp_shared_state_path(char *out, size_t cap, const char *base, unsigned n, const char *suffix);

/* Writes the history locator with snprintf return semantics. A verified game
 * folder uses a stable identity within the new backup root. Legacy locators
 * are loose names relative to the history service's current root. */
int bbp_backup_key(char *out, size_t cap, const bbp_game *game);

/* Derive the clock path beside a resolved battery save, including adapter overrides. */
bool bbp_rtc_path(char *out, size_t cap, const char *battery);

/* Make the parent and then the system folder. Checked writes stop when the parent cannot be made. */
bool bbp_make_folders(bbp_kind folder, const bbp_game *game, bool stop_on_error);

#define BBP_LOOSE(name) (&(const bbp_game){ .key = (name) })
#define BBP_GAME(sys, identity) (&(const bbp_game){ .system = (sys), .key = (identity) })
#endif
