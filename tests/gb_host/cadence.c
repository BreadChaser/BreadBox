#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include "gb_stereo_ctr.c"

bool g_new3ds;
static float slider;
static bool skipped, rights = true, closing, abandoned;
static char report[256];
static C3D_Tex right_texture, left_texture;
static bool busy, fail_gpu, retire_blocked;
static size_t free_linear = SIZE_MAX;
static unsigned waits, live_buffers, allocation_attempts, texture_attempts;
static bool in_frame, gpu_live;
static unsigned holds;
static bool hold_closes = true;

bool gspHasGpuRight(void) { return rights; }
bool aptShouldClose(void) { return closing; }
void bb_exit_abandon(void) { abandoned = true; }
bool bb_exit_abandoned(void) { return abandoned; }
void video_hold(void) { assert(!closing); if(hold_closes) in_frame = false; ++holds; }
bool video_gpu_wait_readers(void)
{
 if(retire_blocked)return false;
 if(busy){assert(rights); busy = false; ++waits;}
 return true;
}
bool video_gpu_retire(void)
{
 if(closing)in_frame = false;
 return !in_frame && video_gpu_wait_readers();
}
#ifdef BB_UI_FIXTURES
bool video_gpu_frame_open(void) { return in_frame; }
static u64 watch_time;
static unsigned watchdog_warnings;
Thread threadCreate(void (*entry)(void *), void *arg, size_t stack, int prio, int core, bool detached)
{ (void)entry; (void)arg; (void)stack; (void)prio; (void)core; (void)detached; return NULL; }
int threadJoin(Thread t, u64 timeout) { (void)t; (void)timeout; return 0; }
void threadFree(Thread t) { (void)t; }
void svcSleepThread(int64_t ns)
{
 watch_time += ns / 1000000;
 if(watch_time % 5000 == 0)watch_run = false;
}
u64 osGetTime(void) { return watch_time; }
bool video_gpu_has_previous(void) { return busy; }
#endif

float slider_get(void) { return slider; }
bool bb_retro_ctr_frame_skipped(void) { return skipped; }
static u64 clock_now;
u64 svcGetSystemTick(void) { return clock_now; }
size_t linearSpaceFree(void) { return free_linear; }
uint32_t vramSpaceFree(void) { return 4096 * 1024; }
size_t bb_mem_heap_largest(void) { return 1024 * 1024; }
void *linearAlloc(size_t size) { ++allocation_attempts; ++live_buffers; return malloc(size); }
void linearFree(void *ptr) { assert(live_buffers); --live_buffers; free(ptr); }
static bool texture_init(void)
{
 assert(!in_frame && !gpu_live);
 ++texture_attempts;
 gpu_live = !fail_gpu;
 return gpu_live;
}
static void texture_release(void)
{
 assert(!in_frame && gpu_live && !busy && !retire_blocked);
 gpu_live = false;
}

bool bb_gb_stereo_cpu_init(void) { return texture_init(); }
void bb_gb_stereo_cpu_release(void) { texture_release(); }
C3D_Tex *bb_gb_stereo_cpu_draw(const uint16_t *eye, bool right, bool filter)
{
 assert(in_frame && gpu_live && eye && !closing);
 (void)filter;
 return right ? &right_texture : &left_texture;
}

void log_printf(const char *format, ...)
{
 va_list args;
 va_start(args,format);
 vsnprintf(report,sizeof(report),format,args);
 va_end(args);
#ifdef BB_UI_FIXTURES
 watchdog_warnings += strstr(report, "WATCHDOG") != NULL;
#endif
}

static unsigned extra_ms = 2;
static const bb_retro_stereo_ops *const ops = &bb_gb_stereo_ops;
static u64 ms(unsigned n) { return (uint64_t)n * SYSCLOCK_ARM11 / 1000; }

/* Measure shown mono, pairs and real skips like the runner. A shown mono frame
 * also supplies an estimate that excludes the upload and present. */
static bool step(float strength, unsigned mono, unsigned unshown, bool normal)
{
 slider = strength;
 skipped = false;
 ops->disarm();
 ops->prepare(normal,true);
 bb_gb_stereo_cadence(&skipped);
 bb_gb_stereo_request request = {0};
 if(bb_gb_stereo_environment(BB_GB_STEREO_REQUEST,&request)){
  assert(request.row && request.left != NULL && request.right != NULL);
  bb_gb_stereo_environment(BB_GB_STEREO_COMPLETE,NULL);
 }
 in_frame = true;
 bool paired = ops->upload(BB_GB_STEREO_WIDTH,BB_GB_STEREO_HEIGHT,256,256,false);
 in_frame = false;
 assert(!paired || (slider && !skipped && normal));
 clock_now += SYSCLOCK_ARM11 / 60;
 ops->measure(ms(skipped ? unshown : mono + extra_ms * paired),ms(unshown),!skipped,paired);
 return paired;
}

static unsigned play(unsigned frames, float slider_value, unsigned mono, unsigned unshown, bool normal)
{
 unsigned pairs = 0;
 while(frames--)pairs += step(slider_value,mono,unshown,normal);
 return pairs;
}

static void reset_test(void)
{
 ops->release();
 assert(!live_buffers && !gpu_live && !abandoned);
 skipped = false;
 g_new3ds = true;
 extra_ms = 2;
}

static void check_modes(void)
{
 reset_test();
 assert(play(350,1,9,9,true) > 300 && stereo.mode == 60);
 ops->report();
 assert(strstr(report,"extra_samples=60") && strstr(report,"late=0 rejected=0 failed=0"));
 reset_test();
 assert(play(300,0,14,14,true) == 0);
 unsigned pairs = play(350,1,14,14,true);
 assert(pairs > 150 && pairs < 180 && stereo.mode == 30);
 reset_test();
 g_new3ds = false;
 extra_ms = 10;
 assert(play(540,1,13,13,true) == 0);
 assert(stereo.too_slow && !stereo.mode && !live_buffers && !gpu_live);
}

/* The measured cost decides in both directions: a cautious start at 30 goes to 60 when the pairs fit, a heavy scene steps
 * down to 30 and does not come back while heavy, and a light one brings it back after the hold; one change per move. */
static unsigned mode_changes(unsigned frames, unsigned mono)
{
 unsigned changes = 0, last = stereo.mode;
 while(frames--){
  step(1, mono, mono, true);
  if(stereo.mode != last){ ++changes; last = stereo.mode; }
 }
 return changes;
}
static void check_governor_both_ways(void)
{
 reset_test();
 g_new3ds = false;                      /* the Old: a game of 10 ms does not fit 60 on the first estimate (6 ms) */
 extra_ms = 2;                          /* but the measured two eyes cost 2 ms: a 12 ms pair fits */
 assert(mode_changes(30, 10) == 0 && stereo.mode == 0);  /* calibration: flat */
 unsigned changes = mode_changes(200, 10);
 assert(stereo.mode == 60 && changes == 2);              /* flat -> 30 -> 60, within a few seconds of 30 */
 assert(mode_changes(600, 10) == 0 && stereo.mode == 60);/* and it stays */
 extra_ms = 8;                          /* a heavy scene: an 18 ms pair */
 assert(mode_changes(400, 10) == 1 && stereo.mode == 30); /* one step down, no flicker back while heavy */
 extra_ms = 2;                          /* light again */
 assert(mode_changes(200, 10) == 1 && stereo.mode == 60);/* one step up after the hold */
 assert(mode_changes(600, 10) == 0 && stereo.mode == 60);
}

/* Slider down while 3D runs: both buffers and both textures are given back, no eye is left to draw. */
static void check_slider_down(void)
{
 reset_test();
 assert(play(70,1,5,5,true) > 20 && gpu_live && live_buffers == 1);
 assert(ops->texture(false) && ops->texture(true));
 play(3,0,5,5,true);
 assert(!live_buffers && !gpu_live && !ops->texture(false) && !ops->texture(true));
 assert(play(70,1,5,5,true) > 20 && gpu_live && live_buffers == 1);   /* and 3D comes back with the slider */
}

static void check_memory_retry(bool texture_failure)
{
 reset_test();
 if(texture_failure)fail_gpu = true;
 else free_linear = 0;
 assert(play(50,1,5,5,true) == 0);
 assert(stereo.failed && !live_buffers && !gpu_live);
 unsigned allocations = allocation_attempts, textures = texture_attempts;
 fail_gpu = false;
 free_linear = SIZE_MAX;
 assert(play(100,1,5,5,true) == 0);   /* no allocation on each flat frame */
 assert(allocation_attempts == allocations && texture_attempts == textures);
 assert(play(180,1,5,5,true) > 50);   /* same slider position, memory is available again */
 assert(!stereo.failed && live_buffers == 1 && gpu_live);
}

static void check_pair_calibration(void)
{
 reset_test();
 assert(play(30,0,5,5,true) == 0);
 unsigned paired = 0;
 while(paired < GB3D_SETTLE){
  paired += step(1,5,5,true);
  assert(!stereo.eye_known);
 }
 /* A single slow pair must not fix the added-eye estimate. */
 assert(step(1,14,14,true));
 assert(step(1,5,5,true) && !stereo.eye_known && stereo.pair.count == 2);
 assert(play(GB3D_PAIR_WINDOW,1,5,5,true) == GB3D_PAIR_WINDOW);
 assert(stereo.eye_known && stereo.extra_cost == ms(7) - ms(5));
}

static void check_recovery_30(void)
{
 reset_test();
 extra_ms = 5;
 assert(play(75,1,5,5,true) > 30 && stereo.eye_known);
 play(240,1,15,13,true);   /* 20 + 13 ms exceeds the 30-pair budget with margin */
 assert(stereo.too_slow && !live_buffers && !gpu_live);
 /* Mono takes 12 ms, the eye 5 ms, and a skipped frame 8 ms. There is
  * room for 30 pairs with margin, even though 12 + 5 + 12 would refuse. */
 unsigned pairs = play(500,1,12,8,true);
 assert(pairs > 130 && pairs < 245 && stereo.mode == 30);
 assert(stereo.backoff);
 assert(play(450,1,12,8,true) == 225);
 assert(!stereo.backoff && stereo.mode == 30);
 play(240,1,15,13,true);
 assert(stereo.too_slow && stereo.backoff == GB3D_RETRY_FIRST);
}

static void check_stale_admission(void)
{
 reset_test();
 g_new3ds = false;
 extra_ms = 8;
 assert(play(65,1,13,13,true) == 0 && stereo.too_slow);
 assert(play(60,1,3,3,true) == 0);    /* old light window would admit immediately */
 stereo.retry_in = 1;
 clock_now += SYSCLOCK_ARM11 * 2;
 assert(!step(1,15,15,true) && !stereo.mode && !gpu_live);
 assert(play(40,1,15,15,true) == 0 && stereo.too_slow);
 assert(!stereo.mode && !gpu_live);
}

static void check_stale_review(bool pause, bool gap)
{
 reset_test();
 assert(play(80,1,5,5,true) > 30 && stereo.mode == 60);
 assert(play(65,1,16,16,true) == 65);   /* heavy samples, periodic review not due yet */
 stereo.review = 0;
 if(pause){
  ops->pause(true);
  ops->pause(false);   /* shorter than the timer can detect */
 } else if(gap)
  clock_now += SYSCLOCK_ARM11 * 2;
 else
  assert(play(40,1,40,40,false) == 0);  /* fast forward or rewind: no samples */
 assert(step(1,5,5,true) && stereo.mode == 60);
 assert(play(40,1,5,5,true) == 40 && stereo.mode == 60);
}

#ifdef BB_UI_FIXTURES
static void check_watchdog(void)
{
 reset_test();
 ops->pause(true);
 watch_run = true;
 watch_main(NULL);  /* five seconds without a gameplay present during Pause */
 assert(!watchdog_warnings);
 ops->pause(false);
 watch_run = true;
 watch_main(NULL);
 assert(watchdog_warnings == 1);   /* a real stall still trips it */
}
#endif

static void check_closing(bool with_rights, bool pending_reader)
{
 reset_test();
 assert(play(70,1,5,5,true) > 20 && gpu_live && live_buffers == 1);
 closing = true, rights = with_rights, retire_blocked = pending_reader;
 unsigned h = holds;
 ops->release();
 assert(holds == h && !live_buffers);
 assert(gpu_live == pending_reader && abandoned == pending_reader);
 if(pending_reader){
  /* Terminal process exit owns the remaining texture. */
  retire_blocked = false;
  texture_release();
  abandoned = false;
 }
 closing = false, rights = true;
}

int main(void)
{
 check_modes();
 check_governor_both_ways();
 check_slider_down();
 check_memory_retry(false);
 check_memory_retry(true);
 check_pair_calibration();
 check_recovery_30();
 check_stale_admission();
 check_stale_review(false,false);
 check_stale_review(true,false);
 check_stale_review(false,true);
#ifdef BB_UI_FIXTURES
 check_watchdog();
#endif

 check_closing(true,false);
 check_closing(false,false);
 check_closing(true,true);
 check_closing(false,true);
 reset_test();
 assert(waits == 0);
 puts("Game Boy stereo admission, recovery, cadence invalidation, watchdog and texture retirement: PASS");
}
