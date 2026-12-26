// Box art. A low-priority worker thread fetches covers from the free
// libretro-thumbnails database, decodes them, shrinks them
// to fit 256x256 (keeping their aspect) and caches that on the SD card as a
// finished GPU texture (RGB565, tiled; see covers_pack.c),
// so each cover is downloaded and decoded once and the UI only copies it.
// The database names pictures after redump names, but a game's file can be
// called anything: boxart.c finds the picture by file name, disc serial or
// title (see boxart.h). A picture the database does not have is remembered
// (covers/state.txt), so it is not asked for at every start.
// A player's own PNG, covers/<file name without extension>.png, wins over
// every download. Covers cached by older versions (128x128 RGBA8 .bin) show at
// once and are replaced by a full size download in the background.
// The UI asks for the covers around the selection; ready ones get uploaded
// to textures on the main thread.
// Every cached cover also has a 64x64 copy; all of them live in one file
// (covers/thumbs.pk) that is read once when the library opens. A cover that is
// not loaded yet shows its small copy at once, so scrolling fast or jumping
// to a letter never shows empty cards while the full size ones come from the
// SD card.
#include "covers_internal.h"
#include "bb_memory_mode.h"
#include "box_fallback.h"
#include "cover_wait.h"
#include "cold_code.h"
#ifdef __3DS__
#include "bb_platform.h"
#include "bb_save.h"
#include "video_close.h"
#endif




slot_t *covers_slots;

thumb_t **covers_thumbs;          // sorted by key (under lock)
int covers_nthumbs;
static int covers_thumbs_cap;
atomic_bool covers_thumbs_loaded, covers_thumbs_loading;
bool covers_thumbs_dirty;
u64 covers_thumbs_dirty_at;
u8 *covers_thumb_tried;           // per game: the background fill has looked at it
int covers_thumb_tried_n;
u64 *covers_own_pngs;             // the player's PNGs in the covers folder (name hashes, sorted)
int covers_nown_pngs;
atomic_bool covers_own_pngs_ok;          // the folder was listed
int covers_focus_game = -1;
tslot_t *covers_tslots;
static u32 pump_frame;            // frames the covers were drawn in
static int thumb_uploads_left;    // this frame's budget
unsigned covers_thumb_made, covers_thumb_filled, covers_thumb_load_ms, covers_thumb_save_ms;
LightLock covers_list_lock;

LightEvent covers_wake;
atomic_bool covers_quit;
u64 covers_net_retry_at;   // after a network failure, wait before trying again
u64 covers_net_backoff;    // that wait: 15 s, doubling to 10 min, 0 after a success
LightLock covers_state_lock;   // boxart.c's memory of misses and own pictures
static bool apt_was_paused;
static unsigned apt_suspended;
unsigned covers_attempts, covers_downloaded, covers_cache_hits, covers_aborted_count, covers_failures, covers_upgraded;
unsigned covers_miss_skips, covers_other_names;   // not asked for (remembered miss); fetched under another name
static unsigned uploads, upload_max_us, upload_total_us;   // main thread: texture copies
// library frame intervals (a developer diagnostic: is the carousel smooth?)
static u64 frame_last;
static unsigned frames, frames_over_25ms, frames_over_40ms, frame_max_us;
static u64 frame_total_us;
// how fast covers appear while scrolling (developer diagnostics, "covers scroll=")
bool covers_slow;                  // "covers fast=off": as before small covers (an A/B in one build)
unsigned covers_sd_ms;             // "covers sdms=N": cache reads take N ms per 128 KB longer
                                   // (the console's SD card, in an emulator)

int covers_last_curl;
long covers_last_http;
extern unsigned covers_stop_ms, covers_max_stop_ms;
atomic_bool covers_paused; // gameplay / HOME / sleep: do not start work
atomic_int covers_busy_workers;    // workers currently fetching/decoding a cover or game data
static bool initialized, library_was_paused;
static unsigned library_changes; // UI-owned; blocks resume until publication is complete
static bool try_open, try_was_paused;
static unsigned gpu_generation;
bool covers_datapack_claimed; // a worker runs the data pack check (under lock)
static aptHookCookie apt_cookie;

// close every connection (the caller holds every lane's lock)
__attribute__((noinline, section(".bb_menu.text.covers_net_close")))
void covers_net_close(void)
{
	for (int i = 0; i < COVER_LANES; i++)
		covers_lane_close(&covers_lanes[i]);
}

__attribute__((noinline, section(".bb_menu.text.covers_net_is_open")))
bool covers_net_is_open(void)
{
	if (!covers_core)
		return false;
	for (int i = 0; i < COVER_LANES; i++)
		if (covers_lane_is_open(&covers_lanes[i]))
			return true;
	return false;
}

// The system tells us about HOME, sleep and closing right away (from inside
// aptMainLoop). Stop network work immediately instead of whenever the main
// loop next looks.
static void on_apt(APT_HookType hook, void *param)
{
	log_printf("covers: apt hook %d, busy %d\n", hook, covers_busy_workers);
	(void)param;

	switch (hook) {
	case APTHOOK_ONSUSPEND:
	case APTHOOK_ONSLEEP:
		if (!apt_suspended) apt_was_paused = library_changes ? library_was_paused : covers_paused;
		apt_suspended |= hook == APTHOOK_ONSUSPEND ? 1 : 2;
		covers_stop_wait_apt();
		break;
	case APTHOOK_ONRESTORE:
	case APTHOOK_ONWAKEUP:
		bb_dns_forget();   // the network may have changed while away (another Wi-Fi, a portal signed in)
		apt_suspended &= ~(hook == APTHOOK_ONRESTORE ? 1u : 2u);
		if (apt_suspended) break;
        if(bb_update_installing() || bb_update_committed()){covers_paused=true;break;}
		__atomic_store_n(&covers_net_retry_at, osGetTime() + 1000, __ATOMIC_RELAXED);   // the network needs a moment back (before the lanes may run)
		covers_paused = apt_was_paused || library_changes;
		LightEvent_Signal(&covers_wake);
		LightEvent_Signal(&covers_wake);
		break;
	case APTHOOK_ONEXIT:
		covers_quit = true;                         // aborts transfers in progress
		LightEvent_Signal(&covers_wake);
		LightEvent_Signal(&covers_wake);
		break;
	default:
		break;
	}
}
u32 covers_use_clock;
static volatile u32 frame_base;   // use_clock when the UI's current frame began (covers_focus)
static u32 *soc_buf;
static bool soc_started;

// The network. Only one thread at a time may use it (net_lock): all our
// socket calls share one session with the 3DS socket service, and a thread
// blocked in poll() there holds up every other socket call, ours and, while
// suspended, the HOME Menu's. That froze the 3DS on HOME. So curl is driven
// by hand with nonblocking polls and 10ms sleeps, and every socket
// is closed (net_close) before HOME or sleep.
covers_core_t *covers_core BB_LATE_BSS;
#define workers (covers_core->workers)
CURLSH *covers_curl_share BB_LATE_BSS;            // DNS and TLS sessions of all lanes, kept across net_close
covers_logo_state covers_logos[BB_MAX_SYSTEMS];

static void share_lock(CURL *h, curl_lock_data data, curl_lock_access access, void *user)
{
	(void)h; (void)access; (void)user;
	LightLock_Lock(&covers_core->share_locks[(unsigned)data & 7]);
}
static void share_unlock(CURL *h, curl_lock_data data, void *user)
{
	(void)h; (void)user;
	LightLock_Unlock(&covers_core->share_locks[(unsigned)data & 7]);
}

// ---------------------------------------------------------------- small covers

// caller holds lock: the index of key, or where it would go (-1 - index)

// caller holds lock; t is then owned by the list
bool covers_thumb_insert(thumb_t *t)
{
	int i = covers_thumb_find(t->key);
	if (i >= 0) {
		free(covers_thumbs[i]);
		covers_thumbs[i] = t;
		return true;
	}
	i = -1 - i;
	if (covers_nthumbs == covers_thumbs_cap) {
		int cap = covers_thumbs_cap ? covers_thumbs_cap * 2 : 256;
		thumb_t **n = realloc(covers_thumbs, cap * sizeof(*n));
		if (!n) return false;
		covers_thumbs = n;
		covers_thumbs_cap = cap;
	}
	memmove(covers_thumbs + i + 1, covers_thumbs + i, (covers_nthumbs - i) * sizeof(*covers_thumbs));
	covers_thumbs[i] = t;
	covers_nthumbs++;
	return true;
}
void covers_thumbs_free(void)
{
	covers_lock();
	for (int i = 0; i < covers_nthumbs; i++)
		free(covers_thumbs[i]);
	free(covers_thumbs);
	covers_thumbs = NULL;
	covers_nthumbs = covers_thumbs_cap = 0;
	covers_thumbs_loaded = false;
	covers_thumbs_dirty = false;
	LightLock_Unlock(&covers_list_lock);
}

static int logo_index(const bb_system_t *s)
{
	for (unsigned i = 0; i < bb_system_count && i < BB_MAX_SYSTEMS; i++)
		if (bb_systems[i] == s) return (int)i;
	return -1;
}
BB_MENU_CODE const u32 *covers_logo(const bb_system_t *s, int *w, int *h)
{
	if (!initialized || sw_nocovers) return NULL;
	int i = s && s->logo_url ? logo_index(s) : -1;
	if (i < 0) return NULL;

	covers_lock();
	covers_logo_state *logo = &covers_logos[i];
	const u32 *px = logo->px;
	bool wake = !px && !logo->wanted;
	logo->wanted = true;
	if (px) {
		*w = logo->w;
		*h = logo->h;
	}
	LightLock_Unlock(&covers_list_lock);
	if (wake) LightEvent_Signal(&covers_wake);
	return px;
}

// A system logo that will come from the card without the network: the file was found before (or has not
// been looked for) and its pixels are not decoded yet. A covered shelf return waits for it; a download never.
BB_MENU_CODE bool covers_logo_due(const bb_system_t *s)
{
	int i = covers_core && !sw_nocovers && s && s->logo_url ? logo_index(s) : -1;
	if (i < 0) return false;
	covers_lock();
	const covers_logo_state *logo = &covers_logos[i];
	bool due = !logo->px && (logo->have || !logo->checked);
	LightLock_Unlock(&covers_list_lock);
	return due;
}

// ---------------------------------------------------------------- API

static __attribute__((noinline, section(".bb_menu.text.prepare_cover_storage")))
void prepare_cover_storage(void)
{
	mkdir(COVER_DIR, 0777);
	(void)covers_folder_for(BBP_COVERS_THUMBS_FILE);
}

static PSX3D_COLD bool covers_alloc_core(void)
{
	if (covers_core) return true;
	_Static_assert(_Alignof(slot_t) <= 8 && _Alignof(tslot_t) <= 8, "cover slot alignment");
	const bb_mem_limits *limits = bb_memory_limits();
	bb_art_preload_budget budget = bb_art_preload_budget_for(limits);
	size_t off_slots = (sizeof(covers_core_t) + 7u) & ~(size_t)7u;
	size_t off_tslots = (off_slots + (size_t)budget.cover_slots * sizeof(slot_t) + 7u) & ~(size_t)7u;
	size_t off_lane = off_tslots + (size_t)budget.thumb_slots * sizeof(tslot_t);
	size_t off_pool = off_lane + (size_t)budget.cover_slots + budget.spine_slots;
	u8 *mem = calloc(1, off_pool + budget.pool_buffers);
	if (!mem) return false;
	covers_core_t *core = (covers_core_t *)mem;
	core->slot_count = budget.cover_slots;
	core->tslot_count = budget.thumb_slots;
	core->spine_slot_count = budget.spine_slots;
	core->spine_cache_bytes = (size_t)budget.spine_slots * BB_ART_SPINE_KIB * 1024u;
	core->pool_buffers = budget.pool_buffers;
	core->shelf_preload_reach = budget.shelf_preload_reach;
	core->list_preload_reach = budget.list_preload_reach;
	core->stale_clock = budget.stale_clock;
	core->slot_lane = (signed char *)(mem + off_lane);
	core->pool_used = mem + off_pool;
	covers_core = core;
	covers_slots = (slot_t *)(mem + off_slots);
	covers_tslots = (tslot_t *)(mem + off_tslots);
	log_printf("covers: tier %d slots=%d thumbs=%d pool=%d spines=%d reach=%d/%d\n",
		limits ? (int)limits->tier : -1, core->slot_count, core->tslot_count,
		core->pool_buffers, core->spine_slot_count, core->shelf_preload_reach, core->list_preload_reach);
	return true;
}

void covers_init(void)
{
	if (!covers_alloc_core()) {
		sw_nocovers = true;   // no memory for the covers: the shelf draws without them
		return;
	}
	covers_quit = false;
	prepare_cover_storage();
	for (unsigned i = 0; i < bb_system_count; i++) {
		const bb_system_t *system = bb_systems[i];
		if (!system->spine_art || !system->spine_art->prepare_cover_dir) continue;
		char path[PATH_LEN];
		snprintf(path, sizeof(path), BBP_COVER_SYSTEM_FMT, system->id);
		mkdir(path, 0777);
	}
	covers_paused = true; // library entry explicitly resumes after SOC/control init
	for (int i = 0; i < SLOTS; i++)
		covers_slots[i].game = -1;
	for (int i = 0; i < TSLOTS; i++)
		covers_tslots[i].game = -1;
	LightLock_Init(&covers_list_lock);
	LightLock_Init(&covers_state_lock);
	boxart_misses_load(COVER_STATE, BB_VERSION COVER_STATE_SUFFIX);
	LightEvent_Init(&covers_wake, RESET_ONESHOT);   // each Signal wakes one worker
	// the network: 3dslink logging may already have started it
	// (3dslink logging may already have started the network)
	if (!dev_remote && !sw_nonet && !soc_buf && (soc_buf = memalign(0x1000, 0x100000)))
		soc_started = R_SUCCEEDED(socInit(soc_buf, 0x100000));
	curl_global_init(CURL_GLOBAL_DEFAULT);
	LightLock_Init(&covers_cpu_lock);
	for (int i = 0; i < COVER_LANES; i++) {
		LightLock_Init(&covers_lanes[i].lock);
		covers_lanes[i].index = i;
	}
	// The Old 3DS has one busy core and little heap: one lane beside the one the player waits on.
	covers_lane_count = g_new3ds ? COVER_LANES : 2;
	initialized = true;
	for (int i = 0; i < 8; i++)
		LightLock_Init(&covers_core->share_locks[i]);
	LightLock_Init(&covers_core->source_lock);
	LightLock_Init(&covers_core->pool_lock);
	covers_share_open();
	aptHook(&apt_cookie, on_apt, NULL);
	// Publish immutable conversion tables before either worker can use them.
	covers_gamma_init();
	covers_lanes_start();
}

// The DNS and TLS session cache all lanes share (curl's share handle; the locks are ours).
void covers_share_open(void)
{
	if (covers_curl_share || !(covers_curl_share = curl_share_init()))
		return;
	curl_share_setopt(covers_curl_share, CURLSHOPT_LOCKFUNC, share_lock);
	curl_share_setopt(covers_curl_share, CURLSHOPT_UNLOCKFUNC, share_unlock);
	curl_share_setopt(covers_curl_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_DNS);
	curl_share_setopt(covers_curl_share, CURLSHOPT_SHARE, CURL_LOCK_DATA_SSL_SESSION);
}

// Only with every lane's curl handle freed (a handle holds its share).
void covers_share_close(void)
{
	if (covers_curl_share && curl_share_cleanup(covers_curl_share) == CURLSHE_OK)
		covers_curl_share = NULL;   // (a handle that still holds it keeps it alive: the pointer stays, freed at exit)
}

// Start the lane threads that are not running (covers_init, and covers_resume after a game took them down).
// The New 3DS's spare core 2 when we have it: on core 0 under the UI, TLS got so little CPU that covers came in
// at 20KB/s. (The old HOME freeze blamed on core 2 was the blocking socket calls, see net_lock.) On the Old 3DS
// everything is core 0: lane 0 at the UI's priority (the cover the player waits for must get time slices; a lower
// priority thread never runs while the UI uses the whole refresh interval: the 3DS does not age priorities), the
// other lane one step below it, so background fetching only takes what the UI leaves.
void covers_lanes_start(void)
{
	s32 prio = 0x30;
	svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
	for (int i = 0; i < covers_lane_count; i++) {
		if (workers[i])
			continue;
		int core = 2;
		__atomic_store_n(&covers_lanes[i].stop, false, __ATOMIC_RELEASE);
		workers[i] = g_new3ds ? threadCreate(covers_worker_main, (void *)(intptr_t)i, 64 * 1024, prio + 4, core, false) : NULL;
		if (!workers[i])
			workers[i] = threadCreate(covers_worker_main, (void *)(intptr_t)i, 64 * 1024, i ? prio + 1 : prio, core = 0, false);
		log_printf("covers: worker %d on core %d\n", i, workers[i] ? core : -1);
	}
}

// A game is about to start (covers_release_gpu, after the drain): end every lane thread but the first and free
// every curl handle and the TLS session cache, so no stack, TLS context or session survives into the game (the Old
// 3DS has under 1 MB of largest free block in game). covers_resume starts them again. Nothing is done unless the
// lanes are paused and idle.
void covers_lanes_stop_extra(void)
{
	if (!covers_core || !covers_paused || covers_busy_workers > 0)
		return;
	for (int i = 1; i < COVER_LANES; i++)
		if (workers[i])
			__atomic_store_n(&covers_lanes[i].stop, true, __ATOMIC_RELEASE);
	LightEvent_Signal(&covers_wake);
	LightEvent_Signal(&covers_wake);
	for (int i = 1; i < COVER_LANES; i++) {
		if (!workers[i])
			continue;
		// a lane notices within 100 ms; one that does not is joined at exit
		if (threadJoin(workers[i], 1000000000LL) == 0) {
			threadFree(workers[i]);
			workers[i] = NULL;
		}
	}
	int locked = 0;
	while (locked < COVER_LANES && LightLock_TryLock(&covers_lanes[locked].lock) == 0) locked++;
	if (locked == COVER_LANES) {
		for (int i = 0; i < COVER_LANES; i++)
			covers_lane_free(&covers_lanes[i]);
		covers_share_close();
	}
	while (locked > 0) LightLock_Unlock(&covers_lanes[--locked].lock);
}

// Borrow the release key from the library or the caller's scratch record.
static const char *cover_release_key(int game, cover_record *scratch)
{
	const game_t *g = cover_game(game, scratch);
	return g ? g->cover_key : NULL;
}

/* After successful self-install, workers are already paused and drained.
 * Close sockets without state_flush(), texture work, or any asset/font reads.
 * The OS releases cached textures when this process exits, but not a paused
 * worker: it still wakes every 100 ms, and after main returns its stack (on the
 * heap) is gone. End them, bounded. false: one still runs, and everything it can
 * reach (curl, the sockets, the pixels) is left as it is for main's exit_terminal. */
bool covers_network_exit(u64 timeout)
{
 if(!covers_core)return true;   /* covers_init found no memory: nothing runs */
 video_pre_draw=NULL;
 aptUnhook(&apt_cookie);
 covers_quit=true;
 bool stopped=true;
 for(int i=0;i<WORKERS;i++){
  if(!workers[i])continue;
  LightEvent_Signal(&covers_wake);
  if(threadJoin(workers[i],timeout/WORKERS)!=0){stopped=false;continue;}   /* a timeout is not R_FAILED */
  threadFree(workers[i]);workers[i]=NULL;
 }
 if(!stopped)return false;
 covers_net_close();
 for(int i=0;i<COVER_LANES;i++){if(covers_lanes[i].easy)curl_easy_cleanup(covers_lanes[i].easy);covers_lanes[i].easy=NULL;}
 if(covers_curl_share){curl_share_cleanup(covers_curl_share);covers_curl_share=NULL;}
 curl_global_cleanup();
 if(soc_started){socExit();soc_started=false;}
 return true;
}

#ifdef __3DS__
static BB_MENU_CODE void flush_cache_on_exit(void *unused)
{
 (void)unused;
 covers_state_flush();
}
#endif

BB_MENU_CODE bool covers_exit(void)
{
	if (!covers_core)
		return true;   // covers_init found no memory: nothing runs
	video_pre_draw = NULL;
	aptUnhook(&apt_cookie);
	covers_quit = true;
	bool stopped = true;
	for (int i = 0; i < WORKERS; i++) {
		if (!workers[i])
			continue;
		// workers notice quit within 100ms; give up after 3s rather than
		// hang the exit
		bool done = false;
		for (int t = 0; t < 30 && !done; t++) {
			LightEvent_Signal(&covers_wake);
			done = threadJoin(workers[i], 100000000LL) == 0;   // a timeout is not R_FAILED
		}
		log_printf("covers: worker %d %s\n", i, done ? "stopped" : "did not stop");
		if (done) {
			threadFree(workers[i]);
			workers[i] = NULL;
		}
		stopped = stopped && done;
	}
	// One still runs: nothing it can reach (pixels, thumbnails, logos, curl, the
	// sockets) is freed or closed; main's exit_terminal ends it with the app.
	if (!stopped)
		return false;
#ifdef __3DS__
	/* The cache is regenerable. Keep its data alive if a worker stalls. */
	if (bb_later_try(BB_JOB_COVER_CACHE, flush_cache_on_exit, NULL) &&
	    !bb_platform_exit_drain_saves())
		return false;
	if (!video_gpu_accepting())
		return false;
#else
	covers_state_flush();
#endif
	covers_spine_clear();
	covers_spine_kept_free();
	for (int i = 0; i < SLOTS; i++) {
		covers_buf_free(covers_slots[i].pixels);
		if (covers_slots[i].tex_ok)
			C3D_TexDelete(&covers_slots[i].tex);
	}
	for (int i = 0; i < TSLOTS; i++)
		if (covers_tslots[i].tex_ok)
			C3D_TexDelete(&covers_tslots[i].tex);
	for (int i = 0; i < BB_MAX_SYSTEMS; i++) {
		free(covers_logos[i].px);
		memset(&covers_logos[i], 0, sizeof(covers_logos[i]));
	}
	covers_thumbs_free();
	covers_pool_trim();
	covers_lock();
	covers_fill_free();
	covers_release_donors();
	own_png_dirs_clear_locked();
	LightLock_Unlock(&covers_list_lock);
	free(covers_own_pngs);
	covers_own_pngs = NULL;
	free(covers_thumb_tried);
	covers_thumb_tried = NULL;
	covers_net_close();
	boxart_misses_free();
	for (int i = 0; i < COVER_LANES; i++)
		if (covers_lanes[i].easy)
			curl_easy_cleanup(covers_lanes[i].easy);
	if (covers_curl_share)
		curl_share_cleanup(covers_curl_share);
	for (int i = 0; i < COVER_LANES; i++)
		covers_lanes[i].easy = NULL;
	covers_curl_share = NULL;
	curl_global_cleanup();
	covers_slots = NULL;
	covers_tslots = NULL;
	free(covers_core);
	covers_core = NULL;
	initialized = false;
	// close the network ourselves: leaving sockets for the system to tear
	// down at exit crashed the 3DS's process manager
	if (soc_started) {
		socExit();
		soc_started = false;
	}
	return true;
}


// The small copy of a game's cover, while drawing (caller holds lock). Its
// subtexture has the full cover's size, so it shows exactly where and as large
// as the full one will. Textures are reused least recently drawn first; one
// drawn earlier in this frame is never rewritten (the frame began after the
// GPU finished the previous ones, see video_present_screens).
static int color_want_of(int game);
static C3D_Tex *thumb_get(int game, Tex3DS_SubTexture *sub)
{
	// before the small covers are loaded: only one read for a waiting return (color_one_read)
	if ((!covers_thumbs_loaded && color_want_of(game) < 0) || !covers_nthumbs || covers_slow)
		return NULL;
	tslot_t *t = NULL, *lru = NULL;
	for (int i = 0; i < TSLOTS; i++) {
		if (covers_tslots[i].game == game) {
			t = &covers_tslots[i];
			break;
		}
		if (covers_tslots[i].used != pump_frame && (!lru || covers_tslots[i].used < lru->used))
			lru = &covers_tslots[i];
	}
	if (!t) {
		cover_record scratch;
		const char *key = cover_release_key(game, &scratch);
		int k = key && lru && thumb_uploads_left > 0 ? covers_thumb_find(covers_name_hash(key)) : -1;
		if (k < 0)
			return NULL;
		t = lru;
		if (!t->tex_ok) {
			t->tex_ok = C3D_TexInit(&t->tex, COVER_THUMB, COVER_THUMB, GPU_RGB565);
			if (!t->tex_ok)
				return NULL;
			C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
			C3D_TexSetWrap(&t->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
		}
		const thumb_t *src = covers_thumbs[k];
		memcpy(t->tex.data, src->px, COVER_THUMB_BYTES);
		GSPGPU_FlushDataCache(t->tex.data, COVER_THUMB_BYTES);
		t->game = game;
		t->w = src->w;
		t->h = src->h;
		t->tw = (src->w + 3) / 4;
		t->th = (src->h + 3) / 4;
		thumb_uploads_left--;
	}
	t->used = pump_frame;
	float u = (float)t->tw / COVER_THUMB, v = 1.0f - (float)t->th / COVER_THUMB;
	*sub = (Tex3DS_SubTexture){ t->w, t->h, 0.0f, 1.0f, u, v };
	return &t->tex;
}

// The small copy only (spine artwork): never queues the full-size cover.
C3D_Tex *covers_small(int game, Tex3DS_SubTexture *sub)
{
	if (sw_nocovers || library_changes || !covers_core)
		return NULL;
	covers_lock();
	C3D_Tex *tex = thumb_get(game, sub);
	LightLock_Unlock(&covers_list_lock);
	return tex;
}

// Texture for game i if it's ready (or its small copy while drawing);
// otherwise queue it and return NULL.
C3D_Tex *covers_get(int game, Tex3DS_SubTexture *sub)
{
	if (sw_nocovers || library_changes || !covers_core)
		return NULL;
	slot_t *s = NULL;
	covers_lock();
	covers_use_clock++;
	for (int i = 0; i < SLOTS; i++)
		if (covers_slots[i].game == game) {
			s = &covers_slots[i];
			break;
		}
	if (!s) {
		// reuse the least recently used slot (a queued one too: the worker
		// skips slots whose game changed under it)
		for (int i = 0; i < SLOTS; i++)
			if (!s || covers_slots[i].last_used < s->last_used)
				s = &covers_slots[i];
		if (s) {
			covers_buf_free(s->pixels);
			s->pixels = NULL;
			s->game = game;
			s->state = 1;
			s->retry_at = 0;
			s->refresh = false;
			s->shown = false;   // the texture still holds the previous game's cover
			s->lowres = false;
			s->upgrading = false;
			LightEvent_Signal(&covers_wake);
		}
	}
	if (s) {
		if (s->cache_only) {   // asked for properly now (a neighbour that became the selection)
			s->cache_only = false;
			if (s->state == 4) {   // it was not on the card: it is fetched now
				s->state = 1;
				s->retry_at = 0;
			}
		}
		// keep the best rank it got this frame (drawing asks again, later)
		u32 r = covers_use_clock - frame_base;
		if (s->last_used < frame_base || r < s->rank)
			s->rank = r;
		s->last_used = covers_use_clock;
	}
	bool shown = s && s->shown && s->tex_ok;
	if (shown && sub) {
		// the picture is the top left w x h of the texture; top = 1 is its first row
		float u = (float)s->w / COVER_TEX, v = 1.0f - (float)s->h / COVER_TEX;
		*sub = (Tex3DS_SubTexture){ s->w, s->h, 0.0f, 1.0f, u, v };
	}
	C3D_Tex *tex = shown ? &s->tex : sub ? thumb_get(game, sub) : NULL;
	LightLock_Unlock(&covers_list_lock);
	return tex;
}

// A box beside the selection (the shelf asks for these after the selection, every frame): its full cover is loaded from the
// card into a slot, so taking it out is instant. A cover that is not on the card is not fetched for it (the fill brings it,
// nearest first): a download for a neighbour would only share the link with the box he is on.
BB_MENU_CODE void covers_preload(int game)
{
	if (sw_nocovers || library_changes || !covers_core)
		return;
	covers_lock();
	covers_use_clock++;
	slot_t *s = NULL;
	for (int i = 0; i < SLOTS && !s; i++)
		if (covers_slots[i].game == game)
			s = &covers_slots[i];
	if (s) {
		s->last_used = covers_use_clock;   // it stays in memory while the player is around it
		if (s->cache_only && s->state == 4 && osGetTime() >= s->retry_at)
			s->state = 1;   // the fill may have brought it since: look at the card again
	} else {
		for (int i = 0; i < SLOTS; i++)
			if (!s || covers_slots[i].last_used < s->last_used)
				s = &covers_slots[i];
		// only an empty slot or one that has not been asked for lately, and none a lane is on
		if (s && (s->game < 0 || covers_slot_stale(s)) && s->state != 5) {
			covers_buf_free(s->pixels);
			s->pixels = NULL;
			s->game = game;
			s->state = 1;
			s->retry_at = 0;
			s->refresh = false;
			s->shown = false;
			s->lowres = false;
			s->upgrading = false;
			s->cache_only = true;
			s->last_used = covers_use_clock;
			s->rank = covers_use_clock - frame_base;
			LightEvent_Signal(&covers_wake);
		}
	}
	LightLock_Unlock(&covers_list_lock);
}

PSX3D_COLD int covers_shelf_preload_reach(void)
{
	return covers_core ? covers_core->shelf_preload_reach : (int)BB_ART_SHELF_REACH_STD;
}

PSX3D_COLD int covers_list_preload_reach(void)
{
	return covers_core ? covers_core->list_preload_reach : (int)BB_ART_LIST_REACH_STD;
}

// true: game's full-size cover is on its texture, or none is coming (no cover); false while it
// loads (the shelf waits a moment for it before a box is taken out: never the small one in a hand)
static __attribute__((noinline, section(".bb_menu.text.cover_ready")))
bool cover_ready(int game, bool allow_generated)
{
	if (sw_nocovers || !covers_core) return true;
	bool done = false;
	covers_lock();
	for (int i = 0; i < SLOTS; i++)
		if (covers_slots[i].game == game) { done = (covers_slots[i].shown && covers_slots[i].tex_ok && (!covers_slots[i].lowres || (allow_generated && covers_slots[i].publisher == BOX_COVER_GENERATED))) || (covers_slots[i].state == 4 && !covers_slots[i].cache_only); break; }
	LightLock_Unlock(&covers_list_lock);
	return done;
}

bool covers_full(int game) { return cover_ready(game, false); }

// A generated front already has full-size pixels for the hands.
bool covers_takeout_ready(int game) __attribute__((section(".bb_menu.text.takeout_ready")));
bool covers_takeout_ready(int game) { return cover_ready(game, true); }

// Upload decoded covers to textures. Called inside the frame (from
// video_present, after C3D_FrameBegin). The cache holds the texture exactly
// as the GPU wants it, so this is one copy and a cache flush: no GX transfer
// (an old blocking one raced citro3d's own GPU queue and could hang the app)
// and no staging buffer. A cover that replaces a shown one (small -> full
// size) is the same picture, so a frame still in flight showing a mix is
// invisible.
static void covers_pump_in_frame(void)
{
	u64 now = svcGetSystemTick();
	if (frame_last) {
		u32 us = (u32)((now - frame_last) * 1000000 / SYSCLOCK_ARM11);
		if (us < 1000000) {   // longer gaps are screen changes, not frames
			frames++;
			frame_total_us += us;
			frames_over_25ms += us > 25000;
			frames_over_40ms += us > 40000;
			if (us > frame_max_us) frame_max_us = us;
			if (us > 100000 && covers_core) covers_core->frames_over_100ms++;
		} else if (covers_core) {
			covers_core->gaps_over_1s++;
			if (us > covers_core->gap_max_us) covers_core->gap_max_us = us;
		}
	}
	frame_last = now;
	pump_frame++;
	thumb_uploads_left = 12;
	if (covers_core && __atomic_load_n(&covers_core->fg_jobs, __ATOMIC_RELAXED) > 0) {
		// a lane loading a cover for a box he has scrolled past: its transfer ends, the lane is free for the one he is on
		covers_lock();
		for (int i = 0; i < SLOTS; i++)
			if (covers_slots[i].state == 5 && covers_slot_stale(&covers_slots[i]))
				__atomic_store_n(&covers_lanes[(int)covers_core->slot_lane[i] % COVER_LANES].abandon, true, __ATOMIC_RELAXED);
		LightLock_Unlock(&covers_list_lock);
	}
	if (!covers_core)
		return;
	covers_spine_upload();
	int done = 0;
	for (int i = 0; i < SLOTS && done < 2; i++) {
		slot_t *s = &covers_slots[i];
		if (s->state != 2)
			continue;
		if (!s->tex_ok) {
			s->tex_ok = C3D_TexInit(&s->tex, COVER_TEX, COVER_TEX, GPU_RGB565);
			if (s->tex_ok) {
				C3D_TexSetFilter(&s->tex, GPU_LINEAR, GPU_LINEAR);
				C3D_TexSetWrap(&s->tex, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
			}
		}
		if (!s->tex_ok)
			return;
		u64 t0 = svcGetSystemTick();
		covers_lock();
		bool still = s->state == 2 && s->pixels;
		if (still) {
			memcpy(s->tex.data, s->pixels, COVER_PACK_BYTES);
			covers_buf_free(s->pixels);
			s->pixels = NULL;
			s->shown = true;
			s->state = 3;
		}
		LightLock_Unlock(&covers_list_lock);
		if (!still)
			continue;
		GSPGPU_FlushDataCache(s->tex.data, COVER_PACK_BYTES);
		u32 us = (u32)((svcGetSystemTick() - t0) * 1000000 / SYSCLOCK_ARM11);
		uploads++;
		upload_total_us += us;
		if (us > upload_max_us) upload_max_us = us;
		done++;
	}
}

void covers_pump(void)
{
	if (sw_nocovers)
		return;
	video_pre_draw = covers_pump_in_frame;   // runs at the next frame start
}

// Developer diagnostics: start the frame and upload counters over.
void covers_stats_reset(void)
{
	frame_last = 0;
	frames = frames_over_25ms = frames_over_40ms = frame_max_us = 0;
	if (covers_core) covers_core->frames_over_100ms = covers_core->gaps_over_1s = covers_core->gap_max_us = 0;
	frame_total_us = 0;
	uploads = upload_max_us = upload_total_us = 0;
}





// Developer-only refresh of a library cover, without deleting any SD files.
bool covers_refresh(int game)
{
	if (sw_nocovers || sw_nonet || !covers_core || game < 0 || game >= library_count()) return false;
	covers_get(game, NULL);
	bool ok = false;
	covers_lock();
	for (int i = 0; i < SLOTS; i++) if (covers_slots[i].game == game && covers_slots[i].state != 5 && !covers_slots[i].upgrading) {
		covers_buf_free(covers_slots[i].pixels);
		covers_slots[i].pixels = NULL;
		covers_slots[i].lowres = false;
		covers_slots[i].refresh = true;
		covers_slots[i].retry_at = 0;
		covers_slots[i].state = 1;
		ok = true;
		break;
	}
	LightLock_Unlock(&covers_list_lock);
	LightEvent_Signal(&covers_wake);
	return ok;
}

// true while a cover is loading or a connection is open: HOME must wait
bool covers_busy(void)
{
 if(bb_update_net_busy())return true;
	if (sw_nocovers)
		return false;
	return covers_busy_workers > 0 || covers_net_is_open();
}

// Pause the workers and close the network. Doesn't block: call it each
// frame until it returns true (the network loop checks pause every 10ms).
BB_MENU_CODE const char *covers_stop_pending(void)
{
 /* Request all stops together, even if the importer has not settled yet. */
 bool importing = !breadbox_import_pause();
 bool updating = !bb_update_net_stop();
 const char *pending = importing ? "importer" : updating ? "update network" : NULL;
 if (sw_nocovers || !initialized) return pending;
 /* Stop admission and interrupt a transfer even when the claim lock is held. Report cover work first
  * because forced APT transitions must wait for it even if the importer has also missed its deadline. */
 covers_paused = true;
 if (LightLock_TryLock(&covers_list_lock) != 0) return "cover list";
 bool active = covers_busy_workers > 0;
 LightLock_Unlock(&covers_list_lock);
 if (active) return "cover loader";
 int locked = 0;
 while (locked < COVER_LANES && LightLock_TryLock(&covers_lanes[locked].lock) == 0) locked++;
 bool all = locked == COVER_LANES;
 if (all) covers_net_close();
 while (locked > 0) LightLock_Unlock(&covers_lanes[--locked].lock);
 if (!all) return "cover network";
 return pending;
}

bool covers_stop(void) { return covers_stop_pending() == NULL; }

void covers_resume(void)
{
 breadbox_import_resume();
	if (sw_nocovers || apt_suspended || dev_covers_blocked())
		return;
	// A nonblocking drain may have started before the menu returned. Remember
	// its resume request just as we do for an already-open publication below;
	// otherwise try_begin's old pause snapshot stops the workers at its end.
	if (try_open) try_was_paused = false;
	if (library_changes) {library_was_paused = false;return;}
	if (covers_core) {
		covers_share_open();
		covers_lanes_start();
	}
	covers_paused = false;
	LightEvent_Signal(&covers_wake);
	LightEvent_Signal(&covers_wake);
}

// HOME during a cover download froze the app (11ec33b8). While the workers use the network HOME is held back; a
// press is caught, the downloads stop (polled, never waited for here), then the app goes to the HOME Menu itself.
// Every menu loop that runs the covers (Home, the Library) calls this once a frame; true when it went HOME.
static bool home_pending;
PSX3D_COLD bool covers_wait_home(void)
{
 if (aptCheckHomePressRejected()) home_pending = true;
 return home_pending;
}
bool covers_home_frame(void)
{
	aptSetHomeAllowed(!home_pending && !covers_busy());
	if (aptCheckHomePressRejected()) home_pending = true;
	if (!home_pending || !covers_stop()) return false;
	home_pending = false;
	aptSetHomeAllowed(true);
	aptJumpToHomeMenu();
	covers_resume();
	return true;
}

BB_MENU_CODE int covers_arriving(int game)
{
	if (sw_nocovers || sw_nonet || !covers_core || __atomic_load_n(&covers_core->offline_now, __ATOMIC_RELAXED) ||
	    osGetTime() < __atomic_load_n(&covers_net_retry_at, __ATOMIC_RELAXED))
		return 0;
	int wait = 0;
	covers_lock();
	for (int i = 0; i < SLOTS; i++)
		if (covers_slots[i].game == game && !covers_slots[i].cache_only &&
		    (covers_slots[i].state == 1 || covers_slots[i].state == 5)) {
			wait = cover_wait_phase(osGetTime());
			break;
		}
	LightLock_Unlock(&covers_list_lock);
	return wait;
}

// the network did not answer at all (no Wi-Fi, no route): the one note, once; a picture clears it
BB_MENU_CODE void covers_offline_note(void)
{
	if (!covers_core)
		return;
	__atomic_store_n(&covers_core->offline_now, true, __ATOMIC_RELAXED);
	int unseen = 0;
	__atomic_compare_exchange_n(&covers_core->offline_frames, &unseen, COVER_OFFLINE_FRAMES,
	                            false, __ATOMIC_RELAXED, __ATOMIC_RELAXED);
}
BB_MENU_CODE void covers_online_note(void)
{
	if (covers_core)
		__atomic_store_n(&covers_core->offline_now, false, __ATOMIC_RELAXED);
}
BB_MENU_CODE int covers_offline_frames(void)
{
	if (!covers_core)
		return 0;
	int frames = __atomic_load_n(&covers_core->offline_frames, __ATOMIC_RELAXED);
	while (frames > 0)
		if (__atomic_compare_exchange_n(&covers_core->offline_frames, &frames, frames == 1 ? -1 : frames - 1,
		                                false, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
			return frames;
	return 0;
}

// The games whose covers the shelf will want, nearest the selection first (the selected shelf outward, then the
// others): the lanes fetch what is missing in this order while nothing on screen waits. Cheap when unchanged.
void covers_hint(const int *games, int n, unsigned key)
{
	if (sw_nocovers || library_changes || n < 0 || !covers_core)
		return;
	covers_lock();
	covers_core->hint_key = key;
	covers_core->hint_key_set = true;
	covers_hint_set(games, n);
	LightLock_Unlock(&covers_list_lock);
}

// true: the shelf's wish list must be built and sent again (its key changed, or the library did): the shelf
// computes a key from what decides the order (shelf, selection, level, how the boxes lie)
bool covers_hint_stale(unsigned key)
{
	if (sw_nocovers || library_changes || !covers_core)
		return false;
	covers_lock();
	bool stale = !covers_core->hint_key_set || covers_core->hint_key != key;
	LightLock_Unlock(&covers_list_lock);
	return stale;
}

// a new UI frame: covers_get calls from now on rank from the selection out
void covers_focus(int game)
{
	if (sw_nocovers)
		return;
	covers_lock();
	covers_focus_game = game;
	frame_base = covers_use_clock + 1;
	LightLock_Unlock(&covers_list_lock);
	LightEvent_Signal(&covers_wake);
	LightEvent_Signal(&covers_wake);
}

// A game needs the GPU memory: drop the cover textures (about 4 MB). Covers
// come back from their cache files on return to the library. The New 3DS
// keeps pixels that were decoded but not uploaded yet; the Old 3DS needs
// that heap for emulation too.
// Call with no GPU frame using them in flight.
// Decoded covers (COVER_PACK_BYTES each) wait for their upload in a fixed pool: one block of linear memory, bought when the
// first cover comes and given back when the lanes are done for the game. They used to be 128 KB heap blocks made and freed
// by every lane for every cover: in the middle of the Old 3DS's small heap, where they cut holes the game's own memory
// could not use. More than the pool holds (or no linear memory) falls back to the heap, so nothing waits on it.
BB_MENU_CODE u8 *covers_buf_alloc(void)
{
	u8 *p = NULL;
	if (covers_core) {
		LightLock_Lock(&covers_core->pool_lock);
		if (!covers_core->pool)
#ifdef __3DS__
			covers_core->pool = linearAlloc((size_t)COVER_POOL_N * COVER_PACK_BYTES);
#else
			covers_core->pool = malloc((size_t)COVER_POOL_N * COVER_PACK_BYTES);
#endif
		for (int i = 0; covers_core->pool && i < COVER_POOL_N && !p; i++)
			if (!covers_core->pool_used[i]) {
				covers_core->pool_used[i] = 1;
				p = covers_core->pool + (size_t)i * COVER_PACK_BYTES;
			}
		LightLock_Unlock(&covers_core->pool_lock);
	}
	return p ? p : malloc(COVER_PACK_BYTES);
}

BB_MENU_CODE void covers_buf_free(u8 *p)
{
	if (!p)
		return;
	if (covers_core) {
		LightLock_Lock(&covers_core->pool_lock);
		u8 *base = covers_core->pool;
		if (base && p >= base && p < base + (size_t)COVER_POOL_N * COVER_PACK_BYTES) {
			covers_core->pool_used[(size_t)(p - base) / COVER_PACK_BYTES] = 0;
			LightLock_Unlock(&covers_core->pool_lock);
			return;
		}
		LightLock_Unlock(&covers_core->pool_lock);
	}
	free(p);
}

// the pool goes back when no buffer of it is in use (a game starts: the lanes are stopped, the buffers freed)
BB_MENU_CODE void covers_pool_trim(void)
{
	if (!covers_core)
		return;
	LightLock_Lock(&covers_core->pool_lock);
	bool used = false;
	for (int i = 0; i < COVER_POOL_N; i++)
		used |= covers_core->pool_used[i] != 0;
	if (covers_core->pool && !used) {
#ifdef __3DS__
		linearFree(covers_core->pool);
#else
		free(covers_core->pool);
#endif
		covers_core->pool = NULL;
	}
	LightLock_Unlock(&covers_core->pool_lock);
}

BB_MENU_CODE void covers_return_offered(void)
{
	if (!covers_core || covers_core->offers_ready) return;
	__atomic_store_n(&covers_core->offers_ready, true, __ATOMIC_RELEASE);
	for (int i = 0; i < COVER_LANES; i++) LightEvent_Signal(&covers_wake);   // one per lane (a signal wakes one)
}

BB_MENU_CODE bool covers_return_waits(void) { return covers_core && __atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE); }

BB_MENU_CODE void covers_priming(bool on)
{
	if (!covers_core) return;
	if (on && !__atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE)) __atomic_store_n(&covers_core->offers_ready, false, __ATOMIC_RELEASE);
	__atomic_store_n(&covers_core->priming, on, __ATOMIC_RELEASE);
	if (!on) {
		covers_core->priming_sys = NULL;
		for (int i = 0; i < COVER_LANES; i++) LightEvent_Signal(&covers_wake);   // the background work held meanwhile
	}
}

BB_MENU_CODE void covers_release_gpu(void)
{
	if (sw_nocovers || !initialized || !covers_core)
		return;
	// Completing an open library transaction during core entry must leave its workers paused.
	library_was_paused = true;
	try_was_paused = true;
	covers_lock();
	gpu_generation++;
	covers_priming(false);   // a covered return left before its reveal must not hold the lanes through the game
	memset(covers_core->color_want, 0, sizeof(covers_core->color_want));
	if (!covers_core->gpu_released) covers_spine_keep();   // PlayStation releases twice (the menu, then its video)
	covers_core->gpu_released = true;
	covers_spine_clear();
	const u8 *pool = covers_core->pool;
	size_t pool_bytes = (size_t)COVER_POOL_N * COVER_PACK_BYTES;
	for (int i = 0, n = SLOTS; i < n; i++) {
		slot_t *s = &covers_slots[i];
		if (s->tex_ok)
			C3D_TexDelete(&s->tex);
		s->tex_ok = false;
		s->shown = false;
		s->upgrading = false;
		s->lowres = false;
		bool pooled = pool && s->pixels >= pool && s->pixels < pool + pool_bytes;
		if (!g_new3ds || pooled) {
			covers_buf_free(s->pixels);
			s->pixels = NULL;
			s->retry_at = 0;
			s->state = s->game >= 0 ? 1 : 0;
		}
		if (s->state == 3)
			s->state = 1; // the reload finds that out again
	}
	for (int i = 0; i < TSLOTS; i++) {
		if (covers_tslots[i].tex_ok)
			C3D_TexDelete(&covers_tslots[i].tex);
		covers_tslots[i].tex_ok = false;
		covers_tslots[i].game = -1;
	}
	covers_own_pngs_ok = false;  // and the player's PNGs looked for again
	own_png_dirs_clear_locked();
	free(covers_own_pngs);   // listed again after the game: a list made during a return must not ride through it
	covers_own_pngs = NULL;
	covers_nown_pngs = 0;
	LightLock_Unlock(&covers_list_lock);
	// The small covers' memory (8 KiB a game, 1.6 MB for 200) goes to the game
	// too; they are read again in the library (one file). Unsaved new ones
	// are made again from the cache by the background fill.
	covers_thumbs_free();
	covers_lock();
	free(covers_thumb_tried);
	covers_thumb_tried = NULL;
	covers_thumb_tried_n = 0;
	// the shelf's wish list and the fill's memory go too: the shelf sends the list again when it is back
	covers_fill_free();
	covers_core->hint_key_set = false;
	LightLock_Unlock(&covers_list_lock);
	covers_lanes_stop_extra();   // and the lane threads, curl handles and TLS sessions (nothing may stay in the game's heap)
	covers_pool_trim();
}

BB_MENU_CODE unsigned covers_thumbs_made(void) { return __atomic_load_n(&covers_thumb_made, __ATOMIC_RELAXED); }


// List lock held: this game's one small cover was looked up for a waiting return.
static BB_MENU_CODE int color_want_of(int game)
{
	for (int i = 0; i < COLOR_WANTS; i++)
		if (covers_core->color_want[i].state && covers_core->color_want[i].game == game) return i;
	return -1;
}

BB_MENU_CODE int covers_small_known(int game)
{
	if (sw_nocovers) return 0;
	if (!initialized || covers_slow) return -1;
	cover_record scratch;
	covers_lock();
	int want = covers_thumbs_loaded ? -1 : color_want_of(game);
	if (!covers_thumbs_loaded && (want < 0 || covers_core->color_want[want].state != 3)) {
		LightLock_Unlock(&covers_list_lock);
		return -1;
	}
	const char *key = cover_release_key(game, &scratch);
	int known = key && covers_thumb_find(covers_name_hash(key)) >= 0;
	LightLock_Unlock(&covers_list_lock);
	return known;
}

BB_MENU_CODE bool covers_cached_art_ready(void)
{
	return sw_nocovers || !initialized || covers_slow || covers_thumbs_loaded;
}

// Menu thread: a spine's small cover is settled (the small covers are loaded, or, while a return waits, its own one
// was looked up). While a return waits, the first ask registers it: the lanes read that one record, not the file.
BB_MENU_CODE bool covers_small_settled(int game)
{
	if (covers_cached_art_ready()) return true;
	if (!covers_core || game < 0 || LightLock_TryLock(&covers_list_lock)) return false;
	int want = color_want_of(game);
	bool settled = want >= 0 && covers_core->color_want[want].state == 3;
	bool file_coming = covers_core->pack_want || covers_core->pack_need || covers_core->pack_read;   // its colour may be in it
	if (want < 0 && !file_coming && __atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE))
		for (int i = 0; i < COLOR_WANTS; i++)
			if (!covers_core->color_want[i].state) {
				covers_core->color_want[i].game = game;
				covers_core->color_want[i].state = 1;
				LightEvent_Signal(&covers_wake);
				break;
			}
	LightLock_Unlock(&covers_list_lock);
	return settled;
}

// Game launch only (bb_platform_release_menu, after the launch drain stopped the cover workers): a decoded
// system logo (up to 256 KiB) is made on the worker whenever the shelf first wants it, so it could land
// mid-heap and stay for the whole session. It is decoded again from its file on the next visit.
BB_MENU_CODE void covers_release_logos(void)
{
	if (sw_nocovers)
		return;
	covers_drop_shelf_art();
}

// Called only after the workers have drained. Numeric indexes belong to
// one published library; none may survive its replacement, even at equal size.
static void invalidate_library(void)
{
	covers_lock();
	covers_spine_invalidate();
	memset(covers_core->color_want, 0, sizeof(covers_core->color_want));   // game numbers of the old library
	for (int i = 0; i < SLOTS; i++) {
		covers_slots[i].game = -1;
		covers_slots[i].state = 0;
		covers_slots[i].shown = false;
		covers_slots[i].lowres = false;
		covers_slots[i].upgrading = false;
		covers_buf_free(covers_slots[i].pixels);
		covers_slots[i].pixels = NULL;
	}
	for (int i = 0; i < TSLOTS; i++)
		covers_tslots[i].game = -1;
	free(covers_thumb_tried);
	covers_thumb_tried = NULL;
	covers_thumb_tried_n = 0;
	covers_own_pngs_ok = false;   // the worker looks at the folder again
	own_png_dirs_clear_locked();
	covers_fill_reset();
	covers_core->hint_key_set = false;
	LightLock_Unlock(&covers_list_lock);
}

// A library mutation is a transaction on the UI thread. Drain first so no lane
// can take a new copy of a row or publish a result while the library changes.
// BreadBox keeps this transaction open across incremental import frames.
bool covers_library_begin(void)
{
	if (sw_nocovers || !initialized) return true;
	if (library_changes) { library_changes++; return true; }
	bool was_paused = covers_paused;
	if (!covers_stop_wait()) return false;
	library_changes++;
	library_was_paused = was_paused;
	invalidate_library();
	return true;
}

// A picture read without a stop of its own belongs to a cover lane and ends when the lanes pause. While the library is
// held they are drained and idle: then the reader is the holder itself (a HOME Menu shortcut's icon), and it needs the picture.
BB_MENU_CODE bool covers_lane_read_stopped(void)
{
	return covers_quit || (covers_paused && !__atomic_load_n(&library_changes, __ATOMIC_ACQUIRE));
}

// covers_library_begin without waiting: false while the worker is still in a job (a download or a decode:
// seconds on a cold card, the 2621 room froze 5.2 s on its first start). It is asked to stop and the caller
// asks again next frame; true is the same state covers_library_begin leaves (end it with covers_library_end).
bool covers_library_try_begin(void)
{
	if (sw_nocovers || !initialized) return true;
	if (library_changes) { library_changes++; return true; }
	if (!try_open) { try_open = true; try_was_paused = covers_paused; }
	if (!covers_stop()) return false;
	try_open = false;
	library_changes++;
	library_was_paused = try_was_paused;
	invalidate_library();
	return true;
}

void covers_library_end(void)
{
	if (sw_nocovers || !initialized || !library_changes) return;
	if (--library_changes) return;
	if (!library_was_paused) covers_resume();
}

// Game launch only (a system's release_menu, after the launch drain paused the covers): drop a library hold
// without covers_library_end's resume. The workers and the importer stay paused through the game; the menu
// resumes them on return as usual (covers_resume, which no longer sees an open hold).
BB_MENU_CODE void covers_library_end_launch(void)
{
	if (sw_nocovers || !initialized) return;
	library_was_paused = try_was_paused = true;   // a hold still open elsewhere must not resume either
	if (library_changes) library_changes--;
}

// A user rescan also forgets remembered database misses. It can be requested
// while covers are active, so use the same drain boundary as list replacement.
void covers_reset(void)
{
	if (sw_nocovers || !initialized) return;
	if (!covers_library_begin()) return;
	LightLock_Lock(&covers_state_lock);
	boxart_misses_clear();
	LightLock_Unlock(&covers_state_lock);
	covers_lock();   // a rescan forgets the kept shelf and the card listing too (the lanes are stopped)
	covers_spine_forget();
	covers_release_donors();
	LightLock_Unlock(&covers_list_lock);
	covers_spine_files_forget();
	covers_state_flush();
	covers_library_end();
}

// Token-gated developer diagnostics. No arbitrary SD reads; report only this
// subsystem's cache files and bounded slot/counter snapshots.
BB_MENU_CODE void covers_debug(char *out, size_t len, bool scan)
{
 room_pace_diagnostic();
	unsigned heap_used = 0, heap_arena = 0, linear_free = 0;
#ifdef __3DS__
	struct mallinfo mi = mallinfo();
	heap_used = mi.uordblks;
	heap_arena = mi.arena;
	linear_free = linearSpaceFree();
#endif
	int ready = 0, wanted = 0, textures = 0, pixels = 0, thumbs = 0, own_pngs = 0;
	// Two stat() calls per game on the card are far too slow to do on every report while lanes write to it (50-370 ms each on a
	// console): the main thread would stop for seconds. Only `covers scan` looks at the card; the report shows the last scan.
	if (scan && covers_core) {
		int missing = 0, cached = 0, invalid = 0, legacy = 0;
		for (int i = 0; i < library_count(); i++) {
			char path[PATH_LEN];
			struct stat st;
			covers_cache_path(library_get(i)->cover_key, ".cv2", path, sizeof(path));
			if (!stat(path, &st)) {
				if (st.st_size == CV2_BYTES) cached++;
				else invalid++;
				continue;
			}
			covers_legacy_path(library_get(i)->cover_key, ".bin", path, sizeof(path));
			if (stat(path, &st)) missing++;
			else if (st.st_size == COVER_LEGACY_SIZE * COVER_LEGACY_SIZE * 4) legacy++;
			else invalid++;
		}
		covers_core->scan_cached = cached;
		covers_core->scan_missing = missing;
		covers_core->scan_invalid = invalid;
		covers_core->scan_legacy = legacy;
		covers_core->scanned = true;
	}
	int cached = covers_core ? covers_core->scan_cached : 0, missing = covers_core ? covers_core->scan_missing : 0;
	int invalid = covers_core ? covers_core->scan_invalid : 0, legacy = covers_core ? covers_core->scan_legacy : 0;
	if (!sw_nocovers && covers_core) {
		covers_lock();
		for (int i = 0; i < SLOTS; i++) {
			ready += covers_slots[i].state == 3;
			wanted += covers_slots[i].state == 1;
			textures += covers_slots[i].tex_ok && covers_slots[i].shown;
			pixels += covers_slots[i].pixels != NULL;
		}
		thumbs = covers_nthumbs;
		own_pngs = covers_nown_pngs;
		LightLock_Unlock(&covers_list_lock);
	}
	// Transfer diagnostics are sampled independently. The worker uses its own result.
#define COVER_STAT(name) __atomic_load_n(&covers_##name, __ATOMIC_RELAXED)
	snprintf(out, len, "{\"ok\":true,\"gpu_generation\":%u,\"library_depth\":%u,\"textures\":%d,\"pixels\":%d,\"paused\":%s,\"busy\":%d,\"net_open\":%s,"
	         "\"attempts\":%u,\"downloaded\":%u,\"cache_hits\":%u,\"aborted\":%u,"
	         "\"failures\":%u,\"curl\":%d,\"http\":%ld,\"stop_ms\":%u,\"max_stop_ms\":%u,"
	         "\"ready\":%d,\"wanted\":%d,\"cached\":%d,\"missing\":%d,\"invalid_cache\":%d,"
	         "\"legacy\":%d,\"upgraded\":%u,\"miss_skips\":%u,\"other_names\":%u,\"uploads\":%u,\"upload_avg_us\":%u,\"upload_max_us\":%u,"
	         "\"frames\":%u,\"frame_avg_us\":%u,\"frame_max_us\":%u,\"frames_over_25ms\":%u,\"frames_over_40ms\":%u,"
	         "\"thumbs\":%d,\"thumbs_loaded\":%s,\"thumb_made\":%u,\"thumb_filled\":%u,\"thumb_load_ms\":%u,\"thumb_save_ms\":%u,\"own_pngs\":%d,\"fast\":%s,"
	         "\"over_100ms\":%u,\"gaps_over_1s\":%u,\"gap_max_us\":%u,\"scanned\":%s,"
	         "\"lanes\":%d,\"hint\":%d,\"heap_used\":%u,\"heap_arena\":%u,\"linear_free\":%u}",
	         gpu_generation, library_changes, textures, pixels, covers_paused ? "true" : "false", covers_busy_workers, covers_net_is_open() ? "true" : "false", COVER_STAT(attempts),
	         COVER_STAT(downloaded), COVER_STAT(cache_hits), COVER_STAT(aborted_count), COVER_STAT(failures), COVER_STAT(last_curl), COVER_STAT(last_http),
	         covers_stop_ms, covers_max_stop_ms, ready, wanted, cached, missing, invalid,
	         legacy, COVER_STAT(upgraded), COVER_STAT(miss_skips), COVER_STAT(other_names), uploads, uploads ? upload_total_us / uploads : 0, upload_max_us,
	         frames, frames ? (unsigned)(frame_total_us / frames) : 0, frame_max_us, frames_over_25ms, frames_over_40ms,
	         thumbs, covers_thumbs_loaded ? "true" : "false", COVER_STAT(thumb_made), COVER_STAT(thumb_filled),
	         COVER_STAT(thumb_load_ms), COVER_STAT(thumb_save_ms), own_pngs, covers_slow ? "false" : "true",
	         covers_core ? covers_core->frames_over_100ms : 0, covers_core ? covers_core->gaps_over_1s : 0, covers_core ? covers_core->gap_max_us : 0,
	         covers_core && covers_core->scanned ? "true" : "false",
	         covers_core ? covers_lane_count : 0, covers_core ? covers_hint_n : 0, heap_used, heap_arena, linear_free);
#undef COVER_STAT
}

// The release name the covers know a game by ("gba/Advance Wars (USA)"), copied for the spine's stock (spine_paper.c).
// Menu thread. false: none, or longer than `cap` (never shortened into another name).
BB_MENU_CODE bool covers_release_name(int game, char *out, size_t cap)
{
	if (!cap) return false;
	out[0] = 0;
	cover_record scratch;
	const char *key = cover_release_key(game, &scratch);
	if (!key || !*key) return false;
	size_t len = strlen(key);
	if (len >= cap) return false;
	memcpy(out, key, len + 1);
	return true;
}
