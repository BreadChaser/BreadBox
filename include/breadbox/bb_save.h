/* Shell persistence, one active session. All entry points run on the core thread;
 * only immutable snapshots reach the asynchronous file writer. GPL-2.0-or-later. */
#ifndef BB_SAVE_H
#define BB_SAVE_H
#include "audio_boost.h"
#include "bb_progress_build.h"
#include "bb_system.h"
#include "bb_slots.h"
#include "bb_after_game.h"   /* the retry of a failed final write queues a move that waited for it */
#include <stdint.h>
#include <time.h>
typedef struct bb_save_damage {
 bool clock;      /* the real-time clock file, not the game save */
 bool backup;     /* a backup of the game save is in Backups ... */
 time_t when;     /* ... written then */
 bool foreign;    /* its size is one another emulator writes for this cartridge: "Use it" may be offered */
#if BB_PROGRESS_PATHS
 bool unproven;   /* the backup's folder has no seal naming it: only the player may choose it, never a remote */
#endif
} bb_save_damage;
enum { BB_DAMAGE_BACK, BB_DAMAGE_RESTORE, BB_DAMAGE_EMPTY, BB_DAMAGE_USE };
/* The damage a remote load is asked about: a backup no seal names is the player's alone, never a remote's. */
static inline bb_save_damage bb_save_damage_for_remote(bb_save_damage d)
{
#if BB_PROGRESS_PATHS
 if(d.unproven)d.backup=false;
#endif
 return d;
}
typedef struct {
 const bb_system_t *system;
 const char *key, *battery_path, *state_base;
 const char *history_key; /* optional legacy namespace; default <system>-<key> */
 const unsigned char *verified_owner; /* BB_STATE_OWNER_BYTES, accepted by the system during launch */
 uint32_t identity, content_bytes;
 int writer_core;
 void (*notice)(const char *);
 void (*restored)(void); /* forget queued audio, on successful load only */
 /* Optional, menus/pause only: the game's last picture as RGB565 rows, at most
  * BB_THUMB_MAX_W x BB_THUMB_MAX_H. Saved beside each state as its postcard. */
 bool (*picture)(uint16_t *rgb565,unsigned *w,unsigned *h);
 /* ...and the memory the service writes pictures from: BB_THUMB_BYTES, owned by
  * the caller (linear memory on the console, never the game's heap). NULL: none. */
 void *picture_buffer;
 uint32_t (*played)(void); /* optional: seconds played so far, for the postcard */
} bb_save_config;
/* The running system's question for a battery (clock) file that is damaged and has no good
 * copy, set by its adapter around a game (NULL: begin fails, as before). It asks the player
 * once: BB_DAMAGE_RESTORE (only when backup), _EMPTY, _USE (only when foreign: the original goes
 * into Backups first, then the file is padded to the core's size), or _BACK (begin fails, error "").
 * The damaged file is set aside as .bad first, never deleted. Outside the per-frame code. */
void bb_save_on_damage(int (*ask)(const bb_save_damage *));
#define BB_THUMB_MAX_W 256
#define BB_THUMB_MAX_H 240
#define BB_THUMB_BYTES (32+BB_THUMB_MAX_W*BB_THUMB_MAX_H*2)
/* Exact identity of the state copy shown on a postcard (bb_save_slot_info), carried from
 * preview and confirmation into Load, Replace and Toss so actions never hit a swapped copy. */
enum { BB_SLOT_TOKEN_NONE = 0, BB_SLOT_TOKEN_EMPTY = 1, BB_SLOT_TOKEN_VALID = 2, BB_SLOT_TOKEN_RAW = 3 };
typedef struct {
 uint8_t kind;         /* BB_SLOT_TOKEN_* */
 uint8_t source;       /* safe_source_t (current, backup, temp) */
 uint8_t present;      /* candidate bitmask observed */
 uint32_t crc;         /* header payload CRC-32 (VALID; verified on action/refresh) or raw file CRC-32 (RAW) */
 uint32_t version;     /* state_header.version (VALID) */
 uint32_t bytes;       /* state_header.bytes (VALID) or file size (RAW) */
} bb_slot_token;
/* One slot as the slot browser shows it, read once when it opens. */
typedef struct bb_slot_info {
 bool used;            /* a state (or its backup) exists, or the SD card could not say */
 uint32_t saved;       /* unix time, 0 = unknown */
 uint32_t played;      /* seconds of play time when it was saved, 0 = unknown */
 unsigned w,h;         /* picture size, 0 = none */
 bb_slot_token token;  /* identity of the copy shown (NONE if unreadable/unverifiable) */
} bb_slot_info;
/* BreadBox: the last session's state base (room_walls.c), kept after it ended; "" none. */
const char *bb_save_last_base(void);
/* The running game's picture now (pause menus), false = none. */
bool bb_save_picture(uint16_t *px,unsigned *w,unsigned *h);
/* px (BB_THUMB_MAX_W*BB_THUMB_MAX_H, may be NULL) receives the picture. */
bool bb_save_slot_info(unsigned slot,bb_slot_info *info,uint16_t *px);
bool bb_save_slot_info_verified(unsigned slot,bb_slot_info *info,uint16_t *px);
bool bb_slot_token_equal(const bb_slot_token *,const bb_slot_token *);
/* The slot goes to the backups (history) first; false keeps it. */
bool bb_save_delete(unsigned slot);
bool bb_save_delete_expected(unsigned slot,const bb_slot_token *expected,bool *stale);
bool bb_save_deleted(bool restore);
bool bb_save_undo_card(unsigned slot,uint32_t crc,uint32_t saved);
/* Worker read of the last durable snapshot; never joins the save writer. */
bool bb_save_continue_read(const bb_system_t *,const bb_content_id *,uint32_t *saved,bool (*cancel)(void *),void *arg);
/* Folder builds: a system's own Continue read (PlayStation) reports the slot it read and 0x80 | the occupied slots. */
void bb_continue_slot_note(unsigned slot,unsigned used);
/* Read only the metadata for a preview. Loading still verifies the payload. */
bool bb_save_continue_peek(const bb_system_t *,const bb_content_id *,const unsigned char *owner,
 uint32_t content_bytes,uint32_t *saved,bool (*cancel)(void *),void *arg);
#if BB_PROGRESS_PATHS
/* progress_dir has already been verified against the full owner record. */
bool bb_save_continue_read_at(const bb_system_t *,const bb_content_id *,const char *progress_dir,
 uint32_t *saved,bool (*cancel)(void *),void *arg);
bool bb_save_continue_peek_at(const bb_system_t *,const bb_content_id *,const char *progress_dir,
 const unsigned char *owner,uint32_t content_bytes,uint32_t *saved,bool (*cancel)(void *),void *arg);
#endif
bool bb_save_continue(const bb_system_t *,const bb_content_id *,uint32_t *saved);
/* Loads the battery and clock. Only "no such file" starts them empty; a damaged one asks
 * (bb_save_on_damage); one the SD card cannot read (or no memory) fails with an error. */
bool bb_save_begin(const bb_save_config *,char *error,size_t cap);
void bb_save_invalidate(void);
bool bb_save_runnable(void); /* false after partial restore: stop core, no further frames/writes */
/* A system refusing a state load before changing anything calls bb_save_refuse(why,brief) and returns BB_STATE_OTHER:
 * the load's notice says why (static strings; brief, or NULL, is the one-line form shown on the game screen outside
 * the pause). A Continue refused at launch, before the run loop's first bb_save_runnable(), also stops the launch:
 * bb_save_stopped() is true, the session neither runs nor writes, and the system reports why when its run ends.
 * Refused during play, a load only says why. bb_save_refusal(): the last load's reason (NULL: none). */
void bb_save_refuse(const char *why,const char *brief);
const char *bb_save_refusal(void);
const char *bb_save_refusal_brief(void);   /* its one-line form (NULL: none) */
bool bb_save_stopped(void);   /* this live session was stopped at launch */
bool bb_save_take_stopped(void);   /* after the run: was the session stopped? (clears it; the run adapter says why) */
/* An initial load failure stops the boot session before it can commit progress.
 * An optional reporter receives the file slot and can read bb_save_refusal(). */
void bb_save_initial_state_policy(bool refuse,void (*report)(unsigned));
/* Optional (one system defines it): asked before a load flushes or touches anything; a reason refuses the state as
 * bb_save_refuse does. */
const char *bb_state_refusal(const bb_system_t *system,const void *core,size_t n,const char **brief);
/* Release a preflight whose load was abandoned before state_load. */
void bb_state_refusal_cancel(const bb_system_t *system);
#ifdef BB_STATE_PREFLIGHT
/* The shared retro runner may also check its own active session before loading. */
const char *bb_state_session_refusal(const bb_system_t *system,const void *core,size_t n,const char **brief);
#endif
bool bb_save_queue(void);
bool bb_save_flush(void);
/* The pause's flush and Continue point (bb_save_flush() && bb_save_pause_take()) without a frozen screen: begin queues the
 * battery at once and says whether the writer is busy (a write under way or one waiting, as on a
 * slow SD card); finish runs frame(ud) once
 * per frame while it is (the caller draws, pumps APT and drops input; false = the app is closing or lost the GPU: the
 * flush then ends synchronously, *left is set and no pause point is taken; *left already true on entry = the card never
 * opened: drain only, the same way), drains the writer with bb_save_flush's result and
 * notice, and takes the pause's Continue point only after a successful drain. Idle writer: finish(NULL, ...) at once. */
bool bb_save_pause_flush_begin(void);
bool bb_save_pause_flush_finish(bool (*frame)(void *),void *ud,bool *left);
/* battery_pin.c: an older game runs over the save on the card (a postcard made before it moved on, a rewind session);
 * the first write that changes the file afterwards pins the file in Backups first, no pin no write. bb_save.c reaches it
 * through calls of the same signature as the ones they replace (declared there, with plain weak defaults). */
/* A rewind session starts (before the first step loads an older game). */
bool bb_save_rewinding(void) __attribute__((weak));   /* false: the step must not happen (the save did not reach the card) */
/* Both cartridge loops poll once between frames. Also services periodic Continue. */
bool bb_save_failed(void);
#ifdef SAVE_WRITER_TEST
bool bb_save_timer_tick(uint64_t now,bool quiet);
#endif
/* Game Boy builds (BB_PICTURE_LOSS_KEEP): a state saved without its picture says so with this line (bb_save.c, in the
 * layout's gaps so a Game Boy build keeps the shipping string pool). */
extern const char bb_notice_no_picture[];
#define BB_NOTICE_NO_PICTURE bb_notice_no_picture
void bb_save_picture_loss_next(void);   /* the next bb_save_begin reports a lost picture and keeps the older picture file */
void bb_save_notice(const char *text); /* current game's Pause and play displays */
bool bb_save_state(unsigned slot,bool save);
bool bb_save_state_expected(unsigned slot,bool save,const bb_slot_token *expected,bool *stale,bool *undo_saved);
bool bb_save_exists(unsigned slot);
bool bb_save_continue_present(unsigned slot);
bool bb_save_absent(unsigned slot);   /* true only when the file is known to be missing (ENOENT) */
uint32_t bb_save_slots_present(void);   /* bit N: <base>.stateN exists (one pass over the folder) */
uint32_t bb_save_time(const char *path,const char *magic);
bool bb_save_time_write(const char *path,uint32_t crc,uint32_t saved);
bool bb_save_end(bool make_continue);
/* Capture at game end. Deferred Continue publishes only after bb_save_end confirms the battery. */
bool bb_save_state_end(unsigned slot,bool defer);
/* Every kind of job the later thread runs, and whether it writes the player's progress (1): saves, the Continue
 * point, postcards and the settings that name them. A job the player waits on (bb_later_read_first: the hands after a
 * game) goes ahead of every queued job that does not (0), never ahead of one that does. Each enqueue names its kind,
 * so a new job needs a line here (tests/save_service/later_first.c walks this table). */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#define BB_LATER_FOLDER_KIND(X) X(BB_JOB_FOLDER, 1)   /* new generation before launch */
#else
#define BB_LATER_FOLDER_KIND(X)
#endif
#define BB_LATER_KINDS(X) \
 X(BB_JOB_STATE, 1)           /* a game's end state: the Continue point, the battery (bb_save_state_end) */ \
 X(BB_JOB_SESSION_END, 1)     /* the session's end and its final-file retry */ \
 X(BB_JOB_PAUSE, 1)           /* a pause's Continue point */ \
 X(BB_JOB_POSTCARD, 1)        /* a numbered postcard written */ \
 X(BB_JOB_POSTCARD_DELETE, 1) /* a postcard tossed */ \
 X(BB_JOB_PS1_AUTO, 1)        /* a PlayStation auto state */ \
 X(BB_JOB_PS1_DELETE, 1)      /* a PlayStation state deleted */ \
 X(BB_JOB_SETTINGS, 1)        /* config.ini */ \
 X(BB_JOB_LAST_PICTURE, 0)    /* the TV's last picture */ \
 X(BB_JOB_PLAYLOG, 0)         /* the play log */ \
 X(BB_JOB_ROOM_BOARD, 0)      /* the Room's board after a game */ \
 X(BB_JOB_ROOM_READ, 0)       /* the Room's board and poster files read */ \
 X(BB_JOB_CART_HINT, 0)       /* a GBA cartridge hint (bb_after_game) */ \
 X(BB_JOB_GAME_MOVE, 0)       /* a game moving into its folder after its session (Home's Continue and the slot lookups wait for it) */ \
 X(BB_JOB_MUSIC, 0)           /* the menu music read */ \
 X(BB_JOB_PAGE_BACK, 0)       /* a page turn's back picture read */ \
 X(BB_JOB_HANDS, 0)           /* the hands' files and arithmetic (bb_later_read_first / bb_later_do_first) */ \
 X(BB_JOB_COVER_CACHE, 0)     /* cover lookup metadata at shell exit */ \
 BB_LATER_FOLDER_KIND(X)
#define BB_LATER_KIND_ENUM(kind, progress) kind,
typedef enum { BB_LATER_KINDS(BB_LATER_KIND_ENUM) BB_JOB_KINDS } bb_later_kind;
extern const unsigned char bb_later_progress[BB_JOB_KINDS];   /* by kind: 1 writes the player's progress */
/* Files written after the menu is back, in order, by one thread (bb_save_state_end,
 * the TV's last picture); bb_save_settle waits until they are all on the SD card. */
void bb_later(bb_later_kind kind,void (*fn)(void *),void *arg);
/* During close, neither an unavailable worker nor a full queue may run work on the caller. */
bool bb_later_try(bb_later_kind kind,void (*fn)(void *),void *arg);
bool bb_later_idle(void);   /* nothing queued or running on that thread */
unsigned bb_home_continue_key(void);   /* home_gate.c: which game Home's Continue is for */
void bb_later_continue_changed(void);   /* a Continue point was published off the queue (the PSX3D import): Home asks again */
unsigned bb_later_epoch(void);   /* advances whenever a job that changes the Continue point is queued (every system, retry included) */
bool bb_later_settings_idle(void);   /* no settings write queued or running there */
bool bb_later_continue_idle(void);   /* no such job queued or running: Home may read the point */
bool bb_save_settle_timeout(uint64_t timeout); /* false retains worker and its file ownership */
/* Nothing but first-play folder jobs is queued or running (bb_first_folder.h), also while the worker thread is still
 * ending after the last one: the game starting now queued them, and its session may begin behind them. */
bool bb_later_first_folders_only(void) __attribute__((weak));   /* host suites without the queue: absent */
void bb_save_settle(void);
/* Nonblocking menu check before the import worker takes save/history ownership. */
bool bb_save_background_idle(void);
bool bb_save_session_settled(void);   /* no game is writing its final saves and none failed (the later thread itself may be busy) */
/* Shared install/relaunch gate: save writer or background import owns files. */
bool bb_save_writers_busy(void);
void bb_later_place(int core,int prio);   /* the later thread's core and priority (main.c, at start) */
/* A whole file read by that thread into buf (size bytes; buf NULL: the thread finds the size
 * and memalign()s it, the caller frees it); state goes QUEUED, READING, then DONE or FAILED.
 * wait: done now (a read not started yet is done here); cancel: before buf goes. */
enum { BB_LATER_IDLE, BB_LATER_QUEUED, BB_LATER_READING, BB_LATER_DONE, BB_LATER_FAILED };
typedef struct bb_later_file { const char *path; void *buf; size_t size; int state;
 void (*after)(struct bb_later_file *); /* optional, on that thread after a good read (a cache flush) */ } bb_later_file;
void bb_later_read(bb_later_kind kind,bb_later_file *r);
int bb_later_state(bb_later_file *r);
bool bb_later_wait(bb_later_file *r);
void bb_later_cancel(bb_later_file *r);
/* Work for that thread: fn(arg) there; finish: done now (run here if it has not started) */
typedef struct { void (*fn)(void *); void *arg; int state; } bb_later_task;
void bb_later_do(bb_later_kind kind,bb_later_task *t);
/* The hands' file and its arithmetic after a game (BB_JOB_HANDS): behind every progress write and every earlier
 * hands job, ahead of everything else queued (BB_LATER_KINDS) */
void bb_later_read_first(bb_later_file *r);
void bb_later_do_first(bb_later_task *t);
bool bb_later_done(bb_later_task *t);
void bb_later_finish(bb_later_task *t);
/* Main thread captures a numbered postcard. The worker preserves and writes it,
 * then publishes its result through task. Keep the request alive until done.
 * A false start leaves the caller free to use bb_save_state synchronously. */
typedef struct {
 bb_later_task task;
 void *snapshot;
 bb_slot_info info;
 bb_slot_token expected;
 unsigned slot;
 bool saved, check_expected, stale;
#ifdef BB_PICTURE_LOSS_KEEP
 bool picture_lost;
#endif
} bb_numbered_save;
bool bb_save_numbered_start(bb_numbered_save *job,unsigned slot,uint16_t *preview);
bool bb_save_numbered_start_expected(bb_numbered_save *job,unsigned slot,uint16_t *preview,const bb_slot_token *expected,bool *stale);
/* Main thread starts a numbered postcard delete on the save worker. The worker
 * archives and removes it, then publishes its outcome through task. Keep alive until done.
 * A false start leaves the caller free to use bb_save_delete_expected synchronously. */
typedef struct {
 bb_later_task task;
 bb_slot_token expected;
 unsigned slot;
 bool deleted, check_expected, stale, missing, failed;
} bb_numbered_delete;
bool bb_save_delete_start_expected(bb_numbered_delete *job,unsigned slot,const bb_slot_token *expected,bool *stale);
/* That state file is still being written (its time in *saved): it is there for the menus. */
bool bb_save_writing(const char *path,uint32_t *saved);
/* The last game's final battery write failed (sticky; its snapshot kept): retry it (menu thread),
 * or let it go (the player chose to). bb_save_begin refuses while it is pending. */
bool bb_save_final_failed(void);
/* Main thread only: reclaim completed emergency snapshots. */
void bb_save_collect(void);
bool bb_save_final_retry(void);
bool bb_save_final_retry_async(void);
/* No retained bytes: acknowledge separately, preserving retryable failures. */
bool bb_save_final_uncaptured(void);
void bb_save_final_acknowledge(void);
void bb_save_final_discard(void);
/* A suspended app can resume with its retained saves. At process termination
 * one final retry is attempted without presenting a question. */
enum { BB_SAVE_RETRY, BB_SAVE_LATER, BB_SAVE_LOSE, BB_SAVE_ACK, BB_SAVE_BACK };
typedef enum { BB_SAVE_READY, BB_SAVE_SUSPENDED, BB_SAVE_TERMINATING } bb_save_lifecycle;
bb_save_lifecycle bb_save_resolve(bool settle,bb_save_lifecycle (*lifecycle)(void),
 int (*ask)(void *),void *ctx,bool (*retry)(void));
/* Give queued saves time to finish before HOME / sleep (the shell's APT hook). */
void bb_save_barrier(void);
void bb_save_apt_init(void);
/* No GPU/audio calls: safe after relinquishing GSP, before arena release. */
void bb_save_suspend_event(bool home,bool sleep);
bool bb_save_checkpoint(bool make_continue);
/* The Continue point of a pause, so a crash, a flat battery or a stalled game after a pause loses nothing:
 * take: made now on the core thread from the paused game (no SD access: the card opens at once); put: its
 * files written by the later thread (after the card's first frame), the session going on, failures kept
 * for the retry like the end's. While the game stays paused the end and HOME/sleep make no second one;
 * over: it runs again (resume, reset; a load says so itself). */
bool bb_save_pause_take(void);
typedef enum { BB_PAUSE_POINT_NONE, BB_PAUSE_POINT_PENDING, BB_PAUSE_POINT_SAVED, BB_PAUSE_POINT_FAILED } bb_pause_point;
bb_pause_point bb_save_pause_outcome(void);
void bb_save_pause_put(void);
void bb_save_pause_over(void);
/* The Continue question is unanswered, or the player went back from it: HOME, sleep, Close, power-off
 * and the end make no Continue point (the boot state never replaces the player's). */
extern bool bb_save_continue_held;   /* also used by the PlayStation Continue writers */
extern const char bb_save_continue_failed[];
void bb_save_continue_hold(bool hold);
void bb_save_continue_answered(void);
/* Start over: the old Continue point and its backup go to the backups; false: they stay (and the hold). */
bool bb_save_continue_aside(void);
/* Save Slots (folders builds): a late Retry or a discard of the final save ends the game's session too (bb_save.c). */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
void bbp_session_saves_done(void) __attribute__((weak));
void bbp_session_drained(void) __attribute__((weak));
#define BB_SLOTS_DRAINED() do { if (bbp_session_drained) bbp_session_drained(); } while (0)
#define BB_SLOTS_SESSION_RELEASE() do { if (bbp_session_saves_done) bbp_session_saves_done(); } while (0)
#else
#define BB_SLOTS_DRAINED() ((void)0)
#define BB_SLOTS_SESSION_RELEASE() ((void)0)
#endif
#if defined(BB_EXPERIMENTAL_NDS) && BB_EXPERIMENTAL_NDS
#define BB_SAVE_MAX_RAM (8*1024*1024)
bool bb_save_resize_battery(void);
#else
#define BB_SAVE_MAX_RAM (1024*1024)
#endif
#endif
