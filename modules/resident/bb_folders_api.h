/* Typed boundary between the app's storage services and boot-loaded folder code. */
#pragma once
#include "bb_slot_store.h"   /* bb_slot_manifest (Save Slots exports) */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#ifdef __arm__
#include <3ds.h>
#endif
#include "bb_folders_shared.h"
#include "bb_move_internal.h"
#include "bb_owner_readers.h"
#include "bb_registry.h"
#include "bb_slots.h"
#include "gba_cart.h"
#include "gba_save_scan.h"
#include "gba_saveid.h"
#include "gba_saveid_record.h"
#ifdef BB_FOLDERS_NES
#include "nes_progress.h"
#endif
#ifdef BB_FOLDERS_GB
#include "gb_cart.h"
#endif
#include "postcard_files.h"
#include "app_log.h"
#include "bb_index.h"
#include "bb_save.h"
#include "bb_after_game.h"
#include "bb_setup.h"
#include "bb_writers.h"
#include "ui_fit.h"
/* The launch cards' app services (declared here so the import table needs neither ui.h nor devtools.h). */
int ui_confirm_pick_n(const char *title, const char *message, const char *const *answers, int n, int lit);
bool ui_confirm_notice(const char *title, const char *message, const char *action, const char *back, bool show_game);
bool ui_confirm_choice(const char *title, const char *message, const char *action, const char *back, bool show_game);
bool ui_confirm_destructive(const char *title, const char *message, const char *action, const char *back, bool show_game);
bool dev_remote_game(void);
void dev_game_refused(const char *why);
#if BB_PS1_FOLDERS
#include "boxart.h"
#include "ps1_move.h"
#include "ps1_progress_paths.h"
#include "ps1_launch_route.h"
#include "app_config.h"
#include "memory_cards.h"
#include "saveid.h"
#include "safefile.h"
void ui_confirm_ok(const char *title, const char *message, bool show_game);
void dev_game_ended(bool ok);
#endif

typedef struct {
    int *(*error)(void);
    const bb_system_t *const *systems;
    const unsigned *system_count;
    const char (*special_state_names)[9];
#if BB_PS1_FOLDERS
    bool *saveid_provisional_ref, *saveid_unreadable_ref;   /* saveid.c's launch state (variables, so by address) */
#endif
#define BB_FOLDER_IMPORT(name) __typeof__(name) *name;
#include "bb_folders_imports.inc"
#undef BB_FOLDER_IMPORT
} bb_folder_imports;

typedef struct bb_folder_exports {
    bool (*bind)(const bb_folder_imports *io);
#define BB_FOLDER_VALUE(ret, name, params, args) ret (*name) params;
#define BB_FOLDER_VOID BB_FOLDER_VALUE
#include "bb_folders_exports.inc"
#undef BB_FOLDER_VOID
#undef BB_FOLDER_VALUE
} bb_folder_exports;
