// The cover lanes and the background fill, with forced interleavings (no sleeps decide anything): which cover
// is fetched next, that one lane stays free for the cover the player waits for, and that Home, sleep, a
// game start and a library change find every lane stopped. Covers are cached files here: no network.
#define COVERS_THREADED
#define COVERS_CUSTOM_LIBRARY
#include "sdk.h"
#include "../../common/sd_mkdir.h"
#include <stdatomic.h>
#include <pthread.h>
static void svcSleepThread(long long ns) { usleep(ns / 1000); }
static atomic_bool hold_load, hold_publish;
static atomic_uint entered, loads, publishing, settled_logs;
static void log_printf(const char *fmt, ...)
{
 if (!strcmp(fmt, "covers: start #%d\n")) {
  atomic_fetch_add(&loads, 1);
  atomic_fetch_add(&entered, 1);
  while (atomic_load(&hold_load)) usleep(100);
 } else if (!strncmp(fmt, "covers: all settled", 19)) {
  atomic_fetch_add(&settled_logs, 1);
 } else if (atomic_load(&hold_publish) && !strcmp(fmt, "covers: #%d %s -> %s%s in %llums [%s%s]\n")) {
  va_list args;
  va_start(args, fmt);
  (void)va_arg(args, int);
  for (int i = 0; i < 3; i++) (void)va_arg(args, const char *);
  (void)va_arg(args, unsigned long long);
  const char *kind = va_arg(args, const char *);
  va_end(args);
  if (!strncmp(kind, "spine", 5)) {
   atomic_fetch_add(&publishing, 1);
   while (atomic_load(&hold_publish)) usleep(100);
  }
 }
}
static const game_t *library_get(int i);
static int lib_n;
static int library_count(void) { return lib_n; }
// every stat() the cover code makes is counted (the status report must not touch the card unless asked to)
static atomic_uint stat_calls, mount_attempts;
int __wrap_mkdir(const char *path, mode_t mode)
{
 if (!strcmp(path, "sdmc:")) atomic_fetch_add(&mount_attempts, 1);
 return test_sd_mkdir(path, mode);
}
static int counted_stat(const char *path, struct stat *st) { atomic_fetch_add(&stat_calls, 1); return (stat)(path, st); }
#define stat(path, st) counted_stat(path, st)
#include "implementation.h"
#include "../../../app/services/spine_recipe_load.c"
#include "../../../systems/ps1/ps1_spine_logos.h"
bool breadbox_import_pause(void) { return true; }
void breadbox_import_resume(void) {}
bool bb_update_installing(void) { return false; }
bool bb_update_committed(void) { return false; }
bool bb_update_net_busy(void) { return false; }
bool bb_update_net_stop(void) { return true; }
#define N 12
#define BASE 65536
#define CARTS (SPINE_LOGO_SLOTS + 8)
static char key[CARTS][64], title[CARTS][64], rom[CARTS][64];
static int order[CARTS], cart_n = N;
static game_t lib_game;
static char *row_group = NULL;   // a library row's scan-time group title (freed to NULL when the scan settles)
static const game_t *library_get(int i)
{
 if (i < 0 || i >= lib_n) return NULL;
 lib_game.cover_key = key[i]; lib_game.title = title[i]; lib_game.group = row_group;
 lib_game.ndiscs = 1; lib_game.discs[0] = rom[i];
 return &lib_game;
}
static bool cart_cover(int index, bb_cover_item *out)
{
 if (index < 0 || index >= cart_n) return false;
 int item = order[index];
 *out = (bb_cover_item){ .title = title[item], .key = key[item], .path = rom[item] };
 return true;
}
static const bb_spine_art cart_spine = { .prepare_cover_dir = true, .raw_first = true };
static int cart_count(void){return cart_n;}
static const bb_shell_ops cart_shell={.count=cart_count};
static const bb_system_t cart = { .shell=&cart_shell,.spine_art = &cart_spine, .id = "gba", .cover_db = "Nintendo - Game Boy Advance", .cover_item = cart_cover, .logo_url = "https://test.invalid/logo.png" };
/* The system whose games are the shell's own library rows (ids under 65536, bare keys). */
static const bb_spine_art row_spine = { .raw_first = true, .library_rows = true };
static bb_system_t rows = { .spine_art = &row_spine, .id = "rows", .cover_db = "Sony - PlayStation" };
const bb_system_t *const bb_systems[] = { &cart, &rows };
const unsigned bb_system_count = 2;
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t cap, bb_entry *e) { (void)s; (void)i; (void)p; (void)cap; (void)e; return false; }
const bb_system_t *bb_system_by_id(const char *id) { return !strcmp(id, "gba") ? &cart : NULL; }

// a logo decode and a state file write held at their start: the stop barrier must see both as busy lanes
static atomic_bool hold_decode, hold_save;
static atomic_uint decodes, saves;
uint32_t *__real_covers_mark_decode(const char *file, int max, int *w, int *h);
uint32_t *__wrap_covers_mark_decode(const char *file, int max, int *w, int *h)
{
 atomic_fetch_add(&decodes, 1);
 while (atomic_load(&hold_decode)) usleep(100);
 return __real_covers_mark_decode(file, max, w, h);
}
bool __real_boxart_misses_save(const char *path, const char *stamp);
bool __wrap_boxart_misses_save(const char *path, const char *stamp)
{
 atomic_fetch_add(&saves, 1);
 while (atomic_load(&hold_save)) usleep(100);
 return __real_boxart_misses_save(path, stamp);
}
static const unsigned char logo_png[] = {0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,0x00,0x00,0x00,0x01,0x00,0x00,0x00,0x01,0x08,0x06,0x00,0x00,0x00,0x1f,0x15,0xc4,0x89,0x00,0x00,0x00,0x0d,0x49,0x44,0x41,0x54,0x78,0x9c,0x63,0xf8,0xdf,0xc0,0xf0,0x1f,0x00,0x06,0x80,0x02,0x7f,0x10,0x4c,0x1b,0xe1,0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
static void *run_worker(void *arg) { covers_worker_main(arg); return NULL; }
// The main lane's card-listing and shelf-file jobs as lane_claim chooses and claims them, run on this thread.
static bool covers_spine_cards_job(void)
{
 covers_lock();
 bool mine = covers_job_allowed(JOB_CARD_LIST);
 if (mine) __atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
 LightLock_Unlock(&covers_list_lock);
 if (!mine) return false;
 spine_cards_scan();
 __atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
 return true;
}
static bool covers_spine_pack_job(void)
{
 covers_lock();
 cover_job job = spine_pack_wants_read() && covers_job_allowed(JOB_SHELF_READ) ? JOB_SHELF_READ :
                 spine_pack_wants_write() && covers_job_allowed(JOB_SHELF_WRITE) ? JOB_SHELF_WRITE : JOB_NONE;
 if (job != JOB_NONE) __atomic_add_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
 LightLock_Unlock(&covers_list_lock);
 if (job == JOB_SHELF_READ) spine_pack_read();
 if (job == JOB_SHELF_WRITE) spine_pack_write();
 if (job != JOB_NONE) __atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
 return job != JOB_NONE;
}

static void wait_for(bool (*cond)(void)) { u64 end = osGetTime() + 20000; while (!cond()) { assert(osGetTime() < end); usleep(200); } }
static unsigned want_entered;
static bool entered_reached(void) { return atomic_load(&entered) >= want_entered; }
static bool all_thumbs(void) { covers_lock(); int n = covers_nthumbs; LightLock_Unlock(&covers_list_lock); return n == N; }
static bool quiet(void) { return covers_busy_workers == 0; }
static int hints(int sel, int *ids)   // the shelf's order: the selection outward
{
 int n = 0;
 for (int o = 0; o < N; o++) for (int sd = 0; sd < 2; sd++) { int i = sel + (sd ? -o : o); if ((sd && !o) || i < 0 || i >= N) continue; ids[n++] = BASE + i; }
 return n;
}
static void set_hint(int sel)
{
 int ids[N], n = hints(sel, ids);
 covers_lock(); covers_hint_set(ids, n); LightLock_Unlock(&covers_list_lock);
}
static u64 hash_of(int g) { return covers_name_hash(key[g]); }

static int pick_fill(int lane)
{
 cover_record record;
 return covers_fill_pick(lane, &record);
}

static void check_collection_progress(void)
{
 char saved[sizeof(key[1])];
 strcpy(saved,key[1]);strcpy(key[1],key[0]);
 bool offline=sw_nonet;
 sw_nonet=true;
 covers_collection_start();
 covers_lock();
 int status;
 do status=pick_fill(0);while(status==-2);
 assert(status==-1);
 covers_collection_finish(hash_of(0),true,false,false);
 covers_collection_finish(hash_of(1),true,false,false);
 covers_collection_finish(hash_of(2),false,false,true);
 covers_collection_finish(hash_of(3),false,true,false);
 covers_collection_finish(hash_of(4),false,false,false);
 LightLock_Unlock(&covers_list_lock);
 bb_cover_totals totals;
 assert(covers_collection_progress(&totals));
 assert(totals.planned && totals.offline && totals.total==N-1);
 assert(totals.ready==1 && totals.missing==1 && totals.unverified==1);
 covers_lock();
 covers_collection_finish(hash_of(4),true,false,false);
 LightLock_Unlock(&covers_list_lock);
 assert(covers_collection_progress(&totals) && totals.ready==2 && !totals.unverified);
 covers_lock();
 covers_fill_reset();
 LightLock_Unlock(&covers_list_lock);
 strcpy(key[1],saved);sw_nonet=offline;
}

static void hold_next_spine(void)
{
 atomic_store(&publishing, 0);
 atomic_store(&hold_publish, true);
}
static bool spine_publishing(void) { return atomic_load(&publishing) != 0; }

static void prepare_spine(int offset)
{
 cover_record record;
 assert(cover_game(BASE + offset, &record));
 char file[PATH_LEN];
 snprintf(file, sizeof(file), BBP_SHELF_DIR "/gba/%016llx.slg3", (unsigned long long)disk_hash(&record));
 u8 pixels[128] = {0};
 spine_logo_pixels logo = { .data = pixels, .w = 1, .h = 1, .light = (u8)offset };
 assert(spine_logo_bytes(1, 1) == sizeof(pixels));
 assert(write_logo(file, &record, &logo));
 covers_lock(); cards_add(disk_hash(&record)); LightLock_Unlock(&covers_list_lock);   // as the app's own write does
}

static void check_collection_revisits_cache_claim(void)
{
 covers_collection_start();
 covers_lock();
 cover_record record;
 sw_nonet = true;
 while (covers_collection_pick(1, &record) == -2) {}
 sw_nonet = false;
 for (int i = 1; i < N; i++)
  covers_collection_finish(hash_of(i), true, false, false);
 covers_slots[0] = (slot_t){.game = BASE, .cache_only = true, .state = 1};
 lane_work neighbor = {.pick = 0, .game = BASE, .filled = -1, .key = hash_of(0)};
 claim_slot(&covers_lanes[0], &neighbor);
 assert(neighbor.pick == 0 && covers_inflight_has(hash_of(0)));
 assert(covers_collection_pick(1, &record) == -1);
 LightLock_Unlock(&covers_list_lock);

 /* A neighbor checks only the card. A cache miss still needs a download. */
 lane_do(&covers_lanes[0], JOB_COVER, &neighbor);
 covers_lock();
 assert(covers_collection_pick(1, &record) == BASE);
 atomic_store(&settled_logs, 0);
 covers_collection_finish(hash_of(0), true, false, false);
 assert(atomic_load(&settled_logs) == 1);
 covers_collection_finish(hash_of(0), true, false, false);
 assert(atomic_load(&settled_logs) == 1);
 covers_core->inflight[1] = 0;
 covers_slots[0] = (slot_t){.game = -1};
 covers_fill_reset();
 LightLock_Unlock(&covers_list_lock);
}

static bool visible_logo(int game, unsigned layout, unsigned frame)
{
 C3D_Tex *tex;
 Tex3DS_SubTexture sub;
 u8 light, publisher;
 bool lowres;
 return covers_spine_get(game, layout, frame, 0, &tex, &sub, &light, &publisher, &lowres) && tex;
}

static void *release_on_pause(void *unused)
{
 (void)unused;
 u64 end = osGetTime() + 20000;
 while (!covers_paused) { assert(osGetTime() < end); usleep(100); }
 assert(covers_busy_workers > 0);
 atomic_store(&hold_publish, false);
 return NULL;
}

static void check_spine_byte_budget(void)
{
 int previous = cart_n;
 cart_n = CARTS;
 size_t baseline = live_tex_bytes;
 assert(SPINE_LOGO_MAX_BYTES > 32u * 1024 && SPINE_LOGO_CACHE_BYTES == 34u * 32 * 1024);
 int limit = SPINE_LOGO_CACHE_BYTES / SPINE_LOGO_MAX_BYTES;
 for (int i = 0; i <= limit; i++) {
  covers_spine_offer(BASE + i, rom[i], 1, i + 1, 0);
  spine_slot_t *entry = find_slot(BASE + i, 1);
  assert(entry && entry->slot.state == 1);
  entry->slot.w = SPINE_LOGO_W;
  entry->slot.h = SPINE_LOGO_H;
  entry->slot.pixels = calloc(1, SPINE_LOGO_MAX_BYTES);
  assert(entry->slot.pixels);
  entry->slot.state = 2;
  covers_spine_upload();
  assert(visible_logo(BASE + i, 1, i + 1));
  assert(live_tex_bytes == baseline + covers_core->spine_bytes);
  assert(covers_core->spine_bytes <= SPINE_LOGO_CACHE_BYTES);
 }
 assert(!visible_logo(BASE, 1, limit + 1));
 covers_spine_clear();
 assert(live_tex_bytes == baseline && !covers_core->spine_bytes);
 cart_n = previous;
}

static void check_spine_identity(void)
{
 // A name or item changed between offer and claim: nothing is loaded.
 covers_spine_offer(BASE, rom[0], 1, 1, 0);
 int temp = order[0]; order[0] = order[1]; order[1] = temp;
 lane_work w;
 covers_lock();
 lane_claim(&covers_lanes[1], &w);
 assert(w.more && w.pick == -1 && covers_busy_workers == 0);
 LightLock_Unlock(&covers_list_lock);
 order[1] = order[0]; order[0] = temp;

 // Likewise, publication refuses a result whose row now names a different path.
 covers_spine_offer(BASE, rom[0], 1, 2, 0);
 covers_lock();
 lane_claim(&covers_lanes[1], &w);
 assert(w.pick >= SLOTS && covers_busy_workers == 1 && !strcmp(w.record.key, key[0]));
 order[0] = order[1];
 cover_t result = { .data = malloc(128), .w = 1, .h = 1 };
 assert(result.data);
 slot_done(&w, 1, true, false, &result);
 assert(result.data && cover_slot(w.pick)->state == 0);
 free(result.data);
 order[0] = temp;
 covers_busy_workers--;
 __atomic_store_n(&covers_lanes[1].on_fill, false, __ATOMIC_RELAXED);
 covers_spine_clear();
 LightLock_Unlock(&covers_list_lock);
}

static void check_spine_priority(void)
{
 int previous = cart_n;
 cart_n = CARTS;
 prepare_spine(0);
 for (int lanes = 2; lanes <= COVER_LANES; lanes++) {
  covers_lane_count = lanes;
  for (int i = 0; i < 18; i++)
   covers_spine_offer(BASE + i, rom[i], 1, 3, i);
  lane_work logos[COVER_LANES], cover;
  covers_lock();
  // When not priming, a player foreground cover (!cache_only) is claimed BEFORE spine cache reads.
  covers_slots[0] = (slot_t){.game = BASE, .state = 1, .last_used = covers_use_clock};
  lane_claim(&covers_lanes[0], &cover);
  assert(cover.pick == 0 && !cover.cache_only && covers_slots[0].state == 5 && covers_core->fg_jobs == 1);
  // The remaining lanes read spine logos in parallel alongside the foreground cover.
  for (int i = 0; i < lanes - 1; i++) {
   lane_claim(&covers_lanes[i + 1], &logos[i]);
   assert(logos[i].pick >= SLOTS && logos[i].cache_only && logos[i].game == BASE + i);
  }
  assert(covers_spine_loading() == lanes - 1);
  LightLock_Unlock(&covers_list_lock);

  unsigned requests = covers_attempts;
  for (int i = 0; i < lanes - 1; i++) {
   cover_t result = {0};
   bool retry;
   bool cached = covers_spine_load(&covers_lanes[i + 1], &logos[i].record, true, &retry, &result);
   assert(cached == (i == 0) && retry == !cached && covers_attempts == requests);
   covers_lock();
   slot_done(&logos[i], i + 1, cached, retry, &result);
   assert(!result.data && cover_slot(logos[i].pick)->state == (cached ? 2 : 1));
   covers_busy_workers--;
   LightLock_Unlock(&covers_list_lock);
  }

  covers_spine_upload();
  assert(visible_logo(BASE, 1, 3));
  covers_lock();
  lane_work next;
  lane_claim(&covers_lanes[1], &next);
  assert(next.pick >= SLOTS && next.cache_only && covers_core->fg_jobs == 1);
  cover_t none = {0};
  slot_done(&next, 1, false, false, &none);
  covers_busy_workers -= 2;
  covers_core->fg_jobs = 0;
  covers_core->inflight[0] = 0;
  covers_slots[0] = (slot_t){.game = -1};
  covers_spine_clear();
  LightLock_Unlock(&covers_list_lock);

  // Cache-only neighbor preloads still yield to spine cache reads, while spines keep one lane free for covers.
  for (int i = 0; i < 18; i++)
   covers_spine_offer(BASE + i, rom[i], 1, 3, i);
  covers_lock();
  covers_slots[0] = (slot_t){.game = BASE, .state = 1, .cache_only = true, .last_used = covers_use_clock};
  for (int i = 0; i < lanes - 1; i++) {
   lane_claim(&covers_lanes[i], &logos[i]);
   assert(logos[i].pick >= SLOTS && logos[i].cache_only && logos[i].game == BASE + i);
  }
  assert(covers_slots[0].state == 1 && covers_spine_loading() == lanes - 1);
  lane_claim(&covers_lanes[lanes - 1], &cover);
  assert(cover.pick == 0 && cover.cache_only && covers_slots[0].state == 5);
  for (int i = 0; i < lanes - 1; i++) {
   cover_t none2 = {0};
   slot_done(&logos[i], i, false, false, &none2);
  }
  covers_busy_workers -= lanes;
  covers_core->fg_jobs = 0;
  covers_core->inflight[lanes - 1] = 0;
  covers_slots[0] = (slot_t){.game = -1};
  covers_spine_clear();
  LightLock_Unlock(&covers_list_lock);
 }

 // Network spine work also leaves a lane for the foreground cover.
 covers_spine_offer(BASE, rom[0], 1, 4, 0);
 covers_lock();
 find_slot(BASE, 1)->slot.cache_only = false;
 lane_work download;
 bool listed = cards.listed;
 cards.listed = true;   // (lane 0 lists the card first otherwise: a reveal job)
 lane_claim(&covers_lanes[0], &download);
 cards.listed = listed;
 assert(download.pick >= SLOTS && !download.cache_only);
 LightLock_Unlock(&covers_list_lock);
 set_hint(5);
 covers_lock();
 assert(pick_fill(1) == BASE + 5);
 assert(pick_fill(2) == -1);
 cover_t none = {0};
 slot_done(&download, 0, false, false, &none);
 covers_busy_workers--;
 assert(pick_fill(2) == BASE + 6);
 covers_fill_finish(1, true, false);
 covers_fill_finish(2, true, false);
 __atomic_store_n(&covers_lanes[0].on_fill, false, __ATOMIC_RELAXED);
 covers_spine_clear();
 covers_fill_reset();
 LightLock_Unlock(&covers_list_lock);
 cart_n = previous;
}

static slot_t *stage_spine(int offset, unsigned layout, unsigned frame)
{
 int game = BASE + offset;
 prepare_spine(offset);
 covers_spine_offer(game, rom[offset], layout, frame, 0);
 cover_lane *lane = &covers_lanes[1];
 lane_work work;
 covers_lock();
 lane_claim(lane, &work);
 assert(work.pick >= SLOTS && work.game == game && covers_busy_workers == 1);
 slot_t *slot = cover_slot(work.pick);
 assert(slot->state == 5);
 LightLock_Unlock(&covers_list_lock);

 // A layout change while the slot is claimed keeps the claim and its identity.
 covers_spine_offer(game, rom[offset], layout + 1, frame + 1, 0);
 assert(!find_slot(game, layout) && find_slot(game, layout + 1) == cover_spine_slot(work.pick));
 assert(slot->state == 5);
 cover_t result = {0};
 bool retry;
 assert(covers_spine_load(lane, &work.record, work.cache_only, &retry, &result) && !retry);
 covers_lock();
 slot_done(&work, 1, true, false, &result);
 assert(!result.data && slot->state == 2 && slot->pixels);
 covers_busy_workers--;
 __atomic_store_n(&lane->on_fill, false, __ATOMIC_RELAXED);
 LightLock_Unlock(&covers_list_lock);
 return slot;
}

// opens of spine cache files (.slg3, .slg2, .slg2-none)
static unsigned slg_opens;
FILE *__real_fopen(const char *path, const char *mode);
FILE *__wrap_fopen(const char *path, const char *mode)
{
 if (strstr(path, ".slg")) slg_opens++;
 // the kept shelf is written from its block as it is: the block stays pinned (not freed, no heap image) meanwhile
 if (strstr(path, "spines.pk.tmp")) assert(covers_spine_kept && covers_spine_kept->write);
 return __real_fopen(path, mode);
}

// the order a rescan deletes a shelf file in: its .bak first (safe_recover would put it back in the file's place)
static int remove_seq, removed_bak_at, removed_file_at;
int __real_remove(const char *path);
int __wrap_remove(const char *path)
{
 size_t n = strlen(path);
 if (n > 4 && !strcmp(path + n - 4, ".bak") && strstr(path, "/rows/spines.pk")) removed_bak_at = ++remove_seq;
 else if (n > 9 && !strcmp(path + n - 9, "spines.pk") && strstr(path, "/rows/")) removed_file_at = ++remove_seq;
 return __real_remove(path);
}

// opendir during the spine listing: the lane counts as busy (a stop or a launch's drain waits for it)
static int scan_busy_checked;
DIR *__real_opendir(const char *path);
DIR *__wrap_opendir(const char *path)
{
 if (strstr(path, BBP_SHELF_DIR "/")) { assert(covers_busy_workers > 0); scan_busy_checked++; }
 return __real_opendir(path);
}

// A library row (cover id 0, the real range of the shell's own library) is offered, claimed, read from its cache
// and shown; its identity ignores the scan-time group, and a damaged or missing file never loads anything.
static void check_row_spines(void)
{
 int previous = lib_n;
 lib_n = 2;
 strcpy(key[0], "Row Game 00");
 strcpy(rom[0], "roms/Row Game 00.cue");
 strcpy(key[1], "Row Game 01");
 strcpy(rom[1], "roms/Row Game 01.cue");
 char group[] = "A Long Scan-Time Group Title (USA)";
 row_group = group;
 cover_record record;
 assert(cover_game(0, &record) && record.system == &rows && !record.group[0]);
 u64 scanning = disk_hash(&record);
 row_group = NULL;
 assert(cover_game(0, &record) && disk_hash(&record) == scanning);
 row_group = group;
 char file[PATH_LEN];
 snprintf(file, sizeof(file), BBP_SHELF_DIR "/rows/%016llx.slg3", (unsigned long long)scanning);
 u8 pixels[128] = {0};
 spine_logo_pixels logo = { .data = pixels, .w = 1, .h = 1, .light = 9 };
 mkdir(BBP_SHELF_DIR "/rows", 0777);
 assert(write_logo(file, &record, &logo));
 // The spine cache listed once a boot: which spines get a logo from the card before any was drawn. Before the
 // listing a spine's logo is not known (a return waits); the listing is a lane job a launch's drain waits for.
 assert(!spine_cards_listed() && covers_spine_on_card(0) == -1 && covers_spine_on_card(1) == -1);
 scan_busy_checked = 0;
 assert(covers_spine_cards_job() && scan_busy_checked && !covers_busy_workers);
 assert(spine_cards_listed() && covers_spine_on_card(0) == 1 && covers_spine_on_card(1) == 0);
 // More logos than the list holds: one not in it is not known (wait), never "no logo".
 cards.full = true;
 assert(covers_spine_on_card(1) == -1);
 cards.full = false;

 size_t baseline = live_tex_bytes;
 assert(covers_spine_due(0, 3) == 1);   // not asked for yet: a covered return waits for the card
 covers_spine_offer(0, rom[0], 3, 30, 0);
 assert(find_slot(0, 3) && covers_spine_due(0, 3) == 1);
 cover_lane *lane = &covers_lanes[1];
 lane_work work;
 covers_lock();
 lane_claim(lane, &work);
 assert(work.pick >= SLOTS && work.game == 0 && work.cache_only && work.record.system == &rows);
 LightLock_Unlock(&covers_list_lock);
 cover_t result = {0};
 bool retry;
 assert(covers_spine_load(lane, &work.record, work.cache_only, &retry, &result) && !retry && result.brightness == 9);
 covers_lock();
 slot_done(&work, 1, true, false, &result);
 assert(cover_slot(work.pick)->state == 2);
 covers_busy_workers--;
 __atomic_store_n(&lane->on_fill, false, __ATOMIC_RELAXED);
 LightLock_Unlock(&covers_list_lock);
 assert(covers_spine_due(0, 3) == 1);   // read, not uploaded yet
 covers_spine_upload();
 assert(visible_logo(0, 3, 30) && live_tex_bytes == baseline + spine_logo_bytes(1, 1));
 assert(covers_spine_due(0, 3) == 2);

 // A damaged cache file waits for the network; a remembered miss asks nothing.
 cover_record second;
 assert(cover_game(1, &second));
 // The finished listing says it has no logo file: no card open at all (each failed one cost ~120 ms on the White).
 unsigned opens = slg_opens;
 assert(!covers_spine_load(lane, &second, true, &retry, &result) && retry && !result.data && slg_opens == opens);
 snprintf(file, sizeof(file), BBP_SHELF_DIR "/rows/%016llx.slg3", (unsigned long long)disk_hash(&second));
 FILE *f = fopen(file, "wb");
 assert(f && fputs("SLG3 damaged", f) >= 0 && !fclose(f));
 assert(covers_spine_cards_job() && covers_spine_on_card(1) == 1);   // listed: its file is there
 covers_spine_offer(1, rom[1], 3, 31, 1);
 covers_lock();
 lane_claim(lane, &work);
 assert(work.game == 1 && work.cache_only);
 LightLock_Unlock(&covers_list_lock);
 assert(covers_spine_due(1, 3) == 1);   // being read from the card
 assert(!covers_spine_load(lane, &second, true, &retry, &result) && retry && !result.data);
 assert(covers_spine_on_card(1) == 0);   // found unusable at load: a return no longer waits for it
 covers_lock();
 slot_done(&work, 1, false, retry, &result);
 covers_busy_workers--;
 __atomic_store_n(&lane->on_fill, false, __ATOMIC_RELAXED);
 LightLock_Unlock(&covers_list_lock);
 assert(covers_spine_due(1, 3) == 0);   // only the network could bring it now: never waited for
 snprintf(file, sizeof(file), BBP_SHELF_DIR "/rows/%016llx.slg2-none", (unsigned long long)disk_hash(&second));
 remember_missing(file, &second, time(NULL));
 unsigned asks = covers_attempts;
 assert(!covers_spine_load(lane, &second, false, &retry, &result) && !retry && covers_attempts == asks);

 covers_spine_clear();
 assert(live_tex_bytes == baseline);
 cards.listed = false;   // later checks write cache files directly: back to "not listed" (every file read)
 cards.n = 0;
 row_group = NULL;
 lib_n = previous;
 for (int i = 0; i < 2; i++) {
  snprintf(key[i], sizeof key[i], "gba/Game %02d", i);
  snprintf(rom[i], sizeof rom[i], "roms/Game %02d.gba", i);
 }
}

// The shipped PlayStation (ps1_spine_logos.h): its library rows offer, read and decode no game logo.
static void check_ps1_shipped(void)
{
 rows.spine_art = PS1_SPINE_LOGOS ? &row_spine : NULL;
 int previous = lib_n;
 lib_n = 1;
 strcpy(key[0], "Row Game 00");
 strcpy(rom[0], "roms/Row Game 00.cue");
 cover_record record;
 assert(cover_game(0, &record) && !record.system);
 unsigned asks = covers_attempts;
 covers_spine_offer(0, rom[0], 7, 70, 0);
 assert(!find_slot(0, 7) && covers_attempts == asks);
 static const bb_shell_ops shell = {.setup_library_rows=true};
 rows.shell = &shell;
 assert(cover_game(0, &record) && record.system == &rows);
 covers_spine_offer(0, rom[0], 7, 70, 0);
 assert(find_slot(0, 7) && covers_attempts == asks);
 covers_spine_invalidate();
 rows.shell = NULL;
 rows.spine_art = &row_spine;
 lib_n = previous;
 snprintf(key[0], sizeof key[0], "gba/Game %02d", 0);
 snprintf(rom[0], sizeof rom[0], "roms/Game %02d.gba", 0);
}

// A game starts with a spine on screen: its logo is kept through the game (one block, not the heap) and the return
// takes it with no card read; the block goes once taken.
static int keep_cart_shelf(spine_kept_color *out, int cap, const struct bb_system **sys)
{
 (void)out; (void)cap;
 *sys = &cart;   // the cartridge shelf left for the game, no colour known
 return 0;
}
static void check_spine_kept(void)
{
 size_t baseline = live_tex_bytes;
 slot_t *slot = stage_spine(2, 11, 11);
 covers_spine_upload();
 assert(slot->state == 3 && slot->tex_ok);
 covers_lock();
 covers_spine_keep();   // no shelf left for a game (Home Continue): nothing kept
 assert(!covers_spine_kept);
 covers_core->pack_tried = ~0u;
 LightLock_Unlock(&covers_list_lock);
 slot = stage_spine(2, 11, 11);
 covers_spine_upload();
 assert(slot->state == 3 && slot->tex_ok);
 test_keep_colors = keep_cart_shelf;
 covers_lock();
 covers_spine_keep();
 covers_core->pack_tried = ~0u;   // (a game start lets each system's settled-shelf file be read back once)
 LightLock_Unlock(&covers_list_lock);
 covers_kept_shelf_seat();
 test_keep_colors = NULL;
 assert(covers_spine_kept && covers_spine_kept->n == 1 && !covers_core->spine_slots && live_tex_bytes == baseline);
 unsigned asks = covers_attempts, loads_before = atomic_load(&loads);
 covers_spine_offer(BASE + 2, rom[2], 12, 12, 0);
 spine_slot_t *back = find_slot(BASE + 2, 12);
 assert(back && back->slot.state == 2 && back->slot.pixels && back->slot.w == 1 && back->slot.h == 1);
 covers_spine_upload();
 assert(back->slot.state == 3 && visible_logo(BASE + 2, 12, 12) && covers_spine_kept && covers_spine_kept->write);
 assert(covers_attempts == asks && atomic_load(&loads) == loads_before);   // nothing read from the card
 // taken: it goes once its file is written (the main lane, after the game)
 char file[PATH_LEN];
 spine_kept_path("gba", file, sizeof(file));
 assert(covers_spine_pack_job());
 covers_lock();
 spine_kept_settle();
 LightLock_Unlock(&covers_list_lock);
 assert(!covers_spine_kept && !remove(file));
 covers_spine_clear();
 assert(live_tex_bytes == baseline);
}

// The kept block is made while the menu still holds its linear memory, so it lands between the menu's blocks; once the
// menu is released it sits in the middle of the free space (Old 3DS, 2026-12-01: 10.4 MB free, largest block 3.3 MB,
// the PlayStation renderer's 4 MB block refused, the game did not start). The end of the menu's release moves it to
// the lowest free address, for every system: all the free space is one run again, and the block is whole.
static void check_spine_kept_seat(void)
{
 size_t baseline = live_tex_bytes;
 slot_t *slot = stage_spine(2, 11, 11);
 covers_spine_upload();
 assert(slot->state == 3 && slot->tex_ok);
 covers_kept_shelf_seat();   // nothing kept: nothing to do
 assert(!covers_spine_kept && !covers_core->spine_kept_heap);
 test_pool_on = true;
 assert(!test_pool_blocks && test_pool_largest() == TEST_POOL_BYTES);
 // what stays for the app's life, with a hole between too small for the block
 void *fixed = test_pool_alloc(4096), *hole = test_pool_alloc(128), *fixed2 = test_pool_alloc(128);
 // the menu's own, filling linear memory but for a few hundred bytes (an Old 3DS Library: 270 K free of a block's 500 K)
 void *menu_low = test_pool_alloc(TEST_POOL_BYTES / 2), *menu_high = test_pool_alloc(test_pool_largest() - 128);
 assert(fixed && hole && fixed2 && menu_low && menu_high);
 test_pool_free(hole);
 test_keep_colors = keep_cart_shelf;
 covers_release_gpu();   // the menu's release keeps the shelf: on the heap only, no linear block yet
 test_keep_colors = NULL;
 spine_kept *heap = covers_core->spine_kept_heap;
 assert(heap && !test_pool_owns(heap) && !covers_spine_kept && heap->n == 1 && heap->logos == 1);
 size_t size = kept_head(heap->n) + heap->bytes, room = TEST_POOL_BYTES - 4096 - 128 - 128;
 assert(size > 128 && size < 4096 && test_pool_largest() < size);   // the Library full: no linear block could be made now
 unsigned char *before = malloc(size);
 memcpy(before, heap, size);
 test_pool_free(menu_low);   // the rest of the menu goes
 test_pool_free(menu_high);
 assert(test_pool_blocks == 2);
 covers_kept_shelf_seat();   // the end of the menu's release: its one linear block, at the low end
 spine_kept *k = covers_spine_kept;
 assert(k && (unsigned char *)k == (unsigned char *)menu_low && test_pool_blocks == 3 && !covers_core->spine_kept_heap);
 assert(test_pool_largest() == room - test_pool_block[2].size);   // one run, less the block
 assert(!memcmp(before, k, size));   // the same shelf, byte for byte
 assert(covers_spine_kept_for(&cart) && !covers_spine_kept_for(&rows) && !covers_spine_kept_for(NULL));   // its colours for that shelf's return
 covers_kept_shelf_seat();   // a launch right after another (no menu frame between, no new keep): it stays low
 assert(covers_spine_kept == k && test_pool_blocks == 3 && !covers_core->spine_kept_heap && !memcmp(before, k, size));
 // that launch with the menu back above it (its music and room reloaded between the games): the block stays at the start
 void *menu_again = test_pool_alloc(TEST_POOL_BYTES / 4);
 assert(menu_again && (unsigned char *)menu_again > (unsigned char *)k);
 test_pool_free(menu_again);
 covers_kept_shelf_seat();
 assert(covers_spine_kept == k && test_pool_blocks == 3);
 // no linear memory even at the end of the release: dropped (logged), nothing left on the heap or in the pool
 spine_kept *again = malloc(size);   // the same shelf for the failed-seat case below
 assert(again);
 memcpy(again, k, size);
 assert(covers_kept_shelf_release());
 assert(test_pool_largest() == room && !covers_spine_kept && !covers_kept_shelf_release());
 covers_lock();
 covers_core->spine_kept_heap = again;
 LightLock_Unlock(&covers_list_lock);
 void *full[12];
 int nfull = 0;
 while (test_pool_largest() && nfull < 12) full[nfull++] = test_pool_alloc(test_pool_largest());   // linear memory all taken
 covers_kept_shelf_seat();
 assert(!covers_spine_kept && !covers_core->spine_kept_heap);   // dropped; its heap copy freed (ASan: no leak)
 while (nfull) test_pool_free(full[--nfull]);
 assert(test_pool_blocks == 2);
 free(before);
 covers_lock();
 covers_core->gpu_released = false;   // the menu is back (covers_spine_upload's frame)
 covers_core->pack_tried = ~0u;
 covers_spine_kept_free();
 LightLock_Unlock(&covers_list_lock);
 test_pool_free(fixed);
 test_pool_free(fixed2);
 test_pool_on = false;
 assert(!test_pool_blocks && !covers_spine_kept && live_tex_bytes == baseline);
}

/* A drawing on an Old 3DS shelf: every finished logo may go (the screens draw the spines from the atlases), the
 * one drawn this frame too, never one being upgraded; all or nothing; the GPU drained first; painted spines do not ask
 * again until the drawing lets the memory go. */
static void check_spine_trim(void)
{
 size_t baseline = live_tex_bytes;
 slot_t *a = stage_spine(2, 11, 11);
 covers_spine_upload();
 slot_t *b = stage_spine(4, 11, 12);
 covers_spine_upload();
 slot_t *u = stage_spine(6, 11, 13);
 covers_spine_upload();
 assert(a->state == 3 && a->tex_ok && b->state == 3 && b->tex_ok && u->state == 3 && u->tex_ok);
 a->last_used = 5; b->last_used = 9; u->last_used = 1; covers_core->spine_frame = 9;   // b is drawn this frame (every visible one is)
 u->upgrading = true;   // its full-size logo is on the way: it stays
 size_t a_bytes = (size_t)a->tex.width * a->tex.height * 2u, b_bytes = (size_t)b->tex.width * b->tex.height * 2u;
 test_linear_base = 926 * 1024 + live_tex_bytes;   // 926K free, as on the Old with a shelf open
 assert(linearSpaceFree() == 926 * 1024 && !covers_spine_held());
 int idles = test_gpu_idles;
 assert(!covers_spine_trim(926 * 1024 + a_bytes + b_bytes + 1) && a->tex_ok && b->tex_ok && u->tex_ok);   // not enough even with all: none go
 assert(!covers_spine_held() && linearSpaceFree() == 926 * 1024 && test_gpu_idles == idles);   // nothing goes: no GPU wait either
 assert(covers_spine_trim(926 * 1024 + a_bytes + b_bytes) && !a->tex_ok && !b->tex_ok && u->tex_ok);   // the one drawn this frame too
 assert(linearSpaceFree() == 926 * 1024 + a_bytes + b_bytes && covers_spine_held() && test_gpu_idles > idles);
 assert(covers_spine_trim(0) && !covers_spine_held());   // the drawing let it go: the logos may come back
 u->upgrading = false;
 test_linear_base = (size_t)1 << 30;
 covers_core->spine_trimmed = true;   // a drawing holds the logos' memory
 covers_lock();
 covers_core->pack_tried = ~0u;
 covers_spine_clear();   // the logos released (a game start) while a drawing still held their memory: nothing to hold back now
 LightLock_Unlock(&covers_list_lock);
 assert(live_tex_bytes == baseline && !covers_spine_held());
 covers_core->spine_trimmed = true;
 assert(covers_spine_trim(0) && !covers_spine_held());   // let go with no logo list at all
}

// The shelf left for a game: its boxes' colours and logos kept in one block; after the game the main lane writes them
// to the system's file; a later session's first return (nothing kept: Home Continue) reads that file back with one open
// instead of one card read per spine. The file is rejected whole when damaged or of another version or system, and a
// logo the card listing no longer has is dropped while its colours stay.
static int keep_colors_fixture(spine_kept_color *out, int cap, const struct bb_system **sys)
{
 assert(cap >= 2);
 *sys = &cart;
 out[0] = (spine_kept_color){ covers_name_hash(key[3]), 0xff112233, 0xff445566, false, BASE + 3 };
 out[1] = (spine_kept_color){ covers_name_hash(key[5]), 0xff778899, 0xffaabbcc, false, BASE + 5 };   // no logo
 return 2;
}
static void write_bytes(const char *path, const u8 *data, size_t n)
{
 FILE *f = fopen(path, "wb");
 assert(f && fwrite(data, 1, n, f) == n && !fclose(f));
}
/* The lane side of a read-back runs on its own thread; this thread plays the frame start that makes the linear block
 * (only that part, so the block can be looked at before it is adopted). served: the block handed to the lane. */
static spine_kept *served;
static atomic_bool lane_done;
static void *pack_job_thread(void *arg) { *(bool *)arg = covers_spine_pack_job(); lane_done = true; return NULL; }
static void *read_thread(void *arg) { *(bool *)arg = spine_kept_read(&cart); lane_done = true; return NULL; }
static bool run_lane(void *(*fn)(void *))
{
 bool result = false;
 pthread_t t;
 lane_done = false;
 assert(!pthread_create(&t, NULL, fn, &result));
 for (bool done = false; !done;) {
  covers_lock();
  if (covers_core->pack_need && !covers_core->pack_block)
   served = covers_core->pack_block = malloc(covers_core->pack_need);
  LightLock_Unlock(&covers_list_lock);
  done = lane_done;
  if (done) break;   // (a handed-back block stays for read_back to see; the frame start would free it next)
  usleep(200);
 }
 assert(!pthread_join(t, NULL));
 return result;
}
static bool read_back(void)   // the lane's read; a rejected block goes back through pack_drop (freed at frame start)
{
 bool ok = run_lane(read_thread);
 covers_lock();
 assert(ok ? covers_core->pack_read == served && !covers_core->pack_drop : !covers_core->pack_read);
 free(covers_core->pack_drop);   // the frame start's part
 covers_core->pack_drop = NULL;
 LightLock_Unlock(&covers_list_lock);
 return ok;
}
// A block the lane handed back (pack_drop) is freed by the main thread only: the next read waits for that first.
static void check_drop_waits(const char *file, const u8 *bad, size_t n)
{
 write_bytes(file, bad, n);
 void *pending = malloc(8);
 covers_core->pack_drop = pending;
 bool result = false, asked = false;
 pthread_t t;
 lane_done = false;
 assert(!pthread_create(&t, NULL, read_thread, &result));
 for (int i = 0; i < 100; i++) {   // 20 ms: the lane must not ask for a block, nor free the pending one
  covers_lock(); asked |= covers_core->pack_need != 0; assert(covers_core->pack_drop == pending); LightLock_Unlock(&covers_list_lock);
  usleep(200);
 }
 covers_lock(); free(covers_core->pack_drop); covers_core->pack_drop = NULL; LightLock_Unlock(&covers_list_lock);
 for (bool done = false; !done;) {
  covers_lock();
  if (covers_core->pack_need && !covers_core->pack_block) served = covers_core->pack_block = malloc(covers_core->pack_need);
  LightLock_Unlock(&covers_list_lock);
  done = lane_done;
  usleep(200);
 }
 assert(!pthread_join(t, NULL) && !result && !asked && covers_core->pack_drop == served);
 covers_lock(); free(covers_core->pack_drop); covers_core->pack_drop = NULL; LightLock_Unlock(&covers_list_lock);
}
static void check_spine_pack(void)
{
 size_t baseline = live_tex_bytes;
 covers_spine_kept_free();
 covers_core->pack_tried = ~0u;
 slot_t *slot = stage_spine(3, 21, 21);
 covers_spine_upload();
 assert(slot->state == 3);
 test_keep_colors = keep_colors_fixture;
 covers_lock();
 covers_spine_keep();   // a game starts
 covers_core->pack_tried = ~0u;
 LightLock_Unlock(&covers_list_lock);
 covers_kept_shelf_seat();
 test_keep_colors = NULL;
 spine_kept *k = covers_spine_kept;
 assert(k && k->n == 2 && k->logos == 1 && k->write && k->sys == &cart);
 u32 color, accent;
 bool nocover;
 assert(covers_spine_kept_color(key[5], &color, &accent, &nocover) && color == 0xff778899 && accent == 0xffaabbcc && !nocover);
 // after the game: written once by the main lane (never on the launch path)
 char file[PATH_LEN];
 spine_kept_path("gba", file, sizeof(file));
 remove(file);
 covers_priming(true);   // not while a covered return waits: that file is for a later session
 assert(!covers_spine_pack_job() && k->write && access(file, F_OK));
 covers_priming(false);
 assert(covers_spine_pack_job() && !k->write && !access(file, F_OK) && !covers_busy_workers);
 assert(!covers_spine_pack_job());
 FILE *f = fopen(file, "rb");
 assert(f && !fseek(f, 0, SEEK_END));
 long len = ftell(f);
 assert(len > 0 && !fseek(f, 0, SEEK_SET));
 u8 *image = malloc(len);
 assert(image && fread(image, 1, len, f) == (size_t)len && !fclose(f));
 // a new session: nothing kept; the first return reads the file back once
 covers_lock();
 covers_spine_kept_free();
 covers_spine_clear();
 covers_core->pack_tried = 0;
 LightLock_Unlock(&covers_list_lock);
 // a covered return asks for its shelf's file before any spine is offered, once per game
 assert(!covers_core->pack_want);
 covers_spine_return(&cart);
 assert(covers_core->pack_want == &cart && (covers_core->pack_tried & 1u));
 covers_lock(); covers_core->pack_want = NULL; covers_core->pack_tried = 0; LightLock_Unlock(&covers_list_lock);
 unsigned opens = slg_opens;
 covers_spine_offer(BASE + 3, rom[3], 22, 200, 0);
 spine_slot_t *back = find_slot(BASE + 3, 22);
 assert(back && back->slot.state == 1 && covers_core->pack_want);
 int game;
 bool upgrade;
 covers_lock();
 assert(covers_spine_pick(&game, &upgrade, true, false) < 0);   // no per-spine card read while the file comes back
 LightLock_Unlock(&covers_list_lock);
 // the lane reads the file straight into a block the frame start made (the thread that owns the linear allocator):
 // no copy; that block itself is adopted at the next frame start and serves the waiting spine
 served = NULL;
 assert(run_lane(pack_job_thread) && !covers_core->pack_want && covers_core->pack_read == served && served && !covers_spine_kept);
 assert(back->slot.state == 1);
 covers_lock();
 assert(covers_spine_pick(&game, &upgrade, true, false) < 0);   // read, not adopted yet: still no per-spine read
 LightLock_Unlock(&covers_list_lock);
 covers_spine_upload();
 assert(covers_spine_kept == served && !covers_core->pack_read && slg_opens == opens);   // no logo file opened
 assert(!covers_spine_kept_for(&cart));   // a file read back is not the shelf kept at a launch: the return waits as before
 assert(back->slot.state == 3 && visible_logo(BASE + 3, 22, 200));
 assert(covers_spine_kept_color(key[5], &color, &accent, &nocover) && color == 0xff778899);
 assert(covers_spine_kept_color(key[3], &color, &accent, &nocover) && color == 0xff112233);
 // each damage or mismatch rejects the whole file
 const size_t head = sizeof(pack_head);
 u8 *bad = malloc(len + 1);
 assert(bad);
 check_drop_waits(file, image, len - 1);
 write_bytes(file, image, len - 1);   // truncated
 assert(!read_back());
 memcpy(bad, image, len); bad[len] = 0;
 write_bytes(file, bad, len + 1);   // a byte past the end
 assert(!read_back());
 memcpy(bad, image, len); ((pack_head *)bad)->version++;
 write_bytes(file, bad, len);   // another version
 assert(!read_back());
 memcpy(bad, image, len); ((pack_head *)bad)->magic ^= 1;
 write_bytes(file, bad, len);
 assert(!read_back());
 memcpy(bad, image, len); strcpy(((pack_head *)bad)->system, "gb");
 write_bytes(file, bad, len);   // another system's shelf
 assert(!read_back());
 memcpy(bad, image, len);
 spine_kept_entry *entries = (spine_kept_entry *)(bad + head);
 for (u32 i = 0; i < ((pack_head *)bad)->n; i++) if (entries[i].flags & SPINE_KEPT_LOGO) entries[i].offset = ((pack_head *)bad)->bytes;
 write_bytes(file, bad, len);   // a logo past the data
 assert(!read_back());
 // the card listing no longer has the logo: it is dropped, the colours stay
 write_bytes(file, image, len);
 bool listed = cards.listed;
 int had = cards.n;
 cards.listed = true;
 cards.n = 0;
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 assert(read_back());
 spine_kept *dropped = covers_core->pack_read;
 assert(dropped && dropped->logos == 0);
 for (int i = 0; i < dropped->n; i++) assert(!(dropped->e[i].flags & SPINE_KEPT_LOGO) && (dropped->e[i].flags & SPINE_KEPT_COLOR));
 cards.listed = listed;
 cards.n = had;
 free(bad);
 free(image);
 covers_lock();
 covers_spine_kept_free();   // also the read-back blocks
 assert(!covers_core->pack_read && !covers_core->pack_drop && !covers_core->pack_block);
 covers_spine_clear();
 covers_core->pack_tried = ~0u;   // the other checks read each spine's own file
 LightLock_Unlock(&covers_list_lock);
 assert(!remove(file) && live_tex_bytes == baseline);
}

// Another system's shelf left for a game: its folder may not exist yet (it is made), and a logo of a game of another
// system still uploaded is not kept with it.
static int keep_rows_fixture(spine_kept_color *out, int cap, const struct bb_system **sys)
{
 assert(cap >= 1);
 *sys = &rows;
 out[0] = (spine_kept_color){ 77, 0xff010203, 0xff040506, false, 999 };
 return 1;
}
static void check_spine_pack_other_system(void)
{
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 slot_t *slot = stage_spine(3, 23, 23);   // a cartridge game's logo on screen
 covers_spine_upload();
 assert(slot->state == 3);
 char dir[PATH_LEN], file[PATH_LEN];
 snprintf(dir, sizeof(dir), BBP_SHELF_DIR "/rows");
 spine_kept_path("rows", file, sizeof(file));
 remove(file);
 rmdir(dir);
 test_keep_colors = keep_rows_fixture;
 covers_lock();
 covers_spine_keep();
 covers_core->pack_tried = ~0u;
 LightLock_Unlock(&covers_list_lock);
 covers_kept_shelf_seat();
 test_keep_colors = NULL;
 spine_kept *k = covers_spine_kept;
 assert(k && k->n == 1 && k->logos == 0 && k->sys == &rows);   // the other system's logo stays out
 assert(covers_spine_pack_job() && !access(file, F_OK));
 assert(covers_kept_shelf_release() && !covers_spine_kept && !access(file, F_OK));
 /* An archive survives the launch retry and can be carried forward again. */
 test_keep_colors = keep_rows_fixture;
 covers_lock(); covers_spine_keep(); LightLock_Unlock(&covers_list_lock);
 test_keep_colors = NULL;
 covers_kept_shelf_seat();
 assert(covers_spine_pack_job() && !access(file, F_OK));
 // nothing asks for the block (Home): it still goes, 5 s after the first frame that could use it
 covers_lock();
 spine_kept_settle();
 assert(covers_spine_kept && covers_spine_kept->first_offer);
 covers_spine_kept->first_offer -= 6000;
 spine_kept_settle();
 assert(!covers_spine_kept);
 // a rescan (Hold Y) forgets the kept shelf, the card listing and the files (nothing from before it comes back)
 test_keep_colors = keep_rows_fixture;
 covers_spine_keep();
 test_keep_colors = NULL;
 covers_core->pack_tried = 1u << 1;
 LightLock_Unlock(&covers_list_lock);
 covers_kept_shelf_seat();
 assert(covers_spine_kept && !access(file, F_OK));
 cards.listed = true;
 removed_bak_at = removed_file_at = 0;
 covers_reset();
 assert(!covers_spine_kept && !cards.listed && covers_core->pack_tried == ~0u && access(file, F_OK));
 assert(removed_bak_at && removed_file_at > removed_bak_at);   // the .bak went first   // nor read back this game
 covers_lock(); covers_core->pack_tried = ~0u; covers_spine_clear(); LightLock_Unlock(&covers_list_lock);
 assert(!rmdir(dir));
}

// A shelf of 31 visible boxes, two with a logo: a box's colour (keyed as the shelf keys its boxes, not as the covers
// key a release) and its logo meet in one entry by game, so no logo is dropped at the 32-entry limit.
static int keep_many_fixture(spine_kept_color *out, int cap, const struct bb_system **sys)
{
 assert(cap >= 31);
 *sys = &cart;
 for (int i = 0; i < 31; i++)
  out[i] = (spine_kept_color){ covers_name_hash(title[i]), 0xff000000u | (u32)i, 0xff000000u, false, BASE + i };
 return 31;
}
static void check_keep_many(void)
{
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 slot_t *a = stage_spine(3, 40, 40);
 covers_spine_upload();
 slot_t *b = stage_spine(4, 40, 40);
 covers_spine_upload();
 assert(a->state == 3 && b->state == 3);
 test_keep_colors = keep_many_fixture;
 covers_lock();
 covers_spine_keep();
 LightLock_Unlock(&covers_list_lock);
 covers_kept_shelf_seat();
 covers_lock();
 covers_core->pack_tried = ~0u;
 test_keep_colors = NULL;
 assert(covers_spine_kept && covers_spine_kept->n == 31 && covers_spine_kept->logos == 2);
 covers_spine_kept_free();
 LightLock_Unlock(&covers_list_lock);
}

// A waiting return's spine without a colour: its one small cover is read from the card's file by key (a few reads,
// not the whole file); a game the file does not have is settled as "none".
static void check_color_one(void)
{
 covers_thumbs_free();
 covers_lock();
 for (int g = 0; g < 6; g++) {
  thumb_t *t = calloc(1, sizeof(*t));
  t->key = hash_of(g); t->w = t->h = 4;
  assert(covers_thumb_insert(t));
 }
 LightLock_Unlock(&covers_list_lock);
 thumbs_save();
 covers_thumbs_free();   // (also: not loaded)
 covers_lock();
 covers_core->color_want[0].game = BASE + 4; covers_core->color_want[0].state = 2;
 covers_core->color_want[1].game = BASE + 9; covers_core->color_want[1].state = 2;   // not in the file
 LightLock_Unlock(&covers_list_lock);
 color_one_read(0);
 color_one_read(1);
 covers_lock();
 assert(covers_nthumbs == 1 && covers_thumb_find(hash_of(4)) >= 0);
 assert(covers_core->color_want[0].state == 3 && covers_core->color_want[1].state == 3);
 LightLock_Unlock(&covers_list_lock);
 assert(covers_small_known(BASE + 4) == 1 && covers_small_known(BASE + 9) == 0 && covers_small_known(BASE + 5) == -1);
 Tex3DS_SubTexture sub;
 thumb_uploads_left = 2; pump_frame++;   // (a new frame and its upload budget)
 assert(covers_small(BASE + 4, &sub) && !covers_small(BASE + 5, &sub));   // drawn (its colour comes), the table still unread
 for (int i = 0; i < TSLOTS; i++) if (covers_tslots[i].tex_ok) { C3D_TexDelete(&covers_tslots[i].tex); covers_tslots[i].tex_ok = false; covers_tslots[i].game = -1; }
 // a pause in the middle of a lookup is not "no small cover": asked again
 covers_lock(); covers_core->color_want[2].game = BASE + 3; covers_core->color_want[2].state = 2; LightLock_Unlock(&covers_list_lock);
 covers_paused = true;
 color_one_read(2);
 covers_paused = false;
 assert(covers_core->color_want[2].state == 1);
 // a library change forgets the asked games (their numbers belong to the old library)
 assert(covers_library_begin());
 for (int i = 0; i < COLOR_WANTS; i++) assert(!covers_core->color_want[i].state);
 covers_library_end();
 // the returning shelf's file before any single small cover or the card listing
 // while a return waits and its shelf file is coming, a colourless box asks for nothing yet (the file may have it);
 // asks left from before the file are dropped when it is adopted
 covers_priming(true);
 covers_core->pack_want = &cart;
 assert(!covers_small_settled(BASE + 7) && color_want_of(BASE + 7) < 0);
 covers_core->pack_want = NULL;
 assert(!covers_small_settled(BASE + 7) && color_want_of(BASE + 7) >= 0);
 covers_lock();
 spine_kept *adopted = calloc(1, sizeof(*adopted));
 covers_core->pack_read = adopted;
 spine_kept_settle();
 assert(covers_spine_kept == adopted && color_want_of(BASE + 7) < 0);
 covers_spine_kept_free();
 LightLock_Unlock(&covers_list_lock);
 covers_priming(false);
 covers_lock();
 covers_core->color_want[0].game = BASE + 4; covers_core->color_want[0].state = 1;
 covers_core->pack_want = &cart;
 bool listed = cards.listed, paused = covers_paused;
 cards.listed = false; covers_paused = false;
 lane_work w;
 assert(lane_claim(&covers_lanes[1], &w) == JOB_NONE);
 assert(lane_claim(&covers_lanes[0], &w) == JOB_SHELF_READ);
 covers_busy_workers--;
 covers_core->pack_want = NULL;
 cards.listed = listed; covers_paused = paused;
 LightLock_Unlock(&covers_list_lock);
 covers_lock();
 memset(covers_core->color_want, 0, sizeof(covers_core->color_want));
 LightLock_Unlock(&covers_list_lock);
 covers_thumbs_free();
 covers_lock();
 covers_thumbs_loaded = covers_own_pngs_ok = true;
 LightLock_Unlock(&covers_list_lock);
 remove(THUMB_FILE);
}

// The Library left for Home with its shelf drawn: its file is written (a later session's Home Continue finds it),
// and the shelf keeps its textures meanwhile.
static void check_note_shelf(void)
{
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 slot_t *slot = stage_spine(3, 27, 27);
 covers_spine_upload();
 assert(slot->state == 3);
 char file[PATH_LEN];
 spine_kept_path("gba", file, sizeof(file));
 remove(file);
 test_keep_colors = keep_colors_fixture;
 covers_spine_note_shelf();
 test_keep_colors = NULL;
 assert(covers_spine_kept && covers_spine_kept->write && covers_spine_kept->logos == 1);
 assert(slot->state == 3 && slot->tex_ok);   // the shelf still draws its logos
 assert(covers_spine_pack_job() && !access(file, F_OK));
 covers_lock();
 covers_spine_kept->first_offer -= 6000;
 spine_kept_settle();
 assert(!covers_spine_kept);
 covers_spine_clear();
 covers_core->pack_tried = ~0u;
 LightLock_Unlock(&covers_list_lock);
 assert(!remove(file));
}

// A system whose folder cannot be made (a file stands in its place): the write fails once, is logged, and is dropped
// (no retry); a missing parent folder is made with it. A spine's logo is kept by the system its slot carries (at a
// launch the index is stopped: no lookup). A note written is gone at the next frame; a new note replaces a written one.
// A write never replaces a file holding more of the same shelf.
static int keep_rows_logo_fixture(spine_kept_color *out, int cap, const struct bb_system **sys)
{
 assert(cap >= 1);
 *sys = &cart;
 out[0] = (spine_kept_color){ covers_name_hash(title[3]), 0xff010203, 0xff040506, false, BASE + 3 };
 return 1;
}
static void check_shelf_file_life(void)
{
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 slot_t *slot = stage_spine(3, 29, 29);
 covers_spine_upload();
 assert(slot->state == 3);
 // the index stopped (a launch): the slot's own system still says the logo is this shelf's
 int previous = cart_n;
 cart_n = 0;
 test_keep_colors = keep_rows_logo_fixture;
 covers_spine_note_shelf();
 test_keep_colors = NULL;
 cart_n = previous;
 assert(covers_spine_kept && covers_spine_kept->logos == 1 && covers_spine_kept->note);
 char file[PATH_LEN];
 spine_kept_path("gba", file, sizeof(file));
 remove(file);
 assert(covers_spine_pack_job() && !access(file, F_OK));
 covers_lock();
 spine_kept_settle();   // written: the note goes at the next frame
 assert(!covers_spine_kept);
 LightLock_Unlock(&covers_list_lock);
 // the same shelf again with its logo not drawn: the fuller file on the card stays
 struct stat before; assert(!stat(file, &before));
 covers_lock(); covers_spine_clear(); LightLock_Unlock(&covers_list_lock);
 test_keep_colors = keep_rows_logo_fixture;
 covers_spine_note_shelf();
 test_keep_colors = NULL;
 assert(covers_spine_kept && covers_spine_kept->logos == 0);
 assert(covers_spine_pack_job());
 struct stat after; assert(!stat(file, &after) && after.st_size == before.st_size);
 shelf_scene_launch_settled = false;
 test_keep_colors = keep_rows_logo_fixture;
 covers_lock(); covers_spine_keep(); LightLock_Unlock(&covers_list_lock);
 test_keep_colors = NULL;
 covers_kept_shelf_seat();
 assert(covers_spine_kept && covers_spine_kept->launch && !covers_spine_kept->write);
 assert(!covers_spine_pack_job());
 assert(!stat(file, &after) && after.st_ino == before.st_ino);
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 shelf_scene_launch_settled = true;
 // a new note replaces one already written
 test_keep_colors = keep_rows_logo_fixture;
 covers_spine_note_shelf();
 test_keep_colors = NULL;
 assert(covers_spine_kept && covers_spine_kept->write);
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 assert(!remove(file));
 // a folder that cannot be made: one try, dropped; a missing parent is made
 char dir[PATH_LEN], deep[PATH_LEN];
 snprintf(dir, sizeof(dir), BBP_SHELF_DIR "/rows");
 spine_kept_path("rows", file, sizeof(file));
 remove(file); rmdir(dir);
 write_bytes(dir, (const u8 *)"x", 1);
 spine_kept *k = calloc(1, sizeof(*k) + sizeof(spine_kept_entry));
 k->n = 1; k->sys = &rows; k->write = true; k->e[0] = (spine_kept_entry){ .key = 77, .flags = SPINE_KEPT_COLOR };
 covers_lock(); covers_spine_kept = k; LightLock_Unlock(&covers_list_lock);
 assert(covers_spine_pack_job() && !k->write && access(file, F_OK) && !covers_spine_pack_job());
 assert(!remove(dir));
 snprintf(deep, sizeof(deep), COVER_DIR "/deep/er/file.pk");
 assert(covers_folder_for(deep));
 assert(covers_folder_for("/at-the-root.pk"));   // a root-level file: its folder is there
 assert(!__real_mkdir("sdmc:", 0700));
 assert(covers_folder_for("sdmc:/file.pk") && covers_folder_for("sdmc:/deep/er/file.pk"));
 assert(!atomic_load(&mount_attempts));
 assert(!rmdir("sdmc:/deep/er") && !rmdir("sdmc:/deep") && !rmdir("sdmc:"));
 assert(!rmdir(COVER_DIR "/deep/er") && !rmdir(COVER_DIR "/deep"));
 covers_lock(); covers_spine_kept_free(); covers_core->pack_tried = ~0u; covers_spine_clear(); covers_thumbs_loaded = covers_own_pngs_ok = true; LightLock_Unlock(&covers_list_lock);
}

// When is the file on the card kept instead of written: only when it holds more of this same shelf, entry by entry.
static spine_kept_entry fe(u64 key, bool colour, u32 color, bool logo, u64 id)
{
 return (spine_kept_entry){ .id = id, .key = key, .color = color, .w = 4, .h = 4,
                            .flags = (colour ? SPINE_KEPT_COLOR : 0) | (logo ? SPINE_KEPT_LOGO : 0) };
}
static void file_of(const char *path, const spine_kept_entry *e, int n, bool cut)
{
 u32 bytes = 0;
 spine_kept_entry w[SPINE_KEPT_MAX];
 for (int i = 0; i < n; i++) { w[i] = e[i]; if (w[i].flags & SPINE_KEPT_LOGO) { w[i].offset = bytes; bytes += spine_logo_bytes(4, 4); } }
 pack_head h = { PACK_MAGIC, PACK_VERSION, (u32)n, bytes, "gba" };
 FILE *f = fopen(path, "wb");
 assert(f && fwrite(&h, sizeof(h), 1, f) == 1 && fwrite(w, sizeof(*w), n, f) == (size_t)n);
 for (u32 i = 0; i < (cut ? bytes / 2 : bytes); i++) fputc(0, f);
 fclose(f);
}
static void check_fuller_rules(void)
{
 char file[PATH_LEN];
 spine_kept_path("gba", file, sizeof(file));
 spine_kept_entry disk[16], blk[16];
 // 12 on screen: the file has them plus 2 scrolled-off logos; the screen brings one new logo -> written
 for (int i = 0; i < 14; i++) disk[i] = fe(100 + i, true, 0xff000000u + i, i >= 12, 500 + i);
 file_of(file, disk, 14, false);
 for (int i = 0; i < 12; i++) blk[i] = fe(100 + i, true, 0xff000000u + i, i == 3, 500 + i);
 assert(!fuller_on_card(file, &cart, blk, 12));
 // one game removed (the file has 13, the block 12, nothing lost on those 12) -> written
 for (int i = 0; i < 13; i++) disk[i] = fe(100 + i, true, 0xff000000u + i, false, 0);
 file_of(file, disk, 13, false);
 for (int i = 0; i < 12; i++) blk[i] = fe(100 + i, true, 0xff000000u + i, false, 0);
 assert(!fuller_on_card(file, &cart, blk, 12));
 // a file of 12 colours, no logos vs a block of 11 colours and 11 logos: new logos -> written
 for (int i = 0; i < 12; i++) disk[i] = fe(100 + i, true, 0xff000000u + i, false, 0);
 file_of(file, disk, 12, false);
 for (int i = 0; i < 12; i++) blk[i] = fe(100 + i, i < 11, 0xff000000u + i, i < 11, 500 + i);
 assert(!fuller_on_card(file, &cart, blk, 12));
 // a file cut short is never kept
 for (int i = 0; i < 12; i++) disk[i] = fe(100 + i, true, 0xff000000u + i, true, 500 + i);
 file_of(file, disk, 12, true);
 for (int i = 0; i < 12; i++) blk[i] = fe(100 + i, true, 0xff000000u + i, i != 5, 500 + i);
 assert(!fuller_on_card(file, &cart, blk, 12));
 // the same shelf with one logo not loaded this time: the file is kept
 file_of(file, disk, 12, false);
 assert(fuller_on_card(file, &cart, blk, 12));
 // a box the file never had (a new game on the shelf), though one logo is not loaded: written
 blk[11] = fe(999, true, 0xff0000ffu, false, 0);
 assert(!fuller_on_card(file, &cart, blk, 12));
 blk[11] = fe(111, true, 0xff000000u + 11, true, 511);
 assert(fuller_on_card(file, &cart, blk, 12));
 // and a changed colour on any box is written
 blk[2].color ^= 1;
 assert(!fuller_on_card(file, &cart, blk, 12));
 assert(!remove(file));
}

// No shelf file during a waiting return, the card not listed yet: the next lane job is a colour read, not the listing.
static void check_no_file_colours_first(void)
{
 char file[PATH_LEN];
 spine_kept_path("gba", file, sizeof(file));
 remove(file);
 covers_lock(); covers_spine_kept_free(); LightLock_Unlock(&covers_list_lock);
 bool listed = cards.listed, paused = covers_paused;
 cards.listed = false;
 covers_thumbs_loaded = false;   // (the small covers not read yet: a colour comes from its one record)
 covers_priming(true);
 covers_core->priming_sys = &cart;
 covers_core->pack_tried = 0;
 covers_spine_return(&cart);
 covers_return_offered();   // the first registration pass (the colour asks held: the file could have them)
 assert(covers_spine_pack_job());   // no file
 assert(!covers_core->offers_ready);
 covers_lock();
 covers_paused = false;
 lane_work w;
 assert(lane_claim(&covers_lanes[0], &w) == JOB_NONE);   // nothing before the next registration pass
 LightLock_Unlock(&covers_list_lock);
 assert(!covers_small_settled(BASE + 4));   // the next pass asks for the colour
 covers_return_offered();
 covers_lock();
 cover_job job = lane_claim(&covers_lanes[0], &w);
 assert(job == JOB_COLOR_ONE);
 covers_core->color_want[w.color].state = 0;
 covers_busy_workers--;
 covers_paused = paused;
 cards.listed = listed;
 covers_thumbs_loaded = true;
 covers_core->pack_tried = ~0u;
 LightLock_Unlock(&covers_list_lock);
 covers_priming(false);
}

// PlayStation releases the menu's covers twice for one game (the menu, then its video): the shelf kept at the first
// survives the second; a menu frame after the game lets the next launch keep again.
static void check_double_release(void)
{
 slot_t *slot = stage_spine(3, 25, 25);
 covers_spine_upload();
 assert(slot->state == 3);
 test_keep_colors = keep_colors_fixture;
 covers_release_gpu();
 covers_kept_shelf_seat();   // the end of the menu's release: the kept shelf's linear block
 test_keep_colors = NULL;
 spine_kept *k = covers_spine_kept;
 assert(k && k->n == 2);
 covers_release_gpu();
 assert(covers_spine_kept == k);
 covers_spine_upload();
 assert(!covers_core->gpu_released);
 covers_lock();
 covers_spine_kept_free();
 covers_core->pack_tried = ~0u;
 covers_thumbs_loaded = covers_own_pngs_ok = true;   // (a release drops them; the checks after this expect them)
 LightLock_Unlock(&covers_list_lock);
}

// THE rule for a waiting return, over every job the lanes know: while a covered return waits, a lane claims only what
// the reveal waits for (the returning shelf's file, its mark from the card, its visible spines' logos from the card, a
// spine's one small cover, the card listing), in that order, with one lane and with two; when the return ends,
// background work comes back. Every job has a class (a job added without one fails here).
static const int reveal_rank[JOB_COUNT] = { [JOB_SHELF_READ] = 1, [JOB_MARK_CARD] = 2, [JOB_SPINE_CARD] = 3,
                                            [JOB_COLOR_ONE] = 4, [JOB_CARD_LIST] = 5 };
static void every_job_waiting(void)
{
 cards.listed = false;                                      // JOB_CARD_LIST
 covers_core->pack_want = &cart;                            // JOB_SHELF_READ
 spine_kept *k = calloc(1, sizeof(*k));                     // JOB_SHELF_WRITE
 k->write = true; k->sys = &cart; covers_spine_kept = k;
 covers_logos[0] = (covers_logo_state){ .wanted = true };   // JOB_MARK_CARD (not looked for on the card yet)
 covers_logos[1] = (covers_logo_state){ .wanted = true };   // another system's mark: not this return's work
 covers_core->color_want[0].game = BASE + 2; covers_core->color_want[0].state = 1;   // JOB_COLOR_ONE
 covers_thumbs_loaded = false;                              // JOB_SMALL_COVERS
 covers_slots[0] = (slot_t){ .game = BASE + 7, .state = 1, .last_used = covers_use_clock };   // JOB_COVER
 __atomic_store_n(&flush_due, 1, __ATOMIC_RELAXED);         // JOB_STATE_FLUSH
 { int ids[N], n = hints(5, ids); covers_hint_set(ids, n); }   // JOB_FILL (list lock held)
}
static void job_done(cover_job job, lane_work *w)   // what finishing each job changes, without doing it
{
 switch (job) {
 case JOB_SHELF_READ: covers_core->pack_want = NULL; break;
 case JOB_SHELF_WRITE: covers_spine_kept->write = false; break;
 case JOB_MARK_CARD: case JOB_MARK_NET: covers_logos[w->logo].loading = false; covers_logos[w->logo].wanted = false; break;
 case JOB_COLOR_ONE: covers_core->color_want[w->color].state = 3; break;
 case JOB_CARD_LIST: cards.listed = true; break;
 case JOB_SMALL_COVERS: covers_thumbs_loading = false; covers_thumbs_loaded = true; break;
 case JOB_STATE_FLUSH: __atomic_store_n(&flush_due, 0, __ATOMIC_RELAXED); break;
 case JOB_SPINE_CARD: case JOB_SPINE_NET: case JOB_COVER:
  cover_slot(w->pick)->state = 4; covers_core->inflight[0] = covers_core->inflight[1] = 0;
  if (job == JOB_COVER) covers_core->fg_jobs--;
  break;
 case JOB_FILL: covers_fill_finish(0, true, false); covers_fill_finish(1, true, false); break;
 default: break;
 }
 covers_busy_workers--;
}
static void check_lane_rule(void)
{
 for (int j = JOB_NONE + 1; j < JOB_COUNT; j++)
  assert(covers_job_class[j] == JOB_REVEAL || covers_job_class[j] == JOB_BACKGROUND);
 bool paused = covers_paused, nonet = sw_nonet;
 int lanes_before = covers_lane_count;
 sw_nonet = false;
 for (int lanes = 1; lanes <= 2; lanes++) {
  covers_lane_count = lanes;
  covers_lock();
  covers_spine_kept_free();
  every_job_waiting();
  LightLock_Unlock(&covers_list_lock);
  covers_spine_offer(BASE + 1, rom[1], 30, 30, 0);          // JOB_SPINE_CARD (cache-only offer)
  covers_spine_offer(BASE + 4, rom[4], 30, 30, 1);
  find_slot(BASE + 4, 30)->slot.cache_only = false;          // JOB_SPINE_NET
  // start-up / Home: no return waits: the background work runs (a player's cover, the small covers, the idle work)
  covers_lock();
  covers_paused = false;
  {
   lane_work w;
   cover_job first = lane_claim(&covers_lanes[0], &w);
   assert(covers_job_class[first] == JOB_REVEAL || covers_job_class[first] == JOB_BACKGROUND);
   assert(covers_job_allowed(JOB_COVER) == !covers_thumbs_loading && covers_job_allowed(JOB_SMALL_IDLE) == !covers_thumbs_loading);
   if (first == JOB_SMALL_COVERS) covers_thumbs_loading = false;
   if (first == JOB_MARK_CARD) covers_logos[w.logo].loading = false;
   if (first != JOB_NONE) covers_busy_workers--;
   assert(covers_job_allowed(JOB_COVER) && covers_job_allowed(JOB_SMALL_COVERS) && covers_job_allowed(JOB_DATA_PACK));
  }
  covers_paused = paused;
  LightLock_Unlock(&covers_list_lock);
  covers_priming(true);
  covers_core->priming_sys = &cart;
  covers_lock();
  covers_paused = false;   // (claims by hand, under the lock: no worker runs here)
  {   // before the return's first bake pass has asked for everything: only its file is read
   lane_work w;
   for (int l = lanes - 1; l >= 1; l--) assert(lane_claim(&covers_lanes[l], &w) == JOB_NONE);
   cover_job first = lane_claim(&covers_lanes[0], &w);
   assert(first == JOB_SHELF_READ);
   job_done(first, &w);
   assert(lane_claim(&covers_lanes[0], &w) == JOB_NONE);
   covers_core->pack_want = &cart;   // (the read again, for the ordered run below)
  }
  LightLock_Unlock(&covers_list_lock);
  covers_return_offered();
  covers_lock();
  int last[2] = {0}, claimed[JOB_COUNT] = {0};   // the order holds on each lane (they run side by side)
  for (int step = 0; step < 40; step++) {
   lane_work w;
   cover_job job = lane_claim(&covers_lanes[step % lanes], &w);
   if (job == JOB_NONE && !w.more) {
    if (step % lanes == lanes - 1) break;
    continue;
   }
   if (job == JOB_NONE) continue;
   assert(covers_job_class[job] == JOB_REVEAL && reveal_rank[job] >= last[step % lanes]);   // only the reveal's work, in order
   last[step % lanes] = reveal_rank[job];
   claimed[job]++;
   job_done(job, &w);
  }
  for (int j = JOB_NONE + 1; j < JOB_COUNT; j++)
   assert(covers_job_class[j] == JOB_REVEAL ? claimed[j] > 0 && covers_job_allowed(j) : !claimed[j] && !covers_job_allowed(j));
  assert(covers_logos[1].wanted && covers_spine_kept->write && !covers_thumbs_loaded && covers_slots[0].state == 1);
  // the reveal: the background work comes back (the shelf file's write first on the main lane)
  covers_paused = paused;
  LightLock_Unlock(&covers_list_lock);
  covers_priming(false);
  covers_lock();
  covers_paused = false;
  lane_work w;
  cover_job job;
  assert(covers_job_allowed(JOB_SMALL_IDLE) && covers_job_allowed(JOB_LANE_CLOSE));
  for (int step = 0; step < 40 && (job = lane_claim(&covers_lanes[0], &w)) != JOB_NONE; step++)
   job_done(job, &w);
  assert(!covers_logos[1].wanted && !covers_spine_kept->write && covers_thumbs_loaded);   // the held work ran
  covers_paused = paused;
  // put everything back
  covers_spine_kept_free();
  memset(covers_logos, 0, sizeof(covers_logos[0]) * 2);
  memset(covers_core->color_want, 0, sizeof(covers_core->color_want));
  covers_slots[0] = (slot_t){ .game = -1 };
  covers_thumbs_loaded = true;
  cards.listed = false;
  __atomic_store_n(&flush_due, 0, __ATOMIC_RELAXED);
  covers_spine_clear();
  covers_fill_reset();
  covers_core->fg_jobs = 0;
  assert(!covers_busy_workers);
  LightLock_Unlock(&covers_list_lock);
 }
 // the daily data pack check is not claimed during the network's backoff (it would skip at once and be claimed again,
 // the main lane spinning on the list lock: the 899114d70 boot stall)
 covers_lock();
 covers_paused = false;
 test_datapack_due = true;
 bool listed_before = cards.listed;
 cards.listed = true;
 {
  lane_work w;
  __atomic_store_n(&covers_net_retry_at, osGetTime() + 60000, __ATOMIC_RELAXED);
  assert(lane_claim(&covers_lanes[0], &w) == JOB_NONE);
  __atomic_store_n(&covers_net_retry_at, 0, __ATOMIC_RELAXED);
  assert(lane_claim(&covers_lanes[0], &w) == JOB_DATA_PACK);
  covers_datapack_claimed = false;
  covers_busy_workers--;
  /* Background storage migration beats JOB_CARD_LIST and JOB_SPINE_NET, yields to priming via
   * storage_migrate_stop(), resumes after PAUSED, defers on ERROR, and falls back to legacy .cv2. */
  test_storage_migration_pending = true;
  test_storage_migration_result = BB_STORAGE_DONE;
  covers_core->storage_migrate_tried = false;
  cards.listed = false;
  LightLock_Unlock(&covers_list_lock);
  covers_spine_offer(BASE + 4, rom[4], 30, 30, 1);
  find_slot(BASE + 4, 30)->slot.cache_only = false;          // JOB_SPINE_NET waiting
  covers_lock();
  assert(lane_claim(&covers_lanes[0], &w) == JOB_STORAGE_MIGRATE);
  covers_busy_workers--;
  if (covers_lane_count > 1) assert(lane_claim(&covers_lanes[1], &w) != JOB_SPINE_NET);
  /* Priming suppresses JOB_STORAGE_MIGRATE and triggers storage_migrate_stop(). */
  covers_core->priming = true;
  assert(!covers_job_allowed(JOB_STORAGE_MIGRATE));
  assert(storage_migrate_stop());
  unsigned stop_before = test_storage_stop_checks;
  LightLock_Unlock(&covers_list_lock);
  covers_storage_migrate_work();
  covers_lock();
  assert(test_storage_stop_checks == stop_before + 1);
  assert(!covers_core->storage_migrate_tried && test_storage_migration_pending);
  covers_core->priming = false;
  assert(!storage_migrate_stop());
  /* Explicit BB_STORAGE_PAUSED leaves migration eligible to resume. */
  test_storage_migration_result = BB_STORAGE_PAUSED;
  LightLock_Unlock(&covers_list_lock);
  covers_storage_migrate_work();
  covers_lock();
  assert(!covers_core->storage_migrate_tried && test_storage_migration_pending);
  assert(lane_claim(&covers_lanes[0], &w) == JOB_STORAGE_MIGRATE);
  covers_busy_workers--;
  /* BB_STORAGE_ERROR defers for this session (no spin loop) while keeping pending true for next boot. */
  cards.listed = true;
  test_storage_migration_result = BB_STORAGE_ERROR;
  LightLock_Unlock(&covers_list_lock);
  covers_storage_migrate_work();
  covers_lock();
  assert(covers_core->storage_migrate_tried && test_storage_migration_pending && cards.listed);
  {
   cover_job after_err = lane_claim(&covers_lanes[0], &w);
   assert(after_err != JOB_STORAGE_MIGRATE);
   if (after_err != JOB_NONE) job_done(after_err, &w);
  }
  /* Legacy .cv2 fallback while pending; disabled once migration completes. */
  {
   char legacy_cv2[PATH_LEN], new_cv2[PATH_LEN];
   snprintf(legacy_cv2, sizeof(legacy_cv2), "%s/pending-fallback.cv2", BBP_COVERS_DIR);
   snprintf(new_cv2, sizeof(new_cv2), "%s/pending-fallback.cv2", BBP_COVER_CACHE_DIR);
   remove(new_cv2);
   cover_t src = { .data = calloc(1, COVER_PACK_BYTES), .w = 64, .h = 64 };
   assert(src.data);
   write_cv2(legacy_cv2, &src);
   free(src.data);
   cover_t got = {0};
   assert(read_cv2_or_legacy("pending-fallback", new_cv2, &got) && got.w == 64 && got.h == 64);
   covers_buf_free(got.data);
   test_storage_migration_pending = false;
   assert(!read_cv2_or_legacy("pending-fallback", new_cv2, &got));
   remove(legacy_cv2);
  }
  /* BB_STORAGE_DONE completes migration and invalidates spine_card_state.listed so spines re-scan. */
  test_storage_migration_pending = true;
  test_storage_migration_result = BB_STORAGE_DONE;
  covers_core->storage_migrate_tried = false;
  cards.listed = true;
  LightLock_Unlock(&covers_list_lock);
  covers_storage_migrate_work();
  covers_lock();
  assert(!test_storage_migration_pending && covers_core->storage_migrate_tried && !cards.listed);
  covers_core->storage_migrate_tried = false;
  covers_spine_clear();
 }
 test_datapack_due = false;
 cards.listed = listed_before;
 covers_paused = paused;
 LightLock_Unlock(&covers_list_lock);
 // a return that ends any other way (left early, a launch, sleep): priming is off and the background is allowed again
 covers_priming(true);
 covers_paused = true;
 assert(!covers_job_allowed(JOB_SPINE_CARD));                // paused (sleep, a launch's drain): nothing
 covers_priming(false);
 covers_paused = false;
 assert(covers_job_allowed(JOB_COVER) && !covers_core->priming_sys);
 covers_paused = paused;
 covers_lane_count = lanes_before;
 sw_nonet = nonet;
}

// While a covered return waits, a player's cover does not take a lane.
static void check_priming(void)
{
 bool paused = covers_paused;
 covers_paused = false;
 for (int on = 1; on >= 0; on--) {   // priming: the waiting cover stays; without it the same claim takes it
  covers_lock();
  covers_slots[0] = (slot_t){ .game = BASE, .state = 1, .last_used = covers_use_clock };
  LightLock_Unlock(&covers_list_lock);
  covers_priming(on);
  lane_work w;
  covers_lock();
  lane_claim(&covers_lanes[1], &w);
  if (on)
   assert(w.pick < 0 && covers_slots[0].state == 1);
  else
   assert(w.pick == 0 && covers_slots[0].state != 1);
  if (w.pick >= 0) {   // hand the claim back as an abandoned lane would
   __atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
   __atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
   covers_core->inflight[1] = 0;
   covers_core->slot_lane[0] = -1;
  }
  covers_slots[0] = (slot_t){ .game = -1 };
  LightLock_Unlock(&covers_list_lock);
  covers_priming(false);
  assert(!covers_busy_workers);
 }
 // the small covers loading: no other cover either (their blocks come in one run)
 covers_lock();
 covers_slots[0] = (slot_t){ .game = BASE, .state = 1, .last_used = covers_use_clock };
 covers_thumbs_loading = true;
 lane_work w;
 lane_claim(&covers_lanes[1], &w);
 assert(w.pick < 0 && covers_slots[0].state == 1);
 covers_thumbs_loading = false;
 covers_slots[0] = (slot_t){ .game = -1 };
 LightLock_Unlock(&covers_list_lock);
 covers_paused = paused;
}

static void check_spine_textures(void)
{
 size_t baseline = live_tex_bytes;
 slot_t *slot = stage_spine(0, 5, 5);
 fail_rgba4_tex_init = true;
 covers_spine_upload();
 fail_rgba4_tex_init = false;
 assert(slot->state == 4 && !slot->pixels && !slot->tex_ok);
 assert(!visible_logo(BASE, 6, 6) && live_tex_bytes == baseline);

 slot = stage_spine(1, 7, 7);
 covers_spine_upload();
 size_t uploaded = baseline + spine_logo_bytes(1, 1);
 assert(slot->state == 3 && slot->tex_ok && live_tex_bytes == uploaded);
 assert(visible_logo(BASE + 1, 8, 8));
 void *pixels = slot->tex.data;
 covers_spine_offer(BASE + 1, rom[1], 9, 9, 0);
 assert(!visible_logo(BASE + 1, 8, 9) && visible_logo(BASE + 1, 9, 9));
 assert(slot->state == 3 && slot->tex.data == pixels && live_tex_bytes == uploaded);

 // A rebuild invalidates the lookup, preserving GPU storage until frame start.
 assert(covers_library_begin());
 assert(!visible_logo(BASE + 1, 9, 9) && !slot->state && slot->tex_ok);
 assert(slot->tex.data == pixels && live_tex_bytes == uploaded);
 covers_spine_upload();
 assert(!slot->tex_ok && !slot->tex.data && live_tex_bytes == baseline);
 covers_library_end();
 covers_lock();
 covers_spine_clear();
 LightLock_Unlock(&covers_list_lock);
}

static void stress_spine_transitions(void)
{
 covers_spine_kept_free();   // the releases above kept their shelf's logos: these offers must reach the lanes
 sw_nonet = true;                   // changed only while the cover lanes are paused and drained
 unsigned frame = 50, layout = 50;
 for (int i = 0; i < 36; i++) {
  prepare_spine(0);
  hold_next_spine();
  covers_spine_offer(BASE, rom[order[0]], layout, frame, 0);
  covers_resume();
  wait_for(spine_publishing);        // real lane, after the disk load but before the last shared result write
  if (i % 3 == 0) {
   assert(!covers_library_try_begin());
   atomic_store(&hold_publish, false);
   wait_for(quiet);
   assert(covers_library_try_begin());
   int swap = order[0]; order[0] = order[1]; order[1] = swap;
   cart_n = (i & 1) ? 1 : N;        // rebuild can also remove an item
   assert(!visible_logo(BASE, layout, frame));
   covers_library_end();
   covers_stop_wait();
  } else {
   pthread_t unlocker;
   assert(!pthread_create(&unlocker, NULL, release_on_pause, NULL));
   if (i % 3 == 1)
    on_apt(i & 1 ? APTHOOK_ONSUSPEND : APTHOOK_ONSLEEP, NULL);
   else
    assert(covers_stop_wait());
   assert(!pthread_join(unlocker, NULL));
   assert(covers_paused && covers_busy_workers == 0);
   size_t baseline = live_tex_bytes;
   covers_spine_upload();
   assert(visible_logo(BASE, layout, frame) && live_tex_bytes == baseline + spine_logo_bytes(1, 1));
   if (i % 3 == 1)
    on_apt(i & 1 ? APTHOOK_ONRESTORE : APTHOOK_ONWAKEUP, NULL);
   covers_stop_wait();
   covers_release_gpu();
   covers_spine_kept_free();   // this stress wants every offer on a lane, not the kept logos
   covers_core->pack_tried = ~0u;
   assert(!covers_core->spine_slots && live_tex_bytes == baseline);
  }
  ++layout;
  ++frame;
 }
 cart_n = CARTS;
 size_t baseline = live_tex_bytes;
 // Exceed the texture capacity by moving the view. Eviction frees its texture before loading the next.
 for (int i = 0; i < CARTS; i++) {
  prepare_spine(i);
  covers_spine_offer(BASE + i, rom[order[i]], layout, ++frame, 0);
  covers_resume();
  u64 deadline = osGetTime() + 20000;
  while (!visible_logo(BASE + i, layout, frame)) {
   assert(osGetTime() < deadline);
   covers_spine_upload();
   usleep(250);
  }
  assert(covers_stop_wait());
  assert(live_tex_bytes <= baseline + SPINE_LOGO_SLOTS * spine_logo_bytes(1, 1));
 }
 assert(!visible_logo(BASE, layout, frame));
 assert(live_tex_bytes == baseline + SPINE_LOGO_SLOTS * spine_logo_bytes(1, 1));
 covers_priming(true);   // a covered return left before its reveal: the launch clears it
 covers_release_gpu();
 assert(!covers_core->priming && !covers_core->spine_slots && live_tex_bytes == baseline);
}

static void check_spines_without_recipes(void)
{
 const char *names[] = {"ps1", "gba", "gb", "nes"};
 assert(!mkdir("romfs:", 0700));
 assert(!mkdir("romfs:/spines", 0700));
 FILE *recipes = fopen(BB_NES_SPINE_RECIPES, "wb");
 assert(recipes);
 assert(fputs("BBS1\nnes/A different game\t00000000 1 0 0 65535 65535 0 0 65535 65535 90 0 0\n", recipes) >= 0);
 assert(!fclose(recipes));
 bb_spine_recipe fixture;
 assert(bb_spine_recipe_read(BB_NES_SPINE_RECIPES, "nes/A different game", &fixture));
 for (unsigned i = 0; i < sizeof(names) / sizeof(*names); i++) {
  bb_system_t system = { .id = names[i], .spine_art = &cart_spine };
  cover_record item = { .system = &system };
  snprintf(item.key, sizeof(item.key), "%s/Studio control", names[i]);
  if (i == 0) strcpy(item.key, "Studio control (USA)");
  snprintf(item.path, sizeof(item.path), "roms/%s/Control", names[i]);
  char file[PATH_LEN];
  snprintf(file, sizeof(file), BBP_SPINE_LOGO_FMT, names[i], (unsigned long long)disk_hash(&item), ".slg3");
  u8 ink[128];
  for (unsigned p = 0; p < sizeof(ink); p++) ink[p] = (u8)(p * 13 + i * 17);
  spine_logo_pixels stored = { .data = ink, .w = 2, .h = 1, .light = 77, .publisher = 3 };
  covers_folder_for(file);
  assert(write_logo(file, &item, &stored));

  cover_t base, studio;
  bool base_retry, studio_retry;
  assert(covers_spine_load(&covers_lanes[0], &item, true, &base_retry, &base));
  assert(covers_studio_spine_load(&covers_lanes[0], &item, true, &studio_retry, &studio));
  assert(base_retry == studio_retry && base.lowres == studio.lowres);
  assert(base.w == studio.w && base.h == studio.h);
  assert(base.brightness == studio.brightness && base.publisher == studio.publisher);
  assert(!memcmp(base.data, studio.data, spine_logo_bytes(base.w, base.h)));
  free(base.data);
  free(studio.data);
  assert(!remove(file));
 }
 puts("PASS studio spine payloads: PlayStation, GBA, Game Boy and an NES game without a recipe match the base byte for byte");
}

static void check_transfer_limits(void)
{
 file_limits manifest = transfer_limits(APP_DATA_URL "manifest.json", true, false);
 file_limits section = transfer_limits(APP_DATA_URL "1/cheats-ps1.bbc", true, false);
 file_limits cover = transfer_limits("https://example.invalid/cover.png", false, false);
 file_limits background = transfer_limits("https://example.invalid/cover.png", false, true);
 assert(manifest.timeout == 30 && manifest.low_speed == 0);
 assert(section.timeout == 300 && section.low_speed == 1024);
 assert(cover.timeout == 30 && cover.low_speed == 0);
 assert(background.timeout == 600 && background.low_speed == 1);
}

int main(void)
{
 check_transfer_limits();
 for (int i = 0; i < CARTS; i++) {
  snprintf(key[i], sizeof key[i], "gba/Game %02d", i);
  snprintf(title[i], sizeof title[i], "Game %02d", i);
  snprintf(rom[i], sizeof rom[i], "roms/Game %02d.gba", i);
  order[i] = i;
 }
 covers_init();
 assert(!mkdir(BBP_SHELF_DIR, 0777));
 assert(!mkdir(BBP_SHELF_DIR "/gba", 0777));
 covers_lane_count = 3;
 covers_thumbs_loaded = covers_own_pngs_ok = true;
 covers_core->pack_tried = ~0u;   // no settled-shelf file read back unless a check asks for it
 covers_paused = false;
 check_spines_without_recipes();
 check_collection_progress();
 check_collection_revisits_cache_claim();
 check_spine_identity();
 check_spine_priority();
 check_spine_textures();
 check_spine_kept();
 check_spine_kept_seat();
 check_spine_trim();
 check_spine_pack();
 check_priming();
 check_spine_pack_other_system();
 check_double_release();
 check_note_shelf();
 check_shelf_file_life();
 check_fuller_rules();
 check_no_file_colours_first();
 check_lane_rule();
 check_keep_many();
 check_color_one();
 check_row_spines();
 check_ps1_shipped();
 check_spine_byte_budget();
 // ---- order, with the lanes driven by hand (fill_pick is what each lane calls)
 set_hint(5);   // 5 6 4 7 3 8 2 9 1 10 0 11
 covers_lock();
 assert(pick_fill(0) == BASE + 5);
 assert(pick_fill(1) == BASE + 6);
 assert(pick_fill(2) == -1);          // one lane stays free for the cover the player waits for
 covers_fill_finish(0, true, false);          // settled: never again this session
 // a small copy already made, a cover a slot waits on, a cover being fetched: all skipped
 thumb_t *t = calloc(1, sizeof *t); t->key = hash_of(7); t->w = t->h = 1;
 assert(covers_thumb_insert(t));
 covers_slots[3].game = BASE + 3; covers_slots[3].state = 1;
 assert(pick_fill(0) == -1);            // the player waits for a cover (slot 3): the fill keeps off the link and the card
 covers_use_clock = 1000;                      // (asked for long ago: not waiting any more, but the slot still owns that game)
 assert(pick_fill(0) == BASE + 4);
 covers_fill_finish(0, true, false);
 assert(pick_fill(0) == BASE + 8);     // 7 has its small copy, 3 is the slot's
 covers_slots[3].game = -1; covers_slots[3].state = 0;
 // a failed try (no answer): looked at again, but not at once
 covers_fill_finish(1, false, true);
 assert(fill->hold_until > osGetTime() && pick_fill(1) == -1);
 fill->hold_until = 0;
 assert(pick_fill(1) == BASE + 6);     // from the top again: the failed one is next
 covers_paused = true;
 covers_fill_finish(1, false, true);
 assert(!fill->hold_until);            // resuming after HOME need not wait through network backoff
 covers_paused = false;
 assert(pick_fill(1) == BASE + 6);
 // no network for now: nothing is started
 covers_net_retry_at = osGetTime() + 60000;
 covers_fill_finish(1, true, false);
 assert(pick_fill(1) == -1);
 covers_net_retry_at = 0;
 // a new wish list starts the pass over
 LightLock_Unlock(&covers_list_lock);
 set_hint(11);
 covers_lock();
 assert(pick_fill(1) == BASE + 11);    // 8 is still being fetched by lane 0: lane 1 is free to take another
 covers_fill_finish(1, true, false);
 assert(pick_fill(1) == BASE + 10);
 covers_fill_finish(1, true, false); covers_fill_finish(0, true, false);
 // everything looked at: nothing until the list changes
 for (;;) { int p = pick_fill(0); if (p == -2) continue; if (p < 0) break; covers_fill_finish(0, true, false); }
 assert(fill->exhausted && pick_fill(0) == -1);
 LightLock_Unlock(&covers_list_lock);
 covers_lock(); covers_fill_reset(); LightLock_Unlock(&covers_list_lock);
 assert(covers_hint_n == 0 && fill->ndone == 0);
 covers_thumbs_free();   // the dummy small copy

 // ---- two games with one cover key: one fetch, one cache file
 {
  char saved[64];
  snprintf(saved, sizeof saved, "%s", key[11]);
  snprintf(key[11], sizeof key[11], "%s", key[10]);
  covers_thumbs_loaded = true;
  set_hint(10);   // 10 11 9 ...
  covers_lock();
  assert(pick_fill(0) == BASE + 10);
  assert(pick_fill(1) == BASE + 9);               // 11 is the cover lane 0 is on
  covers_slots[5].game = BASE + 11; covers_slots[5].state = 1; covers_slots[5].last_used = covers_use_clock; covers_slots[5].rank = 0; covers_slots[5].retry_at = 0;
  { int g = -1; bool up; u64 k; assert(pick_slot(&g, &up, &k) == -1); }   // nor does a slot start on it
  covers_slots[5].game = -1; covers_slots[5].state = 0;
  covers_fill_finish(0, true, false); covers_fill_finish(1, true, false);
  for (;;) { int p = pick_fill(0); if (p == -2) continue; if (p < 0) break; assert(p != BASE + 11); covers_fill_finish(0, true, false); }   // settled by key
  LightLock_Unlock(&covers_list_lock);
  covers_lock(); covers_fill_reset(); LightLock_Unlock(&covers_list_lock);
  snprintf(key[11], sizeof key[11], "%s", saved);
 }
 // ---- thumbs.pk (the whole file) is not rewritten while lanes are bringing covers: once, when they are done
 {
  unsigned s0 = atomic_load(&saves);
  covers_thumbs_loaded = true; covers_thumbs_dirty = true; covers_thumbs_dirty_at = 0;
  covers_core->inflight[1] = 12345;                  // a lane is fetching
  assert(!thumbs_idle_work() && covers_thumbs_dirty);
  covers_core->inflight[1] = 0;
  assert(thumbs_idle_work() && !covers_thumbs_dirty);  // the batch is over: saved
  (void)s0;
 }
 // ---- the first connection is set up by one lane alone; the others follow once a picture came
 assert(first_gate_open(&covers_lanes[1]));          // the first to ask takes it
 assert(first_gate_open(&covers_lanes[1]) && !first_gate_open(&covers_lanes[0]) && !first_gate_open(&covers_lanes[2]));
 first_gate_done(&covers_lanes[0]);                  // not its to give back
 assert(!first_gate_open(&covers_lanes[0]));
 first_gate_done(&covers_lanes[1]);                  // its try is over (it found nothing): the next may go
 assert(first_gate_open(&covers_lanes[0]) && !first_gate_open(&covers_lanes[1]));
 source_state[1].up = true;                          // a picture came: everyone may
 assert(first_gate_open(&covers_lanes[1]) && first_gate_open(&covers_lanes[2]));
 first_gate_done(&covers_lanes[0]);
 source_state[1].up = false;
 // ---- the status report touches the card only on `covers scan` (two stat() per game made the console's main thread stop for
 // seconds while lanes wrote to the same card); long frames are counted, a gap of a second or more separately
 {
  char buf[2048];
  lib_n = 5;
  covers_stats_reset();
  atomic_store(&stat_calls, 0);
  covers_debug(buf, sizeof buf, false);
  assert(stat_calls == 0 && strstr(buf, "\"scanned\":false"));
  covers_debug(buf, sizeof buf, true);
  assert(stat_calls >= 5 && strstr(buf, "\"scanned\":true"));
  atomic_store(&stat_calls, 0);
  covers_debug(buf, sizeof buf, false);
  assert(stat_calls == 0 && strstr(buf, "\"scanned\":true"));
  covers_pump_in_frame();                       // the first only starts the clock
  usleep(150000); covers_pump_in_frame();       // a frame of 150 ms
  usleep(1100000); covers_pump_in_frame();      // a gap of a second or more
  covers_debug(buf, sizeof buf, false);
  assert(strstr(buf, "\"over_100ms\":1,") && strstr(buf, "\"gaps_over_1s\":1,") && !strstr(buf, "\"gap_max_us\":0,"));
  covers_stats_reset();
  covers_debug(buf, sizeof buf, false);
  assert(strstr(buf, "\"over_100ms\":0,") && strstr(buf, "\"gaps_over_1s\":0,"));
  lib_n = 0;
 }
 // ---- the state file: SD operations per cover. A whole-file replace is about six operations of 50-600 ms on a console and every
 // other file write waits behind them, so a fill that rewrote it every few seconds froze the Settings screen of the owner's New.
 // One minute of fill, a cover every 2 s with a miss noted each time: at most two writes; the end of the batch writes at once.
 {
  covers_thumbs_loaded = covers_own_pngs_ok = true;
  covers_paused = false;
  lib_n = 0;
  covers_lock(); covers_fill_reset(); LightLock_Unlock(&covers_list_lock);
  cover_lane *l0 = &covers_lanes[0];
  unsigned writes = 0, covers_done = 0;
  cards.listed = true;   // (the card listing is a reveal job lane 0 would take first)
  __atomic_store_n(&flush_due, 0, __ATOMIC_RELAXED);
  __atomic_store_n(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);          // another lane is on a cover all the time
  for (int step = 0; step < 30; step++) {
   state_later();                                                        // a finished cover noted a miss
   covers_done++;
   lane_work w;
   covers_lock(); lane_claim(l0, &w); LightLock_Unlock(&covers_list_lock);
   if (w.flush) { writes++; covers_state_flush(); __atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST); }
   test_clock_skew_ms += 2000;
  }
  unsigned ops = writes * 6;                                             // fopen tmp, stat, stat .bak, rename, rename, remove
  printf("state file: %u writes (%u SD operations) for %u covers\n", writes, ops, covers_done);
  assert(writes <= 2 && ops * 2 <= covers_done);                         // well under one operation per cover
  // the batch ends (no lane is on a cover, nothing left to start): written now, once
  __atomic_store_n(&covers_busy_workers, 0, __ATOMIC_SEQ_CST);
  state_later();
  lane_work w;
  covers_lock(); lane_claim(l0, &w); LightLock_Unlock(&covers_list_lock);
  assert(w.flush);
  covers_state_flush(); __atomic_sub_fetch(&covers_busy_workers, 1, __ATOMIC_SEQ_CST);
  covers_lock(); lane_claim(l0, &w); LightLock_Unlock(&covers_list_lock);
  assert(!w.flush);                                                      // nothing waits any more
  assert(__atomic_load_n(&covers_busy_workers, __ATOMIC_SEQ_CST) == 0);
 }
 // ---- the lanes for real: covers are cached files, the small copies are what the fill makes
 cover_t c = { .data = calloc(1, COVER_PACK_BYTES), .w = 8, .h = 8 };
 assert(c.data);
 for (int i = 0; i < N; i++) { char p[PATH_LEN]; covers_cache_path(key[i], ".cv2", p, sizeof p); write_cv2(p, &c); }
 free(c.data);
 pthread_t th[COVER_LANES];
 mkdir(LOGO_DIR, 0777);
 { char lp[128]; logo_path(bb_systems[0], ".png", lp, sizeof lp); FILE *lf = fopen(lp, "wb"); assert(lf && fwrite(logo_png, 1, sizeof logo_png, lf) == sizeof logo_png); fclose(lf); }
 // Lane 0's chores are claimed like a job: a stop that comes while a logo is decoded, or the state file written,
 // finds the lane busy (a decode or a write that ran unclaimed could meet the suspend, the game's start, an exit).
 covers_logos[0].have = covers_logos[0].wanted = true;   // (the shelf asks for it: before the lane runs)
 atomic_store(&hold_decode, true);
 assert(!pthread_create(&th[0], NULL, run_worker, (void *)(intptr_t)0));
 covers_resume();
 while (!atomic_load(&decodes)) usleep(100);                 // lane 0 is in the logo's decode
 assert(covers_busy_workers == 1 && covers_stop_pending() != NULL && covers_paused);
 atomic_store(&hold_decode, false);
 wait_for(quiet);
 assert(covers_stop_pending() == NULL && covers_logos[0].px);
 free(covers_logos[0].px); covers_logos[0].px = NULL;
 { unsigned s0 = atomic_load(&saves); flush_due = 1;       // the state file is due, but the lanes are stopped
   usleep(30000); assert(atomic_load(&saves) == s0);
   atomic_store(&hold_save, true);
   covers_resume();
   while (atomic_load(&saves) == s0) usleep(100);           // lane 0 is writing it
   assert(covers_busy_workers == 1 && covers_stop_pending() != NULL);
   atomic_store(&hold_save, false);
   wait_for(quiet);
   assert(covers_stop_pending() == NULL && !flush_due); }
 // A system's logo is on every spine: the lane that has it to do takes it before a background cover. Lane 0 alone,
 // a fill held at its start: the logo must be decoded all the same.
 covers_logos[0].have = covers_logos[0].wanted = true;
 atomic_store(&hold_load, true);
 atomic_store(&entered, 0);
 covers_resume();
 set_hint(6);
 want_entered = 1; wait_for(entered_reached);              // a fill, held at its start
 { int w, h; u64 end = osGetTime() + 20000; while (!covers_logo(&cart,&w,&h)) { assert(osGetTime() < end); usleep(200); } assert(w==1 && h==1); }
 // (it may also have gone first, before the hint; either way it was not left behind the fill)
 for (int i = 1; i < COVER_LANES; i++) assert(!pthread_create(&th[i], NULL, run_worker, (void *)(intptr_t)i));
 want_entered = 2; wait_for(entered_reached);              // two fills, held at their start
 assert(covers_busy_workers == 2);
 covers_get(BASE + 9, NULL);                                 // the player's cover takes the lane that was kept free
 want_entered = 3; wait_for(entered_reached);
 assert(covers_busy_workers == 3);
 // a stop (Home, sleep, a game) finds them busy and asks nobody to give up a transfer it is not in
 assert(covers_stop_pending() != NULL && covers_paused);
 atomic_store(&hold_load, false);
 wait_for(quiet);
 assert(covers_stop_pending() == NULL);                       // every lane stopped, connections closed
 unsigned frozen = atomic_load(&entered);
 set_hint(2); LightEvent_Signal(&covers_wake); usleep(20000);   // a lane that wrongly went on would have started by now
 assert(atomic_load(&entered) == frozen && covers_busy_workers == 0);
 // going on: the rest of the wish list is fetched, every small copy made
 covers_resume();
 wait_for(all_thumbs);
 wait_for(quiet);
 // An idle extra lane closes its connection under the lane's own lock while the menu thread polls and stops (run
 // under TSan: the open flag and the handles are never touched unlocked).
 for (int i = 0; i < 100; i++) {
  LightLock_Lock(&covers_lanes[1].lock); __atomic_store_n(&covers_lanes[1].open, true, __ATOMIC_RELEASE); LightLock_Unlock(&covers_lanes[1].lock);
  (void)covers_net_is_open(); (void)covers_stop_pending(); covers_resume(); usleep(500);
 }
 { u64 until = osGetTime() + 20000; while (covers_lane_is_open(&covers_lanes[1])) { assert(osGetTime() < until); usleep(500); } }
 // a library change waits for a fill under way, then forgets the list
 atomic_store(&hold_load, true);
 covers_thumbs_free(); covers_thumbs_loaded = true;
 covers_lock(); covers_fill_reset(); LightLock_Unlock(&covers_list_lock);
 atomic_store(&entered, 0);
 set_hint(3);
 want_entered = 1; wait_for(entered_reached);
 assert(!covers_library_try_begin());                         // a lane still holds its release record
 unsigned hits_before_pause = __atomic_load_n(&covers_cache_hits, __ATOMIC_RELAXED);
 atomic_store(&hold_load, false);
 u64 end = osGetTime() + 20000;
 while (!covers_library_try_begin()) { assert(osGetTime() < end); usleep(200); }
 assert(covers_hint_n == 0 && fill->ndone == 0 && library_changes == 1);
 assert(__atomic_load_n(&covers_cache_hits, __ATOMIC_RELAXED) == hits_before_pause);
 covers_library_end();
 covers_stop_wait();
 stress_spine_transitions();
 covers_quit = true; covers_paused = false;
 for (int i = 0; i < COVER_LANES; i++) assert(!pthread_join(th[i], NULL));
 covers_exit();
 puts("PASS cover lanes: wish-list order, one lane kept free, stop and library change wait for every lane, spine identity and launch release");
 return 0;
}
