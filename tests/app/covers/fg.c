// The cover the player is looking at wins over the background fill. 60 games, so 58 fill jobs are queued when the
// player highlights one: its slot is served by the very next lane to ask (never behind the fill), the fill's transfers
// give way while it loads and start nothing new until it has landed, a transfer for a box he has scrolled past ends,
// and the decoded covers wait in a fixed pool, not the heap. No network: the lanes are driven by hand.
#define COVERS_THREADED
#define COVERS_CUSTOM_LIBRARY
#include "sdk.h"
#include <stdatomic.h>
#include <pthread.h>
static void svcSleepThread(long long ns) { usleep(ns / 1000); }
static void log_printf(const char *fmt, ...) { (void)fmt; }
static const game_t *library_get(int i) { (void)i; return NULL; }
static int library_count(void) { return 0; }
#include "implementation.h"
bool breadbox_import_pause(void) { return true; }
void breadbox_import_resume(void) {}
bool bb_update_installing(void) { return false; }
bool bb_update_committed(void) { return false; }
bool bb_update_net_busy(void) { return false; }
bool bb_update_net_stop(void) { return true; }
#define N 200
#define BASE 65536
static char key[N][64], title[N][64], path_buf[N][64];
static bool cart_cover(int index, bb_cover_item *out)
{
 if (index < 0 || index >= N) return false;
 *out = (bb_cover_item){ .title = title[index], .key = key[index], .path = path_buf[index] };
 return true;
}
static const bb_spine_art cart_spine = { .raw_first = false };
static const bb_system_t cart = { .id = "gba", .cover_item = cart_cover, .spine_art = &cart_spine };
const bb_system_t *const bb_systems[] = { &cart };
const unsigned bb_system_count = 1;
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t cap, bb_entry *e) { (void)s; (void)i; (void)p; (void)cap; (void)e; return false; }
const bb_system_t *bb_system_by_id(const char *id) { return !strcmp(id, "gba") ? &cart : NULL; }

static void set_hint(int sel)   // the shelf's order: the selection outward
{
 int ids[N], n = 0;
 for (int o = 0; o < N; o++) for (int sd = 0; sd < 2; sd++) { int i = sel + (sd ? -o : o); if ((sd && !o) || i < 0 || i >= N) continue; ids[n++] = BASE + i; }
 covers_lock(); covers_hint_set(ids, n); LightLock_Unlock(&covers_list_lock);
}

static int pick_fill(int lane)
{
 cover_record record;
 return covers_fill_pick(lane, &record);
}

static void test_tier_budgets(void)
{
 // Re-init across Old Extended (80 MiB, Old 3DS) and New 3DS (124 MiB) to verify dynamic sizing,
 // scaled staleness window, Old 3DS 2-lane cap, and 100% linear release on covers_release_gpu().
 assert(covers_exit());

 // 1. Old 3DS 80 MiB extended memory: 72 covers, 160 thumbs, 12 pool buffers, 68 spines, +/-10 shelf reach, 2 lanes.
 g_new3ds = false;
 test_mem_limits = bb_mem_limits_make(3, 80u * 1024u * 1024u, 19u * 1024u * 1024u, 30376u * 1024u, 2112, 4096);
 covers_init();
 covers_paused = false;
 covers_thumbs_loaded = covers_own_pngs_ok = true;
 assert(SLOTS == 72 && TSLOTS == 160 && COVER_POOL_N == 12 && SPINE_SLOT_COUNT == 68);
 assert(SPINE_SLOT_CACHE_BYTES == 68u * 32u * 1024u);
 assert(covers_core->stale_clock == 168u);
 assert(covers_shelf_preload_reach() == 10 && covers_list_preload_reach() == 6);
 assert(covers_lane_count == 2); // Old 3DS stays on 2 lanes even in 80 MiB mode

 // Fill all 72 cover slots (1 selected + 71 preloaded) and upload textures; none of the first 72 evict.
 for (int i = 0; i < 72; i++) {
  if (i == 0) covers_get(BASE + i, NULL);
  else covers_preload(BASE + i);
  slot_t *s = NULL;
  for (int j = 0; j < SLOTS; j++) if (covers_slots[j].game == BASE + i) s = &covers_slots[j];
  assert(s && s->state == 1);
  s->pixels = covers_buf_alloc();
  assert(s->pixels);
  s->w = 64; s->h = 64; s->state = 2;
  covers_pump_in_frame();
  assert(s->state == 3 && s->tex_ok && s->shown);
 }
 for (int i = 0; i < 72; i++) assert(covers_full(BASE + i));
 // 73rd cover evicts the LRU slot (game 0) cleanly.
 covers_get(BASE + 72, NULL);
 assert(!covers_full(BASE + 0));
 int present = 0;
 for (int i = 1; i <= 72; i++) {
  for (int j = 0; j < SLOTS; j++) if (covers_slots[j].game == BASE + i) { present++; break; }
 }
 assert(present == 72);

 // Scaled staleness window (168 ticks): 120 ticks (> legacy 40, <= 168) does NOT abandon an in-flight cover,
 // while >168 ticks DOES abandon it.
 covers_lock();
 covers_slots[0].game = BASE + 150; covers_slots[0].state = 5; covers_slots[0].last_used = covers_use_clock;
 covers_core->slot_lane[0] = 1;
 __atomic_store_n(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
 __atomic_store_n(&covers_lanes[1].abandon, false, __ATOMIC_RELAXED);
 LightLock_Unlock(&covers_list_lock);
 covers_use_clock += 120;
 covers_pump_in_frame();
 assert(!__atomic_load_n(&covers_lanes[1].abandon, __ATOMIC_RELAXED));
 covers_use_clock += 60; // total 180 > 168
 covers_pump_in_frame();
 assert(__atomic_load_n(&covers_lanes[1].abandon, __ATOMIC_RELAXED));
 covers_lock();
 covers_slots[0].state = 0; covers_slots[0].game = -1;
 __atomic_store_n(&covers_core->fg_jobs, 0, __ATOMIC_SEQ_CST);
 __atomic_store_n(&covers_lanes[1].abandon, false, __ATOMIC_RELAXED);
 LightLock_Unlock(&covers_list_lock);

 // Pool holds 12 buffers in linear memory before falling back to heap.
 u8 *pb[14];
 for (int i = 0; i < 14; i++) { pb[i] = covers_buf_alloc(); assert(pb[i]); }
 u8 *pbase = covers_core->pool;
 int from_pool = 0;
 for (int i = 0; i < 14; i++) from_pool += pb[i] >= pbase && pb[i] < pbase + 12u * COVER_PACK_BYTES;
 assert(from_pool == 12);
 // Leave one pool buffer in a slot to verify covers_release_gpu() frees it and trims covers_core->pool.
 covers_slots[0].game = BASE + 160; covers_slots[0].state = 2; covers_slots[0].pixels = pb[0];
 for (int i = 1; i < 14; i++) covers_buf_free(pb[i]);
 covers_pool_trim();
 assert(covers_core->pool != NULL); // still held by slot 0

 // Fill all 160 small cover textures (tslots) across frames without evicting earlier ones.
 covers_lock();
 for (int i = 0; i < 160; i++) {
  thumb_t *t = calloc(1, sizeof(*t));
  assert(t);
  t->key = covers_name_hash(key[i]); t->w = 64; t->h = 64;
  assert(covers_thumb_insert(t));
 }
 LightLock_Unlock(&covers_list_lock);
 for (int i = 0; i < 160; i++) {
  if (i % 10 == 0) covers_pump_in_frame(); // replenish thumb_uploads_left (12/frame)
  Tex3DS_SubTexture sub;
  assert(covers_small(BASE + i, &sub) != NULL);
 }
 int live_tslots = 0;
 for (int i = 0; i < 160; i++) live_tslots += covers_tslots[i].tex_ok && covers_tslots[i].game == BASE + i;
 assert(live_tslots == 160);

 // Fill all 68 spine logo slots and upload textures up to the expanded 68 * 32 KiB ceiling.
 for (int i = 0; i < 68; i++) {
  covers_spine_offer(BASE + i, path_buf[i], 1, 100, (unsigned)i);
  spine_slot_t *sp = &covers_core->spine_slots[i];
  assert(sp->slot.game == BASE + i);
  size_t sb = spine_logo_bytes(16, 16);
  sp->slot.pixels = calloc(1, sb);
  assert(sp->slot.pixels);
  sp->slot.w = 16; sp->slot.h = 16; sp->slot.state = 2;
  covers_spine_upload();
  assert(sp->slot.state == 3 && sp->slot.tex_ok);
 }
 assert(covers_core->spine_bytes == 68u * spine_logo_bytes(16, 16));
 assert(live_tex_bytes > 0);

 // Game launch release: 100% of linear textures, pool buffers, and spine slots must be freed!
 covers_paused = true;
 covers_release_gpu();
 assert(live_tex_bytes == 0);
 assert(covers_core->pool == NULL);
 assert(covers_core->spine_slots == NULL);
 assert(covers_core->spine_bytes == 0);
 assert(covers_nthumbs == 0 && covers_core->fill_p == NULL && covers_core->hint_list == NULL);
 assert(covers_exit());

 // 2. New 3DS (124 MiB, 32 MiB linear): 80 covers, 160 thumbs, 12 pool buffers, 68 spines, +/-10 shelf, +/-8 list, 3 lanes.
 g_new3ds = true;
 test_mem_limits = bb_mem_limits_make(6, 124u * 1024u * 1024u, 62u * 1024u * 1024u, 32u * 1024u * 1024u, 30 * 1024, 4096);
 covers_init();
 covers_paused = false;
 covers_thumbs_loaded = covers_own_pngs_ok = true;
 assert(SLOTS == 80 && TSLOTS == 160 && COVER_POOL_N == 12 && SPINE_SLOT_COUNT == 68);
 assert(SPINE_SLOT_CACHE_BYTES == 68u * 32u * 1024u);
 assert(covers_core->stale_clock == 168u);
 assert(covers_shelf_preload_reach() == 10 && covers_list_preload_reach() == 8);
 assert(covers_lane_count == COVER_LANES);
 // Fill all 80 cover slots on New 3DS and verify 100% linear release on game launch.
 for (int i = 0; i < 80; i++) {
  if (i == 0) covers_get(BASE + i, NULL);
  else covers_preload(BASE + i);
  slot_t *s = NULL;
  for (int j = 0; j < SLOTS; j++) if (covers_slots[j].game == BASE + i) s = &covers_slots[j];
  assert(s && s->state == 1);
  s->pixels = covers_buf_alloc();
  assert(s->pixels);
  s->w = 64; s->h = 64; s->state = 2;
  covers_pump_in_frame();
  assert(s->state == 3 && s->tex_ok && s->shown);
 }
 for (int i = 0; i < 80; i++) assert(covers_full(BASE + i));
 // Even on New 3DS, a decoded buffer from the linear pool is released on game launch so covers_core->pool trims cleanly.
 covers_slots[0].game = BASE + 1; covers_slots[0].state = 2; covers_slots[0].pixels = covers_buf_alloc();
 assert(covers_core->pool != NULL);
 covers_paused = true;
 covers_release_gpu();
 assert(covers_slots[0].pixels == NULL && covers_slots[0].state == 1);
 assert(covers_core->pool == NULL && live_tex_bytes == 0);
 assert(covers_exit());

 // 3. Step-down medium pool (e.g. Old 3DS 72 MiB or degraded 24 MiB New 3DS): 40 covers, 96 thumbs, 8 pool, 48 spines, +/-5 shelf, +/-4 list.
 g_new3ds = false;
 test_mem_limits = bb_mem_limits_make(2, 72u * 1024u * 1024u, 17u * 1024u * 1024u, 24912u * 1024u, 2112, 4096);
 covers_init();
 assert(SLOTS == 40 && TSLOTS == 96 && COVER_POOL_N == 8 && SPINE_SLOT_COUNT == 48);
 assert(covers_core->stale_clock == 88u);
 assert(covers_shelf_preload_reach() == 5 && covers_list_preload_reach() == 4);
 assert(covers_exit());
}

int main(void)
{
 for (int i = 0; i < N; i++) {
  snprintf(key[i], sizeof key[i], "gba/Game %03d", i);
  snprintf(title[i], sizeof title[i], "Game %03d", i);
  snprintf(path_buf[i], sizeof path_buf[i], "/roms/gba/game%03d.gba", i);
 }
 covers_init();
 covers_core->spine_card_state.listed = true;   // (the card listing is the main lane's first job otherwise)
 covers_lane_count = 3;
 covers_thumbs_loaded = covers_own_pngs_ok = true;
 covers_paused = false;
 set_hint(30);                                           // 59 covers wanted, none on the card, none with a small copy
 // two lanes are on fill jobs (one lane always stays free for the player)
 lane_work f0, f1, w;
 covers_lock();
 lane_claim(&covers_lanes[0], &f0);
 lane_claim(&covers_lanes[1], &f1);
 LightLock_Unlock(&covers_list_lock);
 assert(f0.filled == BASE + 30 && f1.filled == BASE + 31 && f0.pick < 0 && f1.pick < 0);
 assert(atomic_load((atomic_bool *)&covers_lanes[0].on_fill) && atomic_load((atomic_bool *)&covers_lanes[1].on_fill));
 // nothing asks yet: the fill's transfers go on
 assert(!fill_holds(&covers_lanes[0]) && !fill_holds(&covers_lanes[1]));
 // the player highlights game 7 (far from the fill's cursor): the third lane, asking next, takes ITS cover, not job no. 3 of the fill
 covers_focus(BASE + 7);
 assert(covers_get(BASE + 7, NULL) == NULL);
 covers_lock();
 lane_claim(&covers_lanes[2], &w);
 LightLock_Unlock(&covers_list_lock);
 assert(w.pick >= 0 && w.game == BASE + 7 && !w.upgrade && w.filled < 0);
 assert(covers_core->fg_jobs == 1);
 // while it loads, the fill's transfers stop reading (connections stay): the whole link and the card are his cover's
 assert(fill_holds(&covers_lanes[0]) && fill_holds(&covers_lanes[1]) && !fill_holds(&covers_lanes[2]));
 assert(transfer_progress(&covers_lanes[2], 0, 0, 0, 0) == 0);     // the player's own transfer goes on
 // and when the fill's jobs end, nothing new starts while he waits
 covers_lock();
 covers_fill_finish(0, true, false);
 covers_fill_finish(1, true, false);
 assert(pick_fill(0) == -1);
 LightLock_Unlock(&covers_list_lock);
 // a box asked for but with no lane yet also holds the fill back (the lanes are all on something)
 covers_get(BASE + 8, NULL);
 covers_lock(); assert(pick_fill(0) == -1); LightLock_Unlock(&covers_list_lock);
 // his cover landed: the slot is done, the foreground count drops, the fill goes on from the top of its list
 covers_lock();
 cover_t c = { .data = covers_buf_alloc(), .w = 8, .h = 8 };
 assert(c.data);
 slot_done(&w, covers_core->slot_lane[w.pick], true, false, &c);
 __atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
 covers_buf_free(c.data);
 covers_buf_free(covers_slots[w.pick].pixels); covers_slots[w.pick].pixels = NULL;   // (the upload would have)
 covers_slots[w.pick].state = 3; covers_slots[w.pick].last_used = 0;
 for (int i = 0; i < SLOTS; i++) if (covers_slots[i].game == BASE + 8) { covers_slots[i].state = 0; covers_slots[i].game = -1; }
 assert(pick_fill(0) >= 0);
 LightLock_Unlock(&covers_list_lock);
 // a transfer for a box he scrolled past ends: the sweep (once a frame) tells its lane
 covers_lock();
 lane_work v;
 covers_slots[5].game = BASE + 20; covers_slots[5].state = 1; covers_slots[5].last_used = covers_use_clock; covers_slots[5].rank = 0; covers_slots[5].retry_at = 0;
 lane_claim(&covers_lanes[2], &v);
 LightLock_Unlock(&covers_list_lock);
 assert(v.pick == 5 && covers_core->fg_jobs == 1 && covers_core->slot_lane[5] == 2);
 assert(transfer_progress(&covers_lanes[2], 0, 0, 0, 0) == 0);
 covers_use_clock += 100;                                // 100 asks for other boxes later
 covers_pump_in_frame();
 assert(transfer_progress(&covers_lanes[2], 0, 0, 0, 0) == 1);
 // ... and that lane is free again for the next claim
 covers_lock();
 slot_done(&v, covers_core->slot_lane[v.pick], false, true, &(cover_t){ 0 });
 __atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
 LightLock_Unlock(&covers_list_lock);
 // a box beside the selection is read from the card ahead, and never downloaded for
 {
  cover_record scratch;
  unsigned attempts0 = covers_attempts;
  covers_preload(BASE + 41);                              // not on the card
  covers_lock(); lane_work n; lane_claim(&covers_lanes[2], &n); LightLock_Unlock(&covers_list_lock);
  assert(n.pick >= 0 && n.cache_only && n.game == BASE + 41 && !n.upgrade);
  cover_t nc = { 0 };
  bool retry = true, fresh = false;
  assert(!covers_worker_load_cover(&covers_lanes[2], cover_game(BASE + 41, &scratch), &retry, false, true, &nc, &fresh) && !retry);
  assert(covers_attempts == attempts0);                   // no request was made
  covers_lock(); slot_done(&n, covers_core->slot_lane[n.pick], false, false, &nc); __atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST); LightLock_Unlock(&covers_list_lock);
  assert(covers_slots[n.pick].state == 4 && covers_slots[n.pick].cache_only && covers_slots[n.pick].retry_at > osGetTime());   // looked at again in 10 s, not now
  assert(!covers_full(BASE + 41));                        // and "no cover coming" is not what the shelf is told about it
  covers_preload(BASE + 41);
  covers_lock(); lane_claim(&covers_lanes[2], &n); LightLock_Unlock(&covers_list_lock);
  assert(n.pick < 0 || n.game != BASE + 41);              // no new job every frame
  covers_get(BASE + 41, NULL);                            // he moves onto it: it is fetched after all
  for (int i = 0; i < SLOTS; i++) if (covers_slots[i].game == BASE + 41) { assert(covers_slots[i].state == 1 && !covers_slots[i].cache_only); covers_slots[i].state = 0; covers_slots[i].game = -1; }
  covers_preload(BASE + 43);
  assert(!covers_arriving(BASE + 43));                   // a cache-only neighbor is not downloading
  covers_lock(); lane_claim(&covers_lanes[2], &n); LightLock_Unlock(&covers_list_lock);
  assert(n.pick >= 0 && n.cache_only && n.game == BASE + 43);
  covers_get(BASE + 43, NULL);                            // selected before the cache read finishes
  assert(covers_arriving(BASE + 43));
  covers_lock();
  slot_done(&n, 2, false, false, &nc);
  covers_core->inflight[2] = 0;
  __atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
  assert(covers_slots[n.pick].state == 1 && !covers_slots[n.pick].retry_at);
  covers_slots[n.pick].state = 0;
  covers_slots[n.pick].game = -1;
  LightLock_Unlock(&covers_list_lock);
  covers_get(BASE + 43, NULL);
  covers_lock();
  lane_claim(&covers_lanes[2], &n);
  assert(n.pick >= 0 && n.game == BASE + 43 && !n.cache_only);
  covers_lanes[2].abandon = true;
  slot_done(&n, 2, false, true, &nc);
  assert(covers_slots[n.pick].state == 1 && !covers_slots[n.pick].retry_at);
  covers_lanes[2].abandon = false;
  covers_core->inflight[2] = 0;
  __atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST);
  covers_slots[n.pick].state = 0;
  covers_slots[n.pick].game = -1;
  LightLock_Unlock(&covers_list_lock);
  cover_t cc = { .data = covers_buf_alloc(), .w = 8, .h = 8 };   // on the card
  assert(cc.data);
  memset(cc.data, 0x5a, COVER_PACK_BYTES);
  char path[PATH_LEN];
  covers_cache_path(key[42], ".cv2", path, sizeof(path));
  write_cv2(path, &cc);
  covers_buf_free(cc.data);
  covers_preload(BASE + 42);
  covers_lock(); lane_claim(&covers_lanes[2], &n); LightLock_Unlock(&covers_list_lock);
  assert(n.pick >= 0 && n.cache_only && n.game == BASE + 42);
  retry = true; fresh = false;
  assert(covers_worker_load_cover(&covers_lanes[2], cover_game(BASE + 42, &scratch), &retry, false, true, &nc, &fresh));
  covers_lock(); slot_done(&n, covers_core->slot_lane[n.pick], true, false, &nc); __atomic_sub_fetch(&covers_core->fg_jobs, 1, __ATOMIC_SEQ_CST); LightLock_Unlock(&covers_list_lock);
  assert(covers_slots[n.pick].state == 2 && covers_slots[n.pick].pixels);   // ready for its upload: taking it out is instant
  assert(covers_attempts == attempts0);
  covers_get(BASE + 42, NULL);                            // he moves onto it: no longer cache-only
  assert(!covers_slots[n.pick].cache_only);
  covers_buf_free(covers_slots[n.pick].pixels); covers_slots[n.pick].pixels = NULL; covers_slots[n.pick].state = 0; covers_slots[n.pick].game = -1;
  covers_buf_free(nc.data);
 }
 // the decoded covers come from a pool of COVER_POOL_N: more than that fall back to the heap, all of them go back
 u8 *b[COVER_POOL_N + 2];
 for (int i = 0; i < COVER_POOL_N + 2; i++) { b[i] = covers_buf_alloc(); assert(b[i]); memset(b[i], i, COVER_PACK_BYTES); }
 u8 *base = covers_core->pool;
 int in_pool = 0;
 for (int i = 0; i < COVER_POOL_N + 2; i++) in_pool += b[i] >= base && b[i] < base + (size_t)COVER_POOL_N * COVER_PACK_BYTES;
 assert(in_pool == COVER_POOL_N);
 covers_pool_trim(); assert(covers_core->pool);          // in use: stays
 for (int i = 0; i < COVER_POOL_N + 2; i++) covers_buf_free(b[i]);
 covers_pool_trim(); assert(!covers_core->pool);         // none in use: given back
 test_tier_budgets();
 printf("PASS cover priority: the player's cover is served next with 58 fill jobs queued; the fill gives way, scrolled-past transfers end, buffers pooled, tier budgets verified\n");
 return 0;
}
