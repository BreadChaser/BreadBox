/* Private to the cover cache: app/ui/covers.c (the UI side, the API and the shared
 * state) and app/services/covers_fetch.c (the worker thread, the network, the cache files). */
#ifndef BB_COVERS_INTERNAL_H
#define BB_COVERS_INTERNAL_H
#include "bb_dns.h"
#include "fs_path.h"
#include "bb_update.h"
#include "room.h"
#include "breadbox_import.h"
#include "ht_trace.h"
#include <ctype.h>
#include <stdatomic.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>
#include <strings.h>
#include <curl/curl.h>
#include "covers_png.h"
#include "box_faces.h"
#include "covers_pack.h"
#include "boxart.h"
#include "safefile.h"
#include "app_paths.h"
#include "app_log.h"
#include "platform_video.h"
#include "dev_switches.h"
#include "library.h"
#include "covers.h"
#include "app_main.h"
#include "devtools.h"
#include "bb_datapack.h"
#include "bb_registry.h"
#include "bb_index.h"
#include "covers_match.h"
#include "mem_limits.h"
#include "spine_logo.h"

// A claim copies its inputs while holding covers_list_lock. Only the private copy survives the claim.
typedef struct cover_record {
	game_t game;
	const bb_system_t *system;   // immutable descriptor, NULL for the legacy library
	char title[PATH_LEN], key[PATH_LEN], path[PATH_LEN], group[PATH_LEN];
} cover_record;
const game_t *cover_game(int id, cover_record *record);

#define COVER_STATE BBP_COVERS_STATE_FILE
#ifndef BOXART_DIR
#define BOXART_DIR "romfs:/covers"   // names.txt, serials.idx (tools/boxart/make_table.py)
#endif
// Where cover pictures come from, in the order they are tried (one table, covers and
// their symlink hops alike). style 0: the libretro site, "<root><database>/Named_Boxarts/<name>.png";
// style 1: the libretro-thumbnails repositories on GitHub, "<root><database with _ for spaces>/master/
// Named_Boxarts/<name>.png". Tests replace the roots (BB_THUMB_ROOT, BB_THUMB_ROOT2).
#ifndef BB_THUMB_ROOT
#define BB_THUMB_ROOT "https://thumbnails.libretro.com/"
#endif
#ifndef BB_THUMB_ROOT2
#define BB_THUMB_ROOT2 "https://raw.githubusercontent.com/libretro-thumbnails/"
#endif
typedef struct { const char *root; int style; } cover_source;
#define COVER_SOURCES 2
// A source that fails this many files in a row (404s count only while it has served nothing
// this session) is skipped for COVER_SOURCE_DOWN_MS.
#define COVER_SOURCE_FAILS 3
#define COVER_SOURCE_DOWN_MS (10ull * 60 * 1000)
// The state file's stamp: a state written by another version or source layout drops its
// "not found" marks once (they may come from an outage); the player's own pictures stay.
#define COVER_STATE_SUFFIX "/src2"   // state stamp = the version + this (covers.c, covers_fetch.c)
#define SLOTS (covers_core->slot_count)
#define COVER_POOL_N (covers_core->pool_buffers)   // decoded covers in flight at once (one per lane, a few waiting for their upload)
#define covers_slot_stale(s) ((u32)(covers_use_clock - (s)->last_used) > covers_core->stale_clock)

// cache file: a header, then covers_pack's COVER_PACK_BYTES
#define CV2_MAGIC 0x32564350u   // "PCV2"
#define CV2_BYTES (16 + COVER_PACK_BYTES)
typedef struct { u32 magic; u16 w, h; u32 levels, bytes; } cv2_head_t;

typedef struct { u8 *data; u16 w, h; bool lowres; u8 brightness, publisher; } cover_t;

bool covers_generated_front(const cover_record *r, bool retry, cover_t *cover);
void covers_drop_shelf_art(void);  // cover lanes drained
void covers_release_donors(void);  // cover lanes drained, list lock held
void covers_offer_strap(const cover_record *record, const cover_t *cover);
bool covers_strap_stale(u8 stamp);
u64 covers_retry_time(int lane, bool ready_small_spine);

typedef struct {
	int game;            // library index, -1 = free
	volatile int state;  // 0 empty, 1 wanted, 2 pixels ready, 3 uploaded, 4 failed, 5 loading
	u8 *pixels;          // COVER_PACK_BYTES until uploaded (then freed)
	u16 w, h;            // the picture's size inside the texture
	C3D_Tex tex;
	bool tex_ok;
	bool shown;          // the texture holds this game's cover (it can be drawn)
	bool lowres;         // it is the old 128x128 cover: fetch the full size one
	bool upgrading;      // a worker is on it (state stays 3: the old picture stays up)
	bool refresh;        // developer-requested HTTPS refresh; keep disk cache until success
	bool cache_only;     // a neighbour of the selection, asked ahead (covers_preload): read from the card, never downloaded
	u8 brightness;       // logo luminance, or the donor stamp for a generated front
	u8 publisher;        // GBA publisher credit, 0 unknown
	bool confirmed_miss;
	u32 last_used;
	u64 retry_at;        // transient failures retry without scrolling away
	u32 rank;            // order the UI asked for it in its latest frame (0 = selected)
} slot_t;

bool covers_upgrade_due(const slot_t *slot);
bool covers_repaint_front(int pick, const cover_record *record, cover_t *cover);
void covers_finish_slot_work(slot_t *slot, int lane, bool spine, bool ok, bool retry,
                              const cover_t *cover, bool upgrade);

// Cover and thumbnail cache I/O on the worker lanes.
void own_pngs_scan(void);
bool own_png_maybe(const char *key);
typedef struct { char path[PATH_LEN]; bool selected; } own_picture;
bool covers_user_load(const char *key, const own_picture *, const char *, cover_t *, bool *, void (*)(void));
bool box_auto_front(const char *key, const char *rom_path, char *own, size_t cap);
bool own_png_find(const char *key, const char *rom_path, own_picture *own, size_t cap);
bool own_png_path(const char *key, const char *rom_path, char *own, size_t cap);
void own_png_dirs_clear_locked(void);
bool thumbs_load(void);
u32 *decode_png(const void *data, size_t size, const char *file, int *w, int *h);
bool pack_cover(const u32 *px, int w, int h, cover_t *c);
bool read_cv2(const char *path, cover_t *c);
FILE *open_cv2(const char *path);
void write_cv2(const char *path, const cover_t *c);
void thumbs_save(void);

/* One extension of the cover slots, reserved for shelf spines so a row cannot
 * displace the full-size covers. Same slot state, worker claim and result hand-off. */
#define COLOR_WANTS 32
/* The lanes' jobs and their class (covers_fetch.c: covers_job_class, covers_job_allowed, lane_claim). */
typedef enum {
	JOB_NONE,
	JOB_CARD_LIST, JOB_SHELF_READ, JOB_MARK_CARD, JOB_SPINE_CARD, JOB_COLOR_ONE,   // what a waiting reveal needs
	JOB_SHELF_WRITE, JOB_SMALL_COVERS, JOB_COVER, JOB_MARK_NET, JOB_STATE_FLUSH, JOB_SPINE_NET, JOB_STORAGE_MIGRATE, JOB_FILL, JOB_DATA_PACK,
	JOB_SMALL_IDLE, JOB_LANE_CLOSE,
	JOB_COUNT
} cover_job;
enum { JOB_UNCLASSED, JOB_REVEAL, JOB_BACKGROUND };
extern const u8 covers_job_class[JOB_COUNT];
bool covers_job_allowed(cover_job job);
void color_one_read(int want);   // covers_disk.c: one small cover from the card's file, for a waiting return
bool covers_link_target(const char *path, char *out, size_t cap);
bool covers_folder_for(const char *path);   // covers_disk.c: the cache file's folder, made if missing

typedef struct {
	slot_t slot;
	char path[PATH_LEN], key[BOXART_NAME], code[8];
	const struct bb_system *system;   // its record's system (kept with it: no index lookup at a launch)
	unsigned layout;
	u64 cover_hash;
} spine_slot_t;
#define SPINE_SLOT_COUNT (covers_core->spine_slot_count)
#define SPINE_SLOT_CACHE_BYTES (covers_core->spine_cache_bytes)
#define SPINE_SLOT_END (SLOTS + SPINE_SLOT_COUNT)

#define THUMB_FILE BBP_COVERS_THUMBS_FILE
#define THUMB_MAGIC 0x31485450u   // "PTH1"
#define TSLOTS (covers_core->tslot_count)   // small cover textures (8 KiB each)
typedef struct { u32 magic, count, bytes, zero; } thumb_head_t;
typedef struct { u64 key; u16 w, h; u32 zero; u8 px[COVER_THUMB_BYTES]; } thumb_t;   // also the file record
typedef struct { int game; u32 used; u16 w, h, tw, th; C3D_Tex tex; bool tex_ok; } tslot_t;
// Parallel downloaders ("lanes"): a worker thread each, its own curl handle and connection (HTTP/1.1: one
// transfer per connection). Lane 0 also owns logos, game data and the small-copy work; the others only fetch
// covers. covers_lane_count (set at init) says how many run; a decode takes covers_cpu_lock so the console's
// one busy core is never shared by two of them.
#define COVER_LANES BB_COVER_TRANSFERS
#define COVER_OFFLINE_FRAMES 180   // the "no internet" note: three seconds, once
#ifndef COVER_LANE_IDLE_MS
#define COVER_LANE_IDLE_MS 20000   // an idle lane closes its connection after this long
#endif
#define WORKERS COVER_LANES
typedef struct cover_lane {
	CURL *easy;
	CURLM *multi;
	LightLock lock;            // held while the lane has a transfer going; stop takes it to close the connection
	bool open;                 // multi holds a connection (atomic: the menu thread reads it without the lock)
	bool stop;                 // the lane's thread is to end (covers_release_gpu: the game needs its heap); atomic
	int index;
	u64 idle_since;            // when the lane found nothing to do (0: it has work)
	int verdict;               // the last picture's verdict over all sources (DLV_*, covers_fetch.c)
	bool confirmed_miss;       // this game (every candidate, or a stored miss)
	bool on_fill;              // its job is the background fill's (atomic): it gives way to a cover the player waits for
	bool yielded;              // ... and did (atomic): its transfer was ended for that, which is no failure of the network
	bool abandon;              // the cover it loads for a slot is no longer wanted (atomic): its transfer ends, the lane is free
} cover_lane;
typedef struct {
	bb_art_transfer_kind transfer_kind;
	int transfer_game;
	const char *transfer_title; // borrowed during lane_do, under covers_list_lock
	u64 transfer_bytes;        // atomic: size in high word, received bytes in low word
} cover_transfer_state;
// What the old statics were, in one heap block (allocated by covers_init): the layout's zeroed-state room is small.
typedef struct { int bad_run; bool up; u64 down_until; unsigned asks, hits; } source_state_t;
#define OWN_PNG_DIR_CACHE 16
typedef struct {
	u64 dir_hash;
	u64 *stems;
	int n;
	u32 used;
	bool valid;
} own_png_dir_t;
typedef struct {
	int slot_count;            // covers_slots length (24 / 40 / 72 / 80, sized from bb_art_preload_budget)
	int tslot_count;           // covers_tslots length (40 / 96 / 160)
	int spine_slot_count;      // spine_slots length (34 / 48 / 68)
	int pool_buffers;          // linear staging buffer count (6 / 8 / 12)
	int shelf_preload_reach;   // Room shelf neighbor cover preload reach (+/-d)
	int list_preload_reach;    // List-view neighbor cover preload reach (+/-d, 0 = off)
	u32 stale_clock;           // cover slot staleness window in covers_use_clock ticks
	size_t spine_cache_bytes;  // spine logo linear cache ceiling (spine_slot_count * 32 KiB)
	signed char *slot_lane;    // the lane loading each slot's cover (state 5), under covers_list_lock
	u8 *pool;                  // pool_buffers cover buffers in one block of linear memory (not the app heap): see covers_buf_alloc
	u8 *pool_used;
	LightLock pool_lock;
	cover_lane lanes[COVER_LANES];
	LightLock cpu_lock, share_locks[8], source_lock;   // share_locks: one per CURL_LOCK_DATA_* kind
	int lane_count;
	int *hint_list;            // the shelf's wish list (covers_hint), under covers_list_lock
	int hint_n;
	unsigned hint_gen, hint_key;
	bool hint_key_set;
	Thread workers[COVER_LANES];
	source_state_t source[2];  // COVER_SOURCES
	bool source_loaded;
	int first_owner;           // the lane (index + 1) setting up the first connection
	u64 flush_due;             // the state file is written then (0: nothing waits)
	void *fill_p;              // the background fill (covers_fetch.c)
	unsigned tmp_seq;          // names the temp file of each cache write
	int offline_frames;        // atomic: 0 before the first note, positive while it shows, -1 once it is spent
	bool offline_now;          // atomic: the network did not answer, and nothing has come since
	unsigned frames_over_100ms, gaps_over_1s, gap_max_us;   // developer report: long frames (a gap of a second or more is a screen change or a stall)
	int scan_cached, scan_missing, scan_invalid, scan_legacy;   // the last `covers scan` of the card (the plain report never touches the card)
	bool scanned;
	u64 inflight[COVER_LANES]; // cover key hash each lane is fetching (0 none), under covers_list_lock: one fetch per key
	int fg_jobs;               // slot covers (the player waits for them) being loaded by a lane (atomic): the fill keeps off the link
	spine_slot_t *spine_slots;   // cover slot tail, allocated on demand and released at game start
	size_t spine_bytes;          // packed linear textures, menu thread only
	unsigned spine_frame;       // shelf requests are ranked in this menu frame
	bool spine_trimmed;         // a drawing holds what covers_spine_trim freed: painted spines do not ask again
	// The kept shelf's file (spine_kept.c): a return that finds nothing kept asks the lane to read its system's back.
	const struct bb_system *pack_want;
	/* A shelf file read back without a main-heap copy: the lane asks for pack_need bytes, the main thread (owner of the
	 * linear allocator, which has no lock) puts a linear block in pack_block at frame start, the lane fills it and
	 * hands it back in pack_read (good) or pack_drop (bad) for the main thread to adopt or free. */
	struct spine_kept *pack_read, *pack_block, *pack_drop;
	u32 pack_need;
	bool offers_ready;   // a waiting return's first bake pass registered its spines, marks and colours
	bool gpu_released;   // the menu's covers released for a game (a second release that launch keeps nothing)
	const struct bb_system *priming_sys;   // the system whose shelf a covered return waits for
	struct { int game; u8 state; } color_want[COLOR_WANTS];   // one small cover each, for a waiting return (1 asked, 2 read, 3 done)
	struct spine_kept *spine_kept;   // covers_spine_kept: the shelf left for a game (linear memory)
	struct spine_kept *spine_kept_heap;   // that shelf from the launch's keep until covers_kept_shelf_seat (main heap)
	struct { int n; bool listed, full; } spine_card_state;   // spine_logo.c's card listing (its hashes: spine_cards)
	u32 pack_tried;             // systems (by index) whose file was read back since the last game
	bool priming;               // a covered shelf return waits: the lanes serve its spines only
	struct cover_donor *front_donor[3];  // one strip per front style, under the covers list lock
	void *collection_art;
	bool collection_enabled;
	bool storage_migrate_tried;
	cover_transfer_state transfers[COVER_LANES];
	struct { int game, percent; unsigned ahead; bb_cover_status status; } selected_progress; /* menu thread only */
	u32 own_png_dir_clock, own_png_dir_gen;
	own_png_dir_t own_png_dirs[OWN_PNG_DIR_CACHE];
	u32 spine_cards[2048];      // the spine logos on the card (spine_logo.c): last so small fields stay within ARM LDR immediate range
} covers_core_t;
extern covers_core_t *covers_core;
#define covers_lanes (covers_core->lanes)
#define covers_lane_count (covers_core->lane_count)
#define covers_cpu_lock (covers_core->cpu_lock)

// ---------------------------------------------------------------- system logos
// A system's mark for the shelf spines (bb_system_t.logo_url) is not part of
// the app: the worker fetches it once, over the covers' connection and lock,
// into Cache/logos/<id>.png, and it is read from there from then
// on. Until then (and offline) the shelf draws its generic mark.
#define LOGO_DIR BBP_LOGOS_DIR
#define LOGO_MAX 256   // px, either way
typedef struct {
	bool wanted, have, tried;   // requested / cached / given up this session (under covers_list_lock)
	bool checked, loading;   // looked for the local file / claimed by a worker
	u32 *px;
	int w, h;
} covers_logo_state;
extern covers_logo_state covers_logos[BB_MAX_SYSTEMS];

// shared state, defined in covers.c
extern slot_t *covers_slots;
extern thumb_t **covers_thumbs;
extern int covers_nthumbs;
extern atomic_bool covers_thumbs_loaded, covers_thumbs_loading;
extern bool covers_thumbs_dirty;
extern u64 covers_thumbs_dirty_at;
extern u8 *covers_thumb_tried;
extern int covers_thumb_tried_n;
extern u64 *covers_own_pngs;
extern int covers_nown_pngs;
extern atomic_bool covers_own_pngs_ok;
extern int covers_focus_game;
extern tslot_t *covers_tslots;
extern unsigned covers_thumb_made, covers_thumb_filled, covers_thumb_load_ms, covers_thumb_save_ms;
extern LightLock covers_list_lock;
extern LightEvent covers_wake;
extern atomic_bool covers_quit;
extern u64 covers_net_retry_at;
extern u64 covers_net_backoff;
extern LightLock covers_state_lock;
extern unsigned covers_attempts, covers_downloaded, covers_cache_hits, covers_aborted_count, covers_failures, covers_upgraded;
extern unsigned covers_miss_skips, covers_other_names;
extern int covers_last_curl;
extern long covers_last_http;
extern atomic_bool covers_paused;
extern atomic_int covers_busy_workers;
extern bool covers_datapack_claimed;
extern u32 covers_use_clock;
extern CURLSH *covers_curl_share;
bool covers_net_is_open(void);
static inline bool covers_lane_is_open(const cover_lane *l) { return __atomic_load_n(&l->open, __ATOMIC_ACQUIRE); }
void covers_lanes_stop_extra(void);    // covers_release_gpu: end every lane thread but the first, free their handles
void covers_lanes_start(void);         // covers_resume: start the lane threads that are not running
void covers_share_close(void);         // free the DNS and TLS session cache (nothing runs)
void covers_share_open(void);
// The shelf's wish list, nearest first (covers_hint): games whose covers are fetched in the background.
#define COVER_HINT_MAX COVER_HINT_MAX_ASK
#define covers_hint_list (covers_core->hint_list)
#define covers_hint_n (covers_core->hint_n)
#define covers_hint_gen (covers_core->hint_gen)

// shared helpers, inlined into every caller as before the split
static inline void covers_lock(void) {
#ifdef HT_TRACE
 uint64_t t=ht_begin();
 LightLock_Lock(&covers_list_lock);
 if(t && svcGetSystemTick()-t>SYSCLOCK_ARM11*3/10000)ht_mark("covers lock ticks",(u32)(svcGetSystemTick()-t));
#else
 LightLock_Lock(&covers_list_lock);
#endif
}
static inline int covers_thumb_find(u64 key)
{
	int lo = 0, hi = covers_nthumbs;
	while (lo < hi) {
		int m = (lo + hi) / 2;
		if (covers_thumbs[m]->key == key) return m;
		if (covers_thumbs[m]->key < key) lo = m + 1;
		else hi = m;
	}
	return -1 - lo;
}
bool covers_thumb_insert(thumb_t *t);
void covers_thumbs_free(void);
// app/services/covers_fetch.c
void covers_worker_main(void *arg);   // arg: the lane's index
// the background fill (app/services/covers_fill.c; the caller of each holds covers_list_lock)
typedef struct {
	u64 *done;           // covers settled this session (found, cached, or "none"), sorted
	int ndone, cap;
	int cursor;          // the next hint to look at (a pass over the list, 32 hints at a time)
	unsigned seen_gen;   // the hint list this cursor belongs to
	bool exhausted;      // the whole list was looked at: nothing more until it changes
	u64 hold_until;      // after a failed try: not before
	int busy[COVER_LANES];       // game + 1 a lane is fetching for the fill, 0 free
} fill_t;
#define fill ((fill_t *)covers_core->fill_p)
int covers_fill_pick(int lane, cover_record *record);                              // the next game of the wish list to fetch: id, -1 none, -2 look again
bool covers_fill_settled(u64 hash);
void covers_fill_finish(int lane, bool ok, bool retry);      // that lane's job ended
bool covers_key_hash(int game, u64 *h);                      // the cover key's hash of a game
bool covers_inflight_has(u64 h);                             // a lane is fetching this cover key
void covers_hint_set(const int *games, int n);   // caller holds covers_list_lock
void covers_fill_reset(void);
void covers_fill_clear(void);                    // the library or the misses changed (lock held)
void covers_fill_free(void);                     // lock held
void covers_collection_clear(void);              // lock held, the published library changed
int covers_collection_pick(int lane,cover_record *record);
void covers_collection_finish(u64 key,bool ready,bool retry,bool confirmed_miss);
void covers_offline_note(void);   // a request found no network at all
void covers_online_note(void);    // a picture came
void covers_net_close(void);   // every lane (the caller holds every lane's lock)
void covers_lane_close(cover_lane *l);   // one lane
void covers_lane_free(cover_lane *l);    // one lane, and its curl handle
void covers_state_flush(void);
u8 *covers_buf_alloc(void);   // a COVER_PACK_BYTES buffer: from the pool in linear memory, else the heap
void covers_buf_free(u8 *p);   // any such buffer (NULL is fine)
void covers_pool_trim(void);   // gives the pool back when no buffer of it is in use

static inline slot_t *cover_slot(int i)
{
	return i < SLOTS ? &covers_slots[i] : &covers_core->spine_slots[i - SLOTS].slot;
}
static inline const spine_slot_t *cover_spine_slot(int i)
{
	return &covers_core->spine_slots[i - SLOTS];
}
static inline bool covers_spine_matches(const spine_slot_t *slot, const cover_record *record)
{
	return !strcmp(slot->path, record->path) && !strcmp(slot->key, record->key) &&
	       !strcmp(slot->code, record->group);
}
bool covers_spine_load(cover_lane *lane, const cover_record *r, bool cache_only, bool *retry, cover_t *out);
enum { SPINE_CARDS_MAX = 2048 };
bool spine_cards_listed(void);   // the spine logos on the card are listed (spine_logo.c)
u64 spine_logo_identity(const char *key, const char *path, const char *code);
/* The shelf on screen when a game starts, kept for the return (spine_kept.c): colours by cover name, logos by release
 * identity, in one linear block; written after the game to covers/<system>/spines.pk and read back by a return that
 * finds nothing kept. */
enum { SPINE_KEPT_COLOR = 1, SPINE_KEPT_NOCOVER = 2, SPINE_KEPT_LOGO = 4, SPINE_KEPT_LOWRES = 8, SPINE_KEPT_TAKEN = 16 };
typedef struct { u64 id, key; u32 color, accent, offset; u16 w, h; u8 light, publisher, flags, pad; } spine_kept_entry;
typedef struct spine_kept { int n, logos, taken; u32 bytes; u64 first_offer; const struct bb_system *sys; bool write, note, launch;
                 spine_kept_entry e[]; } spine_kept;
#define covers_spine_kept (covers_core->spine_kept)   // in the covers' core record (no .bss of its own)
void covers_spine_keep(void);           // covers_release_gpu, before covers_spine_clear (which it does)
void covers_spine_kept_free(void);      // covers_exit
bool spine_kept_take(spine_slot_t *slot);           // list lock held
void spine_kept_request(const spine_slot_t *slot);  // list lock held
void spine_kept_settle(void);                       // frame start, list lock held
bool spine_kept_read(const struct bb_system *sys);
bool spine_pack_wants_read(void);    // list lock held
bool spine_pack_wants_write(void);   // list lock held
void spine_pack_read(void);          // a claimed JOB_SHELF_READ
void spine_pack_write(void);         // a claimed JOB_SHELF_WRITE
void covers_spine_forget(void);   // covers_reset (Hold Y)
void covers_spine_files_forget(void);   // covers_reset (Hold Y), outside the list lock
void spine_kept_path(const char *system, char *out, size_t cap);
#include "spine_kept.h"
void spine_cards_scan(void);     // main lane, once a boot
int spine_logo_on_card(const cover_record *r);    // list lock held: 1 on the card, 0 not, -1 not known yet
bool spine_logo_known_absent(u64 identity);        // list lock held: the finished listing does not have it
#ifdef BB_NES_STUDIO
u32 *covers_recipe_download(cover_lane *lane, const cover_record *item, int *w, int *h);
bool covers_studio_spine_load(cover_lane *lane, const cover_record *r, bool cache_only, bool *retry, cover_t *out);
#endif
enum spine_logo_answer covers_spine_download(cover_lane *lane, const cover_record *r, spine_logo_pixels *out);
int covers_spine_pick(int *game, bool *upgrade, bool cache_only, bool after_cover);
int covers_spine_loading(void);
void covers_spine_invalidate(void); // list lock; GPU textures may still be in flight
void covers_spine_clear(void);  // list lock, and the menu is outside a draw
void covers_spine_upload(void); // start of the menu frame, before the cover uploads

static inline void logo_path(const bb_system_t *s, const char *ext, char *out, size_t len)
{
	snprintf(out, len, BBP_LOGO_FMT, s->id, ext);
}

#endif
