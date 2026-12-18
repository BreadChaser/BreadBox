// Box art (covers.c)
#pragma once
#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>

// covers.c - box art
void covers_init(void);
bool covers_exit(void);   // false: a worker did not stop (it still runs when main returns)
bool covers_network_exit(u64 timeout);   // after a self-update's commit; false: a worker did not stop
// The cover's texture, or NULL while it loads. *sub is the part of it that
// holds the picture (its own aspect), in citro2d's flipped convention.
C3D_Tex *covers_get(int game, Tex3DS_SubTexture *sub);
C3D_Tex *covers_small(int game, Tex3DS_SubTexture *sub);
bool covers_release_name(int game, char *out, size_t cap);   // menu thread: the covers' name for it (false: none)
/* A ready game logo for a shelf spine, with the bake's contrast metadata.
 * Get also refreshes its priority. An untracked release may be offered by path. */
bool covers_spine_get(int game, unsigned layout, unsigned frame, unsigned rank,
                      C3D_Tex **tex, Tex3DS_SubTexture *sub, u8 *brightness, u8 *publisher, bool *lowres);
void covers_spine_offer(int game, const char *path, unsigned layout, unsigned frame, unsigned rank);
/* A covered shelf return: what the card can still bring for this spine's game logo. 0 nothing (none on the card, or
 * only a download could bring it: never waited for), 1 being read or uploaded (or not asked for yet), 2 its logo is
 * uploaded, 3 a lower-resolution logo is uploaded (the sharper one would need the network). */
int covers_spine_due(int game, unsigned layout);
/* Menu thread: 1 this game's spine logo is on the card (listed once a boot, kept up to date), 0 it is not (a covered
 * return never waits for it), -1 not known yet (the listing is not finished or the covers are busy: it waits). */
int covers_spine_on_card(int game);
/* Menu thread: the kept shelf's colours for this cover name (the shelf left for the last game, or its file read back). */
bool covers_spine_kept_color(const char *key, uint32_t *color, uint32_t *accent, bool *nocover);
/* Menu thread: a covered shelf return waits for its spines; while on, the cover lanes serve those only. */
void covers_priming(bool on);
bool covers_return_waits(void);         // a covered return waits (the lanes serve its spines only)
void covers_return_offered(void);      // a waiting return's spines, mark and colours are all asked for
void covers_spine_note_shelf(void);    // the open shelf, settled, left for Home: its file is written for a later Home Continue
bool covers_small_settled(int game);   // menu thread: a spine's small cover is loaded or known absent (a waiting return reads that one)
/* Menu thread: a covered return to this system's shelf begins: its settled-shelf file is read back first. */
struct bb_system;
void covers_spine_return(const struct bb_system *sys);
void covers_preload(int game);   // a neighbour of the selection: its full cover is read from the card now, so taking it out is instant; never downloaded
int covers_shelf_preload_reach(void);  // Room shelf neighbor cover preload reach (+/-d around selection)
int covers_list_preload_reach(void);   // List-view neighbor cover preload reach (+/-d around selection, 0 = off)

bool covers_full(int game);           // its full-size cover is shown (or none is coming)
bool covers_takeout_ready(int game);  // a generated front is also ready to take out
#include "cover_progress.h"
/* A menu-frame copy. False leaves the caller's previous snapshot intact. */
bool covers_transfers(bb_art_transfer out[BB_COVER_TRANSFERS]);
typedef enum { BB_COVER_READY, BB_COVER_QUEUED, BB_COVER_GETTING, BB_COVER_OFFLINE, BB_COVER_NO_MATCH } bb_cover_status;
/* Percent -1 means a size is unavailable. Ahead counts eligible cover slots
 * in front of this one in the foreground queue, excluding active transfers. */
bool covers_selected_status(int game,bb_cover_status *status,int *percent,unsigned *ahead);
void covers_collection_start(void);   /* offer the settled library to the cover worker */
bool covers_collection_progress(bb_cover_totals *out);
/* Logo jobs still on the shelf's request list. A library-wide cover fill is separate. */
bool covers_spine_progress(bb_cover_totals *out);
void covers_reset(void);
// UI-thread transaction: drain workers before mutating library entries.
bool covers_library_begin(void);
void covers_library_end(void);
void covers_library_end_launch(void);   /* game launch only: ends a hold, the covers stay paused */
void covers_focus(int game);
#define COVER_HINT_MAX_ASK 512   /* the most games a shelf names */
bool covers_hint_stale(unsigned key);   // the wish list must be sent again (the shelf calls this each frame with a key of what orders it)
/* 0: nothing is coming for this game's cover (it is on the card, none exists, or the network is not answering); else
 * 1 + the dots to fill now: the box shows its cover is on its way (cover_wait.h). Cheap; only asked while a box
 * without its cover is in the hands. */
int covers_arriving(int game);
/* The one "no internet" note: frames still to show it (it starts once, the first time the network is not there at
 * all, and never again that session); 0 when nothing is to be shown. Call once per drawn frame. */
int covers_offline_frames(void);
void covers_hint(const int *games, int n, unsigned key);   // key: what covers_hint_stale was asked with   // the games the shelf will want, nearest the selection first: fetched in the background
void covers_pump(void);
void covers_stats_reset(void);   // developer diagnostics
extern bool covers_slow;
extern unsigned covers_sd_ms;
bool covers_busy(void);
bool covers_home_frame(void);   // a menu frame: HOME held back during cover downloads (true: it went HOME)
bool covers_stop(void);
bool covers_library_try_begin(void);   // covers_library_begin that never waits: false until the worker is idle
/* Failure retains every resource still reachable by background work. */
#define COVERS_STOP_DEADLINE_MS 65000
bool covers_stop_wait(void);
void covers_launch_prepared(void); /* PS1 adapter marks its pinned entry call as already drained */
bool covers_wait_home(void); /* retain a rejected HOME press for the menu */
bool covers_stop_wait_apt(void); /* forced suspend/sleep, no recursive aptMainLoop */
bool covers_stop_wait_exit(void); /* bounded even if a cover lane never settles */
const char *covers_stop_pending(void); /* NULL: paused and drained; otherwise the busy operation */
void covers_resume(void);

void covers_release_gpu(void);
bool covers_spine_trim(size_t want);   // a drawing needs linear memory: spine logos go (already painted), all or nothing; 0: the drawing let it go
bool covers_spine_held(void);   // a drawing holds memory the logos gave: a painted spine does not ask for its logo again
bool covers_kept_shelf_release(void);  // optional retained linear block during a launch
bool covers_spine_kept_for(const struct bb_system *sys);   // a return to sys's shelf has the shelf kept at its launch
void covers_kept_shelf_seat(void);   // a game start, once the menu's linear memory is released: the shelf kept for the return gets its linear block, at the low end
bool covers_cached_art_ready(void);
int covers_small_known(int game);
unsigned covers_thumbs_made(void);   /* counts small covers made (downloads, fills): "no cover" may be stale */   /* 1: it has a small cover, 0: none, -1: not known yet (not read) */
void covers_release_logos(void);   /* game launch only: decoded system logos, read again later */
