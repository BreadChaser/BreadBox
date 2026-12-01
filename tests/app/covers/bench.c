// Cover speed bench: the real cover worker (covers.c, covers_fetch.c) against local fake servers that
// model the console's network (tests/app/covers/bench.py). A simulated shelf asks for covers through the real
// API (covers_focus / covers_get / covers_small / covers_full) and uploads them like the frame start does.
// Prints one RESULT line with numbers; the driver reads the server side (connections, requests) itself.
// Scenarios (BENCH_SCEN): walk  the player waits on each game until its cover shows, then moves on
//                         room  the Room shelf: only the selected game is asked for, 12 spines draw small copies
//                         idle  the player stays on the first game for BENCH_SECONDS (offline / black hole)
#define COVERS_THREADED
#define COVERS_CUSTOM_LIBRARY
#include "sdk.h"
#include <stdatomic.h>
#include <pthread.h>
static u64 t_zero;
static void svcSleepThread(long long ns) { usleep(ns / 1000); }
static void log_printf(const char *fmt, ...)
{
 if (!getenv("BENCH_LOG")) return;
 va_list ap;
 char line[512];
 va_start(ap, fmt);
 vsnprintf(line, sizeof(line), fmt, ap);
 va_end(ap);
 fprintf(stderr, "LOG %llu %s", osGetTime() - t_zero, line);
}
static const game_t *library_get(int i) { (void)i; return NULL; }
static int library_count(void) { return 0; }
#include "implementation.h"
bool breadbox_import_pause(void) { return true; }
void breadbox_import_resume(void) {}
bool bb_update_installing(void) { return false; }
bool bb_update_committed(void) { return false; }
bool bb_update_net_busy(void) { return false; }
bool bb_update_net_stop(void) { return true; }

#define MAXGAMES 1024
static char *g_key[MAXGAMES], *g_title[MAXGAMES];
static int ngames;
static bool cart_cover(int index, bb_cover_item *out)
{
 if (index < 0 || index >= ngames) return false;
 *out = (bb_cover_item){ .title = g_title[index], .key = g_key[index], .code = NULL, .path = NULL };
 return true;
}
static const bb_system_t cart = { .id = "gba", .cover_db = "Nintendo - Game Boy Advance", .cover_item = cart_cover };
const bb_system_t *const bb_systems[] = { &cart };
const unsigned bb_system_count = 1;
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t cap, bb_entry *e) { (void)s; (void)i; (void)p; (void)cap; (void)e; return false; }
const bb_system_t *bb_system_by_id(const char *id) { return !strcmp(id, "gba") ? &cart : NULL; }

// the console's CPU work, which the host does in a few ms: a decode (and the shrink it includes) takes this long
static unsigned decode_ms;
uint32_t *__real_covers_png_decode(const void *data, size_t len, const char *file, int max, int *ow, int *oh);
uint32_t *__wrap_covers_png_decode(const void *data, size_t len, const char *file, int max, int *ow, int *oh)
{
 uint32_t *r = __real_covers_png_decode(data, len, file, max, ow, oh);
 if (decode_ms) usleep(decode_ms * 1000);
 return r;
}
void __real_covers_pack(const uint32_t *rgba, int w, int h, uint8_t *out);
void __wrap_covers_pack(const uint32_t *rgba, int w, int h, uint8_t *out)
{
 __real_covers_pack(rgba, w, h, out);
 if (decode_ms) usleep(decode_ms * 250);   // pack ~ a quarter of the decode
}

static void *run_worker(void *arg) { covers_worker_main(arg); return NULL; }
#ifdef BENCH_HINT
// the shelf's wish list: the selection outward over the one shelf
static void send_hint(int sel)
{
 int ids[COVER_HINT_MAX_ASK], n = 0;
 for (int o = 0; o < ngames && n < COVER_HINT_MAX_ASK; o++)
  for (int sd = 0; sd < 2 && n < COVER_HINT_MAX_ASK; sd++) {
   int i = sel + (sd ? -o : o);
   if ((sd && !o) || i < 0 || i >= ngames) continue;
   ids[n++] = 65536 + i;
  }
 covers_hint(ids, n, (unsigned)sel);
}
#endif
static u64 now_ms(void) { return osGetTime() - t_zero; }

int main(void)
{
 const char *s = getenv("BENCH_GAMES");
 ngames = s ? atoi(s) : 30;
 if (ngames > MAXGAMES) ngames = MAXGAMES;
 const char *scen = getenv("BENCH_SCEN") ? getenv("BENCH_SCEN") : "walk";
 decode_ms = getenv("BENCH_DECODE_MS") ? (unsigned)atoi(getenv("BENCH_DECODE_MS")) : 0;
 unsigned timeout_s = getenv("BENCH_SECONDS") ? (unsigned)atoi(getenv("BENCH_SECONDS")) : 3600;
 int nocover_mod = getenv("BENCH_NOCOVER_MOD") ? atoi(getenv("BENCH_NOCOVER_MOD")) : 0;   // every Nth game has no cover anywhere
 covers_sd_ms = getenv("BENCH_SD_MS") ? (unsigned)atoi(getenv("BENCH_SD_MS")) : 0;
 for (int i = 0; i < ngames; i++) {
  char b[128];
  bool none = nocover_mod && i % nocover_mod == nocover_mod - 1;
  snprintf(b, sizeof(b), "%s %04d (USA)", none ? "NoCover" : "Game", i);
  g_title[i] = strdup(b);
  snprintf(b, sizeof(b), "gba/%s %04d (USA)", none ? "NoCover" : "Game", i);
  g_key[i] = strdup(b);
 }
 t_zero = osGetTime();
 covers_init();
 covers_thumbs_loaded = covers_own_pngs_ok = false;
 if (getenv("BENCH_LANES")) covers_lane_count = atoi(getenv("BENCH_LANES"));
 pthread_t th[COVER_LANES];
 for (int i = 0; i < covers_lane_count; i++) assert(!pthread_create(&th[i], NULL, run_worker, (void *)(intptr_t)i));
 covers_resume();
 const int BASE = 65536;
 u64 frame = 0, first_full = 0, first_any = 0, worst_get_us = 0, sel_t0 = 0;
 int sel = 0, visible_done_at = 0;
 u64 visible_ms = 0, last_sample = 0;
 int latencies[MAXGAMES], nlat = 0, landed = 0;
 u64 lat_sum = 0;
 u64 all_ms = 0;
 u64 stall_ms[64];int nstall = 0;
 bool idle = !strcmp(scen, "idle"), room = !strcmp(scen, "room"), jump = !strcmp(scen, "jump");
 int jump_ms[16], njump = 0;
 if (jump) {   // the fill runs from the first game; then the player jumps far away, again and again, and waits for the full cover
  const int neighbours = getenv("BENCH_NEIGHBOURS") && atoi(getenv("BENCH_NEIGHBOURS"));
  u64 warm_until = now_ms() + (getenv("BENCH_WARM_MS") ? (u64)atoll(getenv("BENCH_WARM_MS")) : 20000);
  int target = -1;
  u64 asked = 0, hold_until = 0;
  while (now_ms() < (u64)timeout_s * 1000 && njump < 8) {
   u64 f0 = now_ms();
   frame++;
   if (target < 0 && now_ms() >= warm_until && now_ms() >= hold_until) { sel = (sel + 23 + njump * 7) % ngames; target = sel; asked = now_ms(); }
   covers_focus(BASE + sel);
#ifdef BENCH_HINT
   send_hint(sel);
#endif
   Tex3DS_SubTexture sub;
   covers_get(BASE + sel, &sub);
   if (neighbours && target >= 0) for (int d = 1; d <= 2; d++) for (int sd = 0; sd < 2; sd++) { int i = sel + (sd ? -d : d); if (i >= 0 && i < ngames) covers_preload(BASE + i); }
   covers_pump_in_frame();
   if (target >= 0 && covers_full(BASE + sel)) { jump_ms[njump++] = (int)(now_ms() - asked); target = -1; hold_until = now_ms() + 4000; }
   else if (target >= 0 && now_ms() - asked > 90000) { jump_ms[njump++] = 90000; target = -1; hold_until = now_ms() + 4000; }
   u64 spent = now_ms() - f0;
   if (spent < 33) usleep((33 - spent) * 1000);
  }
 }
 while (!jump && now_ms() < (u64)timeout_s * 1000) {
  u64 f0 = now_ms();
  frame++;
  covers_focus(BASE + sel);
#ifdef BENCH_HINT
  if (!idle) send_hint(sel);
#endif
  int lo = room ? 0 : -2, hi = room ? 0 : 2;
  for (int d = lo; d <= hi; d++) {
   int g = sel + d;
   if (g < 0 || g >= ngames) continue;
   Tex3DS_SubTexture sub;
   struct timespec a, b;
   clock_gettime(CLOCK_MONOTONIC, &a);
   C3D_Tex *t = covers_get(BASE + g, &sub);
   clock_gettime(CLOCK_MONOTONIC, &b);
   u64 us = (u64)(b.tv_sec - a.tv_sec) * 1000000 + (b.tv_nsec - a.tv_nsec) / 1000;
   if (us > worst_get_us) worst_get_us = us;
   (void)t;
  }
  covers_pump_in_frame();
  bool full = covers_full(BASE + sel);
  if (!sel_t0) sel_t0 = now_ms();
  if (!first_any) {
   Tex3DS_SubTexture sub;
   covers_lock();
   bool shown = covers_slots[0].shown || false;
   LightLock_Unlock(&covers_list_lock);
   (void)sub;
   if (shown) first_any = now_ms();
  }
  if (room) {   // twelve spines, small copies only
   int have = 0;
   for (int d = 0; d < 12 && sel + d < ngames; d++) {
    Tex3DS_SubTexture sub;
    have += covers_small(BASE + sel + d, &sub) != NULL;
   }
   if (have == (ngames - sel < 12 ? ngames - sel : 12) && !visible_ms) visible_ms = now_ms();
   if (now_ms() - last_sample > 5000 && nstall < 64) { stall_ms[nstall++] = (u64)have; last_sample = now_ms(); }
   if (full && !first_full) first_full = now_ms();
   if (visible_ms) break;
  } else if (idle) {
   if (now_ms() - last_sample >= 5000 && nstall < 64) { stall_ms[nstall++] = covers_attempts; last_sample = now_ms(); }
  } else if (full) {
   u64 lat = now_ms() - sel_t0;
   if (!first_full) first_full = now_ms();
   if (nlat < MAXGAMES) latencies[nlat++] = (int)lat;
   lat_sum += lat;
   landed++;
   sel++;
   sel_t0 = 0;
   if (sel >= ngames) { all_ms = now_ms(); break; }
  }
  (void)visible_done_at;
  u64 spent = now_ms() - f0;
  if (spent < 33) usleep((33 - spent) * 1000);
 }
 u64 end_ms = now_ms();
 // wait for the background work to settle a moment (it is stopped right after)
 covers_stop_wait();
 covers_quit = true;
 covers_paused = false;
 for (int i = 0; i < covers_lane_count; i++) pthread_join(th[i], NULL);
 covers_state_flush();
 int sorted[MAXGAMES];
 memcpy(sorted, latencies, nlat * sizeof(int));
 for (int i = 0; i < nlat; i++) for (int j = i + 1; j < nlat; j++) if (sorted[j] < sorted[i]) { int t = sorted[i]; sorted[i] = sorted[j]; sorted[j] = t; }
 printf("RESULT lanes=%d scen=%s games=%d end_ms=%llu first_full_ms=%llu all_ms=%llu visible_ms=%llu landed=%d "
        "lat_median_ms=%d lat_p95_ms=%d lat_max_ms=%d attempts=%u downloaded=%u cache_hits=%u failures=%u miss_skips=%u "
        "worst_get_us=%llu frames=%llu net_backoff_ms=%llu",
        covers_lane_count, scen, ngames, end_ms, first_full, all_ms, visible_ms, landed,
        nlat ? sorted[nlat / 2] : -1, nlat ? sorted[(nlat * 95) / 100 < nlat ? (nlat * 95) / 100 : nlat - 1] : -1, nlat ? sorted[nlat - 1] : -1,
        covers_attempts, covers_downloaded, covers_cache_hits, covers_failures, covers_miss_skips,
        worst_get_us, frame, covers_net_backoff);
 if (jump) {
  printf(" jump_ms=");
  for (int i = 0; i < njump; i++) printf("%s%d", i ? "," : "", jump_ms[i]);
 }
 if (idle || room) {
  printf(" samples=");
  for (int i = 0; i < nstall; i++) printf("%s%llu", i ? "," : "", stall_ms[i]);
 }
 printf("\n");
 fflush(stdout);
 (void)lat_sum; (void)first_any;
 return 0;
}
