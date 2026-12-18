#ifndef GBA_SAVEID_H
#define GBA_SAVEID_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>
#define GBA_ID_LEN 24
#include "gba_system_id.h"
/* Historical full-CRC filename, also used for path-scoped shelf metadata. */
void gba_saveid_header(const unsigned char header[192], uint32_t crc, char id[GBA_ID_LEN]);
bool gba_saveid_resolve(const char *path, unsigned char header[192], uint32_t *crc,
                        uint32_t *size, char id[GBA_ID_LEN]);
struct gba_cart_id;
void gba_saveid_key(const struct gba_cart_id *, char id[GBA_ID_LEN]);
bool gba_saveid_path(const char *path, char id[GBA_ID_LEN]);
bool gba_saveid_settings_path(const char *path, char id[GBA_ID_LEN]);   /* NULL: active session only */
/* Verify an owner and claim its namespace before any writable entry point. */
/* The CRC-32 of the whole cartridge file being run or set up (the launch check read every byte); 0: not known. */
uint32_t gba_saveid_open_crc(void);
/* Settings may use an indexed cart before any progress owner exists. */
bool gba_saveid_settings_open(const char *path, char id[GBA_ID_LEN]);
bool gba_saveid_open(const char *path, char id[GBA_ID_LEN]);
bool gba_saveid_owner(const char *id, unsigned char *digest);
const unsigned char *gba_saveid_session_owner(const char *id);
bool gba_saveid_preview(const char *path, unsigned char header[192], uint32_t *crc, char id[GBA_ID_LEN]);
bool gba_saveid_lookup(const char *path, unsigned char header[192], uint32_t *crc,char id[GBA_ID_LEN]);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_progress_owner.h"
#include "bb_system.h"
/* Borrow the adapter's stack buffer for one serialized launch. */
void gba_saveid_route_scope(char *folder,size_t cap);
const char *gba_saveid_progress_folder(const char *key);
bool gba_saveid_settings_route(const char *path,char id[GBA_ID_LEN],char *folder,size_t cap);
int gba_saveid_earlier_saves(const char *path);
bbp_legacy_result gba_legacy_route_proof(const char *path,const struct gba_cart_id *,const char *id);
/* Only families other than the identity's own current-key files (0.9.4 names, forks, claims). */
bool gba_saveid_has_legacy(void);             /* bb_shell_ops.has_legacy */
void gba_saveid_plan_scope(bool open);        /* bb_shell_ops.plan_scope */
bool gba_saveid_plan_candidate(const char *path);
bool gba_saveid_resolve_batch(const char *path,struct gba_cart_id *cart_out);
bool gba_saveid_resolve_verified(const char *path,struct gba_cart_id *cart_out);
void gba_saveid_plan_stats(unsigned *sample_hits,unsigned *cache_hits,unsigned *full_fallbacks,unsigned *tie_fallbacks);
bool gba_saveid_read_rom_owner(const char *owner_file,char path_out[512],struct gba_cart_id *cart_out);
bool gba_saveid_plan_path(const char *path,bb_move_plan *out);   /* bb_shell_ops.plan_path */
int gba_saveid_move_path(const char *path);   /* bb_shell_ops.move_path */
bbp_legacy_result gba_legacy_foreign_proof(const char *path,const struct gba_cart_id *,const char *id);
bbp_legacy_result gba_legacy_family_proof(const char *path,const struct gba_cart_id *,const char *id,const struct gba_cart_id *previous);   /* this cartridge's own old name families, claims and forks */
bbp_route_result gba_saveid_progress_route(const char *path,const struct gba_cart_id *,char *folder,size_t cap,bool create);
#endif
/* Locate the legacy path-to-cartridge association for adoption and inventory. */
void gba_rom_owner_path(const char *path,char file[512]);
bool gba_rom_owner_new_path(const char *path,char file[512]);
/* The path-owner record (new layout, then released, read only): 1 found, 0 none or not yet written, -1 unknown. */
void gba_saveid_owner_memo(bool on);   /* a launch's route scope: its path-record reads share one answer */
int gba_saveid_path_owner(const char *path,char path_out[512],struct gba_cart_id *cart_out);   /* the new layout's record of a ROM path (new game folders): 1 found, 0 none, -1 unreadable (unknown), -2 damaged (a hint lost) */
bool gba_saveid_record_absent_cached(const char *file);   /* no copy of the record in the batch listing */
/* Adopt verified legacy families before granting write access. */
bool gba_saveid_migrate(const char *path, char id[GBA_ID_LEN]);
bool gba_saveid_fork(const struct gba_cart_id *, uint32_t inventory, uint32_t generation, char id[GBA_ID_LEN]);
/* A shelf settings page may edit a matching family or a new one with no owner record. */
bool gba_saveid_settings_key(const struct gba_cart_id *,char id[GBA_ID_LEN]);
bool gba_saveid_preferred(const struct gba_cart_id *, char id[GBA_ID_LEN]);
void gba_saveid_continue_key(const struct gba_cart_id *, char id[GBA_ID_LEN]);
bool gba_legacy_preferred(const char *id, char preferred[GBA_ID_LEN]);
int gba_legacy_versions(time_t current, time_t older);
bool gba_legacy_play_without_battery(void);
bool gba_legacy_complete(const char *id);
/* Confirm that the current, backup and temporary names are all absent in saves/gba. */
bool gba_legacy_save_copies_absent(const char *name);
/* Read-only: a 0.9.4 Continue point this cartridge may own (Home card only). */
bool gba_legacy_continue_peek(const char *path, uint32_t *saved, bool (*cancel)(void *), void *arg);
/* Every GBA launch can claim or adopt an old save: Home looks again. */
void gba_legacy_continue_forget(void);
bool gba_legacy_replace(const char *path, const char *id, const struct gba_cart_id *, const struct gba_cart_id *previous);
enum { GBA_LEGACY_FULL, GBA_LEGACY_SAMPLE, GBA_LEGACY_NAME, GBA_LEGACY_SETTINGS, GBA_LEGACY_NEW };
typedef char gba_legacy_names[GBA_LEGACY_NEW][256];
bool gba_legacy_find_names(const char *path,const struct gba_cart_id *,gba_legacy_names);
void gba_legacy_claim_source(char *out,const char *source);
void gba_legacy_claim_path(char path[512],const char *normalized);
typedef struct { char path[512], title[96], code[5]; } gba_legacy_game;
typedef struct {
 const char *code, *basename;
 bool settings;
} gba_peer_filter;
typedef struct {
 unsigned first[3], end[3], next;
 bool started;
} gba_peer_cursor;
static inline uint32_t gba_peer_path_key(const char *path)
{
 uint32_t hash=2166136261u;
 for(const unsigned char *p=(const void *)path;*p;p++)hash=(hash^*p)*16777619u;
 return hash;
}
bool gba_library_peers_ready(void);
int gba_library_peer(const char *path, const gba_peer_filter *, gba_peer_cursor *, gba_legacy_game *);
int gba_legacy_find_peer(const char *path, const gba_peer_filter *, gba_peer_cursor *, gba_legacy_game *);
/* A complete library snapshot returns 1 for an entry and 0 at EOF. */
int gba_legacy_library(const char *path, unsigned row, gba_legacy_game *game);
int gba_legacy_live_library(unsigned row, gba_legacy_game *game);
void gba_legacy_library_clear(void);
/* -1 defers, 0 starts empty, 1 uses the family. */
int gba_legacy_choose(const char *game, const char *other, bool damaged);
/* Loading card while other library cartridges are checked; false: closing. */
bool gba_legacy_progress(unsigned done, unsigned total);
void gba_saveid_finish_launch(void);
bool gba_legacy_copy_progress(unsigned done, unsigned total);
void gba_saveid_close(void);
void gba_saveid_session_move(void);   /* a flat game's move into its folder, after its session (bb_after_game_post_idle) */
/* Timestamp sidecar is bound to the state payload CRC, so a failed replacement
 * cannot display the previous state's time. Old states report unknown (0). */
bool gba_state_time_write(const char *path, uint32_t crc, uint32_t saved);
uint32_t gba_state_time(const char *path);

/* The launch's "Preparing" figure (gba_launch_progress.c): the cartridge check and every bookkeeping step on one
 * scale of GBA_STEP_DONE that never goes back; only the last step (the owner choice done) is 100%. Each call draws
 * and answers Close/HOME (false: stop the launch). Without begin (or after the last step) nothing is drawn. */
enum {
    GBA_STEP_EXTRACTED = 300,   /* a ZIP's cartridge extracted (0..300 while it is) */
    GBA_STEP_CHECKED = 400,     /* the cartridge's bytes verified (from 0 or 300) */
    GBA_STEP_OWNER = 450,       /* the owner record */
    GBA_STEP_RECEIPT = 470,     /* the "imported" receipt looked up */
    GBA_STEP_FOLDERS = 520,     /* 0.9.4's folders listed (peer checks run up to CLAIMS) */
    GBA_STEP_CLAIMS = 560,      /* which old families are this cartridge's */
    GBA_STEP_PLAN = 580,        /* the import plan on the card (the copy runs up to COPIED) */
    GBA_STEP_COPIED = 920,
    GBA_STEP_IMPORTED = 940,    /* the "imported" receipt */
    GBA_STEP_DONE = 1000,       /* the ROM owner written, the owner chosen: the core starts next */
};
void gba_launch_progress_begin(bool (*draw)(unsigned done, unsigned total));
void gba_launch_progress_end(void);
void gba_launch_progress_quiet(void);
void gba_launch_progress_asked(void);
bool gba_launch_progress_extract(unsigned done, unsigned total);
bool gba_launch_progress_check(unsigned done, unsigned total);
bool gba_launch_progress_peers(unsigned done, unsigned total);
bool gba_launch_progress_copy(unsigned done, unsigned total);
bool gba_launch_step(unsigned at);
#endif
