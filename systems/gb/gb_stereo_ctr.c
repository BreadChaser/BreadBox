/* The optional two eyes for Game Boy and Game Boy Color. GPL-2.0-or-later. */
#include <3ds.h>
#include <citro3d.h>
#include <stdio.h>
#include <string.h>
#include "app_main.h"
#include "cold_code.h"
#include "platform_video.h"
#include "video_close.h"
#include "retro_ctr.h"
#include "gb_stereo_cpu.h"
#include "stereo_cadence.h"
#include "app_log.h"
#include "gb_paths.h"

BB_MENU_OBJECT;


/* Test builds: after the frame boundary no frame may be open where textures are made or deleted (deleting one
 * inside a frame panics in renderqueue.c). A violation is logged and the change skipped, so a session plan can stop on
 * the line instead of the console halting. Release builds rely on the boundary alone. */
#ifdef BB_UI_FIXTURES
bool video_gpu_frame_open(void);
static bool frame_closed(const char *what)
{
 if(!video_gpu_frame_open())
  return true;
 log_printf("gb: layer3d ASSERT %s inside an open frame (skipped)\n", what);
 return false;
}
#else
#define frame_closed(what) true
#endif

#ifdef BB_UI_FIXTURES
/* Test builds: a watchdog for hangs on hardware. Every right-eye step stamps its stage (gb_stereo_cpu.h); when no
 * picture is shown for 3 s the watchdog thread logs the last stage and whether the GPU still has the previous frame
 * queued (the log is flushed per line by its own thread), so a frozen console leaves the step in log.txt. The first
 * number in Dev/gb3d-skip.txt stops the GPU work before that stage (3D then refuses, flat picture). */
static const char *const stage_names[GB3D_STAGES] = {
 "none", "prepare", "3D request", "upload", "eye upload", "eyes drawn", "eyes on the screen", "picture shown"
};
static volatile unsigned watch_stage, watch_frames, skip_from;
static bool watch_run, watch_paused;
static Thread watch_thread;

void bb_gb_stereo_stage(unsigned stage) { watch_stage = stage; }
bool bb_gb_stereo_skip(unsigned stage) { return skip_from && stage >= skip_from; }

static void watch_main(void *unused)
{
 (void)unused;
 unsigned seen = __atomic_load_n(&watch_frames, __ATOMIC_RELAXED);
 u64 since = osGetTime();
 bool told = false;
 while(__atomic_load_n(&watch_run, __ATOMIC_ACQUIRE)){
  svcSleepThread(250000000LL);
  if(!__atomic_load_n(&watch_run, __ATOMIC_ACQUIRE))
   break;
  unsigned frames = __atomic_load_n(&watch_frames, __ATOMIC_RELAXED);
  if(__atomic_load_n(&watch_paused, __ATOMIC_ACQUIRE) || frames != seen){
   seen = frames, since = osGetTime(), told = false;
   continue;
  }
  if(!told && osGetTime() - since > 3000){
   unsigned stage = watch_stage < GB3D_STAGES ? watch_stage : 0;
   log_printf("gb: layer3d WATCHDOG no picture for 3 s after %u: last stage %u (%s), previous GPU frame %s\n",
       seen, stage, stage_names[stage], video_gpu_has_previous() ? "still queued" : "done");
   told = true;
  }
 }
}

static const char skip_file[] __attribute__((section(".bb_menu.rodata.gb_skip_file"))) = BBP_GB_SKIP_FILE;
static __attribute__((noinline, section(".bb_menu.text.open_skip_file")))
FILE *open_skip_file(void)
{
 FILE *f = fopen(skip_file, "r");
 return f ? f : fopen(BBP_LEGACY_GB_SKIP_FILE, "r");
}

static void watch_start(void)
{
 FILE *f = open_skip_file();
 unsigned from = 0;
 if(f){
  if(fscanf(f, "%u", &from) != 1)
   from = 0;
  fclose(f);
 }
 skip_from = from;
 if(watch_thread)
  return;
 __atomic_store_n(&watch_run, true, __ATOMIC_RELEASE);
 /* New: core 2. Old: the app's core 0 at the lowest priority (core 1 held up GSP events there, log.c): it runs only
  * while the main thread waits, which is exactly when a hang has to be told. */
 watch_thread = threadCreate(watch_main, NULL, 8 * 1024, g_new3ds ? 0x30 : 0x3f, g_new3ds ? 2 : 0, false);
 log_printf("gb: layer3d test watchdog %s, GPU work stops before stage %u (%s)\n", watch_thread ? "on" : "not started",
     from, from < GB3D_STAGES ? stage_names[from] : "none");
}

static void watch_stop(void)
{
 if(!watch_thread)
  return;
 __atomic_store_n(&watch_run, false, __ATOMIC_RELEASE);
 threadJoin(watch_thread, U64_MAX);
 threadFree(watch_thread);
 watch_thread = NULL;
}
static void watch_frame(void)
{
 bb_gb_stereo_stage(GB3D_PRESENTED);
 __atomic_add_fetch(&watch_frames, 1, __ATOMIC_RELAXED);
}
static void watch_pause(bool paused)
{
 /* A short pause or HOME/sleep can finish entirely between watchdog polls. */
 __atomic_add_fetch(&watch_frames, 1, __ATOMIC_RELAXED);
 __atomic_store_n(&watch_paused, paused, __ATOMIC_RELEASE);
}
#else
#define watch_start() ((void)0)
#define watch_stop() ((void)0)
#define watch_frame() ((void)0)
#define watch_pause(paused) ((void)(paused))
#endif

/* The CPU compositor behind BB_GB_LAYER3D: the core composes both finished eyes (the left one too, so the core's own
 * picture, the one postcards, Continue, rewind and the pause card use, stays the flat one); gb_stereo_cpu.c uploads
 * each into its own texture like the flat picture. */
typedef struct {
 uint16_t left[BB_GB_STEREO_WIDTH * BB_GB_STEREO_HEIGHT];
 uint16_t right[BB_GB_STEREO_WIDTH * BB_GB_STEREO_HEIGHT];
 bb_gb_stereo_row row;
} retro_stereo_buffer;

static struct {
 C3D_Tex *texture[2];   /* left, right */
 retro_stereo_buffer *buffer;
 gba_costs mono, pair, skipped;
 uint64_t mono_cost, extra_cost, learn_from, mono_skipped;
 unsigned strength, mode, phase, review;
 bb_stereo_tally tally;
 bool requested;
 bool complete, failed, memory_reported;
 bool gpu_ready;
 bool eye_known;  /* extra_cost is the two eyes' learned cost */
 bool too_slow;   /* the game has no time for two eyes here: flat, retried after a calm stretch */
 bool normal;     /* this frame is normal play (not fast forward or rewind): only then it is measured */
 unsigned retry_in, backoff;   /* flat: frames until the next look for room; doubles each time 3D falls flat again */
 unsigned hold_up;   /* frames after a measured step down to 30 before a step back up to 60 is looked at */
 unsigned settle, quiet, calm, learn_left; /* first pairs, frames after an interruption, and steady recovery frames */
 uint64_t last_measure;
} stereo BB_SESSION_BSS;

enum {
 GB3D_SETTLE = 3,
 GB3D_LEARN_FRAMES = 2 * BB_STEREO_CALIBRATION,
 GB3D_PAIR_WINDOW = 12,          /* enough pairs to reject startup or a single scene-change spike */
 GB3D_RETRY_FIRST = 180,         /* first retry after about 3 seconds of normal play */
 GB3D_RETRY_MAX = 3600,
 GB3D_CALM = 2 * BB_STEREO_REVIEW,
};

/* The eye textures are made and freed only between frames, in prepare and at the session's end: upload runs inside a
 * frame, and a texture still read by queued GPU work must not be freed. */
static bool stereo_gpu_setup(void)
{
 if(stereo.gpu_ready)
  return true;
 video_hold();   /* a frame boundary first: never make or delete a texture inside an open frame */
 if(!frame_closed("setup") || !video_gpu_accepting())
  return false;
 stereo.gpu_ready = bb_gb_stereo_cpu_init();   /* two linear textures, no render target */
 if(stereo.gpu_ready)
  watch_start();
 log_printf("gb: layer3d CPU setup %s, VRAM %uK linear %uK free\n", stereo.gpu_ready ? "ok" : "failed",
     (unsigned)(vramSpaceFree() / 1024), (unsigned)(linearSpaceFree() / 1024));
 return stereo.gpu_ready;
}

static bool stereo_drop_gpu(void)
{
 if(!stereo.gpu_ready)
  return true;
 if(video_gpu_accepting())
  video_hold();
 if(!frame_closed("release") || !video_gpu_retire())
  return false;
 bb_gb_stereo_cpu_release();
 stereo.gpu_ready = false;
 return true;
}

static void stereo_drop_picture(void)
{
 if(stereo.buffer)linearFree(stereo.buffer);
 stereo.buffer = NULL;
 stereo.texture[0] = stereo.texture[1] = NULL;
}

static void stereo_release(void)
{
 watch_stop();
 watch_pause(false);
 if(!stereo_drop_gpu())bb_exit_abandon();
 stereo_drop_picture();
 memset(&stereo,0,sizeof(stereo));
}

/* The first pair pays for neither allocation: input buffer one frame, texture the next. */
static bool stereo_buffer(void)
{
 if(stereo.buffer)
  return true;
 size_t linear_free = linearSpaceFree();
 if(!stereo.memory_reported){
  log_printf("gb: layer3d memory largest_heap=%zu linear_free=%zu input_bytes=%zu\n",
      bb_mem_heap_largest(),linear_free,sizeof(*stereo.buffer));
  stereo.memory_reported = true;
 }
 if(linear_free >= sizeof(*stereo.buffer))
  stereo.buffer = linearAlloc(sizeof(*stereo.buffer));
 if(!stereo.buffer)
  return false;
 memset(stereo.buffer,0,sizeof(*stereo.buffer));
 return true;
}

static void clear_costs(gba_costs *costs)
{
 costs->count = costs->next = 0;
}

static void stereo_retry_later(bool failed)
{
 stereo.failed = failed;
 stereo.too_slow = !failed;
 stereo.requested = stereo.complete = false;
 stereo.mode = stereo.phase = stereo.review = stereo.calm = stereo.hold_up = 0;
 stereo.learn_from = 0;
 clear_costs(&stereo.mono);
 clear_costs(&stereo.skipped);
 clear_costs(&stereo.pair);
 stereo.backoff = stereo.backoff ? stereo.backoff * 2 : GB3D_RETRY_FIRST;
 if(stereo.backoff > GB3D_RETRY_MAX)
  stereo.backoff = GB3D_RETRY_MAX;
 stereo.retry_in = stereo.backoff;
}

static void stereo_refuse(void)
{
 stereo_retry_later(true);
 log_printf("gb: layer3d eyes unavailable: flat picture, next look in %u s\n", stereo.backoff / 60);
}

/* Called immediately before a core run, after the clock decided if the frame is due. */
bool bb_gb_stereo_environment(unsigned cmd, void *data)
{
 if(cmd == BB_GB_STEREO_COMPLETE){
  stereo.complete = stereo.strength && stereo.buffer && !bb_retro_ctr_frame_skipped() && video_gpu_accepting();
  return true;
 }
 if(cmd != BB_GB_STEREO_REQUEST || !stereo.requested || bb_retro_ctr_frame_skipped() || !video_gpu_accepting() ||
    !stereo.buffer)
  return false;
 bb_gb_stereo_stage(GB3D_REQUEST);
 *(bb_gb_stereo_request *)data = (bb_gb_stereo_request){
  .row = &stereo.buffer->row, .strength = stereo.strength,
  .left = stereo.buffer->left, .right = stereo.buffer->right};
 return true;
}

void bb_gb_stereo_cadence(bool *skip)
{
 if(!stereo.requested)
  return;
 stereo.tally.late += *skip;
 gba_stereo_draw(stereo.mode, &stereo.phase, *skip, false, skip);
}

/* Discontinuities are handled before admission/review. In an existing 3D
 * session keep the picture cadence and wait for new paired measurements. */
static void stereo_invalidate(void)
{
 clear_costs(&stereo.mono);
 clear_costs(&stereo.pair);
 clear_costs(&stereo.skipped);
 stereo.eye_known = false;
 stereo.extra_cost = stereo.learn_from = stereo.mono_skipped = 0;
 stereo.review = stereo.calm = 0;
 stereo.quiet = GB3D_SETTLE;
 stereo.last_measure = 0;
}

static void stereo_pause(bool paused)
{
 watch_pause(paused);
 stereo_invalidate();
}

static void stereo_review_flat(uint64_t frame, uint64_t ms)
{
 if(stereo.mono.count < BB_STEREO_CALIBRATION || (stereo.retry_in && --stereo.retry_in))
  return;
 uint64_t mono = gba_cost_median(&stereo.mono);
 uint64_t skipped = gba_cost_median(&stereo.skipped);
 /* First estimate of what both eyes add to the game's own frame: New 3DS 2.5 ms, Old 6 ms. Measured on the White (New
  * mode and Old mode, three games, pairs of both eyes): New 1.8-2.3 ms, Old mode 5.1 ms (one game; the others were too
  * heavy to enter 3D). Rounded up. The measured pair replaces it after the first pairs, and a pair that fits brings 30
  * back to 60, so the guess only has to avoid starting too bold. */
 uint64_t extra = stereo.eye_known ? stereo.extra_cost : SYSCLOCK_ARM11 / (g_new3ds ? 400 : 166);
 bool retrying = stereo.failed || stereo.too_slow;
 unsigned mode = gba_stereo_mode(mono, extra, 0, skipped, frame, (retrying ? 3 : 1) * ms);
 stereo.mono_cost = mono;
 if(!mode){
  if(retrying){
   stereo.retry_in = GB3D_RETRY_FIRST;
   return;
  }
  stereo_retry_later(false);
  log_printf("gb: layer3d too slow here (game %.1f ms, eyes %.1f ms): flat picture, next look in %u s\n",
             mono * (1000.0 / SYSCLOCK_ARM11), extra * (1000.0 / SYSCLOCK_ARM11), stereo.backoff / 60);
  return;
 }
 stereo.mode = mode;
 stereo.learn_from = mono;
 stereo.learn_left = GB3D_LEARN_FRAMES;
 stereo.mono_skipped = skipped;
 stereo.settle = GB3D_SETTLE;
 stereo.failed = stereo.too_slow = false;
 clear_costs(&stereo.pair);
 clear_costs(&stereo.skipped);
 if(retrying)
  log_printf("gb: layer3d room again (game %.1f ms): %u pairs\n", mono * (1000.0 / SYSCLOCK_ARM11), mode);
}

static void stereo_review_pairs(uint64_t frame, uint64_t ms)
{
 if(stereo.review || stereo.pair.count < GB3D_PAIR_WINDOW ||
    (stereo.mode == 30 && stereo.skipped.count < GB3D_PAIR_WINDOW))
  return;
 uint64_t pair = gba_cost_median(&stereo.pair);
 if(stereo.learn_from){
  stereo.extra_cost = pair > stereo.learn_from ? pair - stereo.learn_from : 0;
  stereo.eye_known = true;
  stereo.learn_from = 0;
 }
 uint64_t skipped = stereo.mode == 30 ? gba_cost_median(&stereo.skipped) : stereo.mono_skipped;
 /* A resumed 60-pair session may have no current skipped estimate yet.
  * Use the measured pair conservatively for the first move to 30. */
 if(!skipped)skipped = pair;
 unsigned mode = gba_stereo_mode(pair, 0, 0, skipped, frame, ms);
 if(!mode){
  stereo_retry_later(false);
  log_printf("gb: layer3d too slow here (pair %.1f ms): flat picture, next look in %u s\n",
             pair * (1000.0 / SYSCLOCK_ARM11), stereo.backoff / 60);
 } else if(stereo.mode == 60 && mode == 30){
  stereo.mode = 30;
  stereo.calm = 0;
  stereo.hold_up = GB3D_CALM;
  stereo.settle = GB3D_SETTLE;
  clear_costs(&stereo.pair);
  clear_costs(&stereo.skipped);
 } else if(stereo.mode == 30 && !stereo.hold_up && gba_stereo_mode(pair, 0, 0, skipped, frame, 3 * ms) == 60){
  /* The measured pair fits a whole frame with twice the margin that steps down: back to 60 (a cautious first
   * estimate, or a scene that has become lighter). The band between the two margins keeps it from flickering. */
  stereo.mode = 60;
  stereo.settle = GB3D_SETTLE;
  clear_costs(&stereo.pair);
  clear_costs(&stereo.skipped);
  log_printf("gb: layer3d measured pair %.1f ms fits: 60 pictures a second\n", pair * (1000.0 / SYSCLOCK_ARM11));
 } else {
  stereo.review = BB_STEREO_REVIEW;
  if(stereo.calm >= GB3D_CALM)
   stereo.backoff = 0;
 }
}

static void stereo_prepare(bool normal, bool screen)
{
 bb_gb_stereo_stage(GB3D_PREPARE);
 stereo.requested = stereo.complete = false;
 if((!normal && stereo.normal) ||
    (stereo.last_measure && svcGetSystemTick() - stereo.last_measure > SYSCLOCK_ARM11 / 10))
  stereo_invalidate();
 stereo.normal = normal;
 if(!normal || !video_gpu_accepting()){
  stereo.strength = 0;
  return;
 }
 float slider = screen ? slider_get() : 0;
 unsigned strength = slider > .01f ? (unsigned)(slider * 256.0f) : 0;
 stereo.strength = strength > 256 ? 256 : strength;
 if(!strength){
  if(stereo.mode || stereo.backoff)
   stereo_invalidate();
  stereo.mode = stereo.phase = 0;
  stereo.failed = stereo.too_slow = false;
  stereo.backoff = stereo.retry_in = 0;
 } else if(stereo.mode)
  stereo_review_pairs(SYSCLOCK_ARM11 / 60, SYSCLOCK_ARM11 / 1000);
 else
  stereo_review_flat(SYSCLOCK_ARM11 / 60, SYSCLOCK_ARM11 / 1000);
 if(!stereo.mode){
  if(!stereo_drop_gpu())bb_exit_abandon();
  stereo_drop_picture();
  return;
 }
 if(!stereo.buffer){
  if(!stereo_buffer())stereo_refuse();
 } else if(!stereo.gpu_ready){
  if(!stereo_gpu_setup()){
   stereo_refuse();
   stereo_drop_picture();
  }
 } else
  stereo.requested = true;
}

static void stereo_disarm(void)
{
 stereo.requested = stereo.complete = false;
}

static void *stereo_texture(bool right)
{
 if(right)
  bb_gb_stereo_stage(GB3D_ON_SCREEN);   /* the runner draws each eye from its texture */
 return stereo.texture[right];
}

static void stereo_measure(uint64_t cost, uint64_t unshown_cost, bool shown, bool layered)
{
 bool skip = bb_retro_ctr_frame_skipped();
 stereo.last_measure = svcGetSystemTick();
 if(shown){
  watch_frame();
  bb_stereo_tally_picture(&stereo.tally, stereo.requested, layered);
 }
 if(!stereo.normal)
  return;
 if(stereo.quiet){
  --stereo.quiet;
  return;
 }
 if(!stereo.mode){
  if(shown){
   gba_cost_add(&stereo.mono, cost);
   /* Subtract measured upload and present. This still includes the core's
    * normal rendering cost, so it is conservative for a genuinely skipped frame. */
   gba_cost_add(&stereo.skipped, unshown_cost);
  }
  return;
 }
 if(stereo.learn_from && !--stereo.learn_left)
  stereo.learn_from = 0;
 if(skip)
  gba_cost_add(&stereo.skipped, cost);
 if(layered && shown){
  if(stereo.settle)
   --stereo.settle;
  else
   gba_cost_add(&stereo.pair, cost);
 }
  BB_STEREO_ADVANCE_REVIEW(stereo.review);
 if(stereo.hold_up)
  --stereo.hold_up;
 if(shown && !layered && stereo.requested)
  stereo.calm = 0;
 else if((skip || layered) && stereo.pair.count >= GB3D_PAIR_WINDOW && stereo.calm < GB3D_CALM)
  stereo.calm++;
}
static void stereo_report(void)
{
 log_printf("gb: layer3d stereo=%u mono=%u mode=%s mono_median_ms=%.3f extra_ms=%.3f extra_samples=%u late=%u rejected=%u failed=%u\n",
    stereo.tally.shown, stereo.tally.mono, stereo.mode == 60 ? "60" : stereo.mode == 30 ? "30" : "mono",
    stereo.mono_cost * (1000.0 / SYSCLOCK_ARM11), stereo.extra_cost * (1000.0 / SYSCLOCK_ARM11),
    stereo.pair.count, stereo.tally.late, stereo.tally.rejected, stereo.failed);
 stereo.tally = (bb_stereo_tally){0};
}

static bool stereo_upload(unsigned w,unsigned h,unsigned tw,unsigned th,bool filter)
{
 (void)tw;
 (void)th;
 if(!stereo.complete || w != BB_GB_STEREO_WIDTH || h != BB_GB_STEREO_HEIGHT)
  return false;
 if(!stereo.gpu_ready || !video_gpu_accepting())
  return false;
 bb_gb_stereo_stage(GB3D_UPLOAD);
 stereo.texture[0] = bb_gb_stereo_cpu_draw(stereo.buffer->left,false,filter);
 stereo.texture[1] = stereo.texture[0] ? bb_gb_stereo_cpu_draw(stereo.buffer->right,true,filter) : NULL;
 if(!video_gpu_accepting())
  return false;
 if(!stereo.texture[1])
  stereo_refuse();   /* prepare frees the GPU objects, between frames */
 return stereo.texture[1] != NULL;
}

const bb_retro_stereo_ops bb_gb_stereo_ops = {
 .disarm = stereo_disarm, .prepare = stereo_prepare, .upload = stereo_upload,
 .texture = stereo_texture, .measure = stereo_measure, .pause = stereo_pause, .report = stereo_report, .release = stereo_release
};
