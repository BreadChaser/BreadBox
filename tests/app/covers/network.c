/* Real curl with multiple lanes, one shared DNS/TLS cache, and a live UI reader. */
#define COVERS_THREADED
#include "sdk.h"
#include "implementation.h"

bool breadbox_import_pause(void) { return true; }
void breadbox_import_resume(void) {}
bool bb_update_installing(void) { return false; }
bool bb_update_committed(void) { return false; }
bool bb_update_net_busy(void) { return false; }
bool bb_update_net_stop(void) { return true; }
const bb_system_t *const bb_systems[] = { NULL };
const unsigned bb_system_count = 0;
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t cap, bb_entry *e)
{
 (void)s; (void)i; (void)p; (void)cap; (void)e;
 return false;
}
const bb_system_t *bb_system_by_id(const char *id) { (void)id; return NULL; }
static void svcSleepThread(long long ns) { usleep(ns / 1000); }

static atomic_bool final_failure, other_reply, race_start, fill_receiving;
static atomic_uint finished, receives_paused, receives_resumed;
static _Thread_local bool watch_fill;
static int offline_errors;

static void wait_until(atomic_bool *flag)
{
 u64 deadline = osGetTime() + 5000;
 while (!atomic_load(flag)) {
  assert(osGetTime() < deadline);
  usleep(100);
 }
}

static void log_printf(const char *fmt, ...)
{
 if (strcmp(fmt, "covers: %s -> %d / HTTP %ld\n")) return;
 va_list ap;
 va_start(ap, fmt);
 const char *name = va_arg(ap, const char *);
 va_end(ap);
 if (!strcmp(name, "offline") && ++offline_errors == 2) {
  atomic_store(&final_failure, true);
  wait_until(&other_reply);   // lane 1 publishes CURLE_OK after lane 0's last failed transfer
 }
}

CURLcode __real_curl_easy_pause(CURL *handle, int action);
CURLcode __wrap_curl_easy_pause(CURL *handle, int action)
{
 CURLcode rc = __real_curl_easy_pause(handle, action);
 assert(rc == CURLE_OK);
 atomic_fetch_add(action == CURLPAUSE_RECV ? &receives_paused : &receives_resumed, 1);
 return rc;
}

size_t __real_fwrite(const void *ptr, size_t size, size_t count, FILE *stream);
size_t __wrap_fwrite(const void *ptr, size_t size, size_t count, FILE *stream)
{
 if (watch_fill) atomic_store(&fill_receiving, true);
 return __real_fwrite(ptr, size, count, stream);
}

static CURLcode request(int index, const char *url, long *http, bool *aborted)
{
 cover_lane *lane = &covers_lanes[index];
 char path[64];
 snprintf(path, sizeof(path), "transfer-%d.tmp", index);
 LightLock_Lock(&lane->lock);
 CURLcode rc = fetch_file(lane, url, path, 65536, http, aborted);
 LightLock_Unlock(&lane->lock);
 return rc;
}

static void *repeated_requests(void *arg)
{
 int index = (int)(intptr_t)arg;
 wait_until(&race_start);
 for (int i = 0; i < 8; i++) {
  long http;
  bool aborted;
  const char *url = index ? THUMB_URL "missing.png" : THUMB_URL "cover.png";
  assert(request(index, url, &http, &aborted) == CURLE_OK);
  assert(!aborted && http == (index ? 404 : 200));
  if (index) covers_online_note();
  else covers_offline_note();
 }
 atomic_fetch_add(&finished, 1);
 return NULL;
}

static void *offline_download(void *unused)
{
 (void)unused;
 bool retry;
 int w, h;
 cover_lane *lane = &covers_lanes[0];
 LightLock_Lock(&lane->lock);
 assert(!download(lane, "offline", &retry, &w, &h) && retry);
 LightLock_Unlock(&lane->lock);
 return NULL;
}

static void *paused_fill(void *unused)
{
 (void)unused;
 long http;
 bool aborted;
 watch_fill = true;
 assert(request(1, THUMB_URL "pause-fill.png", &http, &aborted) == CURLE_ABORTED_BY_CALLBACK);
 assert(aborted);
 return NULL;
}

static void *load_selected(void *unused)
{
 (void)unused;
 watch_fill = true;
 lane_work w = {.pick=0, .game=0, .filled=-1, .key=covers_name_hash(game_key)};
 covers_lock();
 claim_slot(&covers_lanes[0], &w);
 LightLock_Unlock(&covers_list_lock);
 assert(w.pick == 0);
 lane_do(&covers_lanes[0], JOB_COVER, &w);
 return NULL;
}

static void launch_during_transfer(void)
{
 covers_net_retry_at = 0;   // clear the preceding offline test's backoff
 strcpy(game_key, "Chrono Cross (USA)");
 covers_slots[0] = (slot_t){.game=0,.state=1,.refresh=true};
 boxart_miss_add("Final Fantasy VII (USA)", osGetTime());
 flush_due = 1;
 atomic_store(&fill_receiving, false);
 pthread_t worker;
 assert(!pthread_create(&worker, NULL, load_selected, NULL));
 wait_until(&fill_receiving);
 u64 start = osGetTime();
 assert(covers_stop_pending() != NULL);
 assert(!pthread_join(worker, NULL));
 assert(!covers_stop_pending() && osGetTime() - start < 500);
 char tmp[64], cache[PATH_LEN];
 lane_tmp(&covers_lanes[0], tmp, sizeof(tmp));
 covers_cache_path(game_key, ".cv2", cache, sizeof(cache));
 assert(access(tmp, F_OK) && access(cache, F_OK) && flush_due);
 assert(covers_slots[0].state == 1 && !covers_slots[0].retry_at && !covers_slots[0].pixels);
 FILE *retry = fopen("retry", "w");
 assert(retry && !fclose(retry));
 covers_resume();
 load_selected(NULL);
 assert(covers_slots[0].state == 2 && covers_slots[0].pixels && !access(cache, F_OK));
 watch_fill = false;
}

int main(void)
{
 covers_init();
 covers_paused = false;
 covers_get(0, NULL);
 pthread_t test_threads[2];
 for (int i = 0; i < 2; i++)
  assert(!pthread_create(&test_threads[i], NULL, repeated_requests, (void *)(intptr_t)i));
 atomic_store(&race_start, true);
 int notes = 0;
 while (atomic_load(&finished) < 2) {
  char json[2048];
  covers_debug(json, sizeof(json), false);
  covers_arriving(0);
  notes += covers_offline_frames() > 0;
  usleep(100);
 }
 for (int i = 0; i < 2; i++) assert(!pthread_join(test_threads[i], NULL));
 while (covers_offline_frames()) notes++;
 assert(notes == COVER_OFFLINE_FRAMES);
 covers_online_note();

 assert(!pthread_create(&test_threads[0], NULL, offline_download, NULL));
 wait_until(&final_failure);
 long http;
 bool aborted;
 assert(request(1, THUMB_URL "missing.png", &http, &aborted) == CURLE_OK && http == 404 && !aborted);
 atomic_store(&other_reply, true);
 assert(!pthread_join(test_threads[0], NULL));
 assert(covers_core->offline_now && !covers_offline_frames());
 covers_online_note();

 covers_lane_close(&covers_lanes[1]);
 __atomic_store_n(&covers_lanes[1].on_fill, true, __ATOMIC_RELAXED);
 lane_work work = {.filled = 42};
 strcpy(work.record.title, "Pokémon - FireRed Version");
 work.item = &work.record.game;
 covers_lock();
 covers_lane_transfer(&covers_lanes[1], JOB_FILL, &work);
 LightLock_Unlock(&covers_list_lock);
 assert(!pthread_create(&test_threads[1], NULL, paused_fill, NULL));
 u64 deadline = osGetTime() + 5000;
 wait_until(&fill_receiving);
 __atomic_store_n(&covers_core->fg_jobs, 1, __ATOMIC_RELAXED);
 while (!atomic_load(&receives_paused)) { assert(osGetTime() < deadline); usleep(100); }
 bb_art_transfer progress[BB_COVER_TRANSFERS];
 assert(covers_transfers(progress));
 assert(progress[1].kind == BB_ART_BOX_TRANSFER && progress[1].game == 42);
 assert(!strcmp(progress[1].title, work.record.title));
 assert(progress[1].size == 65536 && progress[1].bytes > 0 && progress[1].bytes < progress[1].size);
 int percent;
 unsigned ahead;
 bb_cover_status status;
 covers_lock();
 covers_slots[0] = (slot_t){.game=42,.state=1,.rank=1};
 covers_slots[1] = (slot_t){.game=44,.state=1,.rank=2};
 covers_slots[2] = (slot_t){.game=45,.state=1,.rank=2};
 LightLock_Unlock(&covers_list_lock);
 assert(covers_selected_status(42,&status,&percent,&ahead) && status==BB_COVER_GETTING && percent>=0 && percent<100);
 assert(covers_selected_status(43,&status,&percent,&ahead) && status==BB_COVER_READY && percent==-1);
 assert(covers_selected_status(44,&status,&percent,&ahead) && status==BB_COVER_QUEUED && ahead==0);
 assert(covers_selected_status(45,&status,&percent,&ahead) && status==BB_COVER_QUEUED && ahead==1);
 covers_lock();
 assert(!covers_transfers(progress) && progress[1].bytes > 0);
 assert(covers_selected_status(45,&status,&percent,&ahead) && status==BB_COVER_QUEUED && ahead==1);
 assert(!covers_selected_status(99,&status,&percent,&ahead) && status==BB_COVER_QUEUED && ahead==1);
 LightLock_Unlock(&covers_list_lock);
 assert(request(0, THUMB_URL "cover.png", &http, &aborted) == CURLE_OK && http == 200 && !aborted);
 __atomic_store_n(&covers_core->fg_jobs, 0, __ATOMIC_RELAXED);
 while (!atomic_load(&receives_resumed)) { assert(osGetTime() < deadline); usleep(100); }
 covers_paused = true;
 assert(!pthread_join(test_threads[1], NULL));
 covers_resume();
 launch_during_transfer();
 assert(covers_stop_wait() && covers_exit());
 assert(!access(COVER_STATE, F_OK));   // exit persisted the history left pending at launch
 puts("PASS concurrent curl lanes, lane-local failures, one offline notice, and fill pause/resume");
}
