// Exercise the actual engine entry point against a host-only worker substitute.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <stddef.h>
#include "libretro.h"
#include "app_log.h"
#include "rewind.h"
#include "presets.h"
#include "app_main.h"
#include "bb_platform.h"
#include "statefile.h"
typedef int s32;
typedef void *Thread;
typedef int LightEvent;
#define RESET_ONESHOT 0
#define CUR_THREAD_HANDLE 0
bool g_new3ds;
static bool allow_rewind;
static unsigned serialized, allocated, workers, joined;
game_preset_options_t game_capabilities(void)
{
 return (game_preset_options_t){.rewind=allow_rewind};
}
size_t retro_serialize_size(void) { serialized++; return 64; }
bool retro_serialize(void *p,size_t n) { (void)p; (void)n; serialized++; return true; }
bool retro_unserialize(const void *p,size_t n) { (void)p; (void)n; return true; }
state_result_t state_last_result;
void log_printf(const char *fmt,...) { (void)fmt; }
static void LightEvent_WaitTimeout(LightEvent *e,long long ns) { (void)e; (void)ns; }
static void LightEvent_Init(LightEvent *e,int mode) { (void)e; (void)mode; }
static void LightEvent_Signal(LightEvent *e) { (void)e; }
static void svcGetThreadPriority(s32 *p,int handle) { (void)p; (void)handle; }
static void svcSleepThread(long long ns) { (void)ns; }
static Thread threadCreate(void (*fn)(void*),void *arg,size_t stack,int priority,int cpu,bool detached)
{ (void)fn;(void)arg;(void)stack;(void)priority;(void)cpu;(void)detached;workers++;return (Thread)1; }
void bb_platform_join_save(void *t) { assert(t == (Thread)1 && rewind_active()); joined++; }
static void threadFree(Thread t) { assert(t == (Thread)1 && joined == 1); }
static void *count_malloc(size_t n) { allocated++;return malloc(n); }
static void *count_calloc(size_t n,size_t s) { allocated++;return calloc(n,s); }
#define malloc count_malloc
#define calloc count_calloc
void cheats_game_reset(void){}
#include "rewind_vram_stub.h"
#define SYSCLOCK_ARM11 268111856ULL
static uint64_t test_tick;
static uint64_t svcGetSystemTick(void) { return test_tick; }
static double test_fps = 59.94;
void retro_get_system_av_info(struct retro_system_av_info *av) { av->timing.fps = test_fps; }
void pica_thread_sync(void) {}
#include "../../systems/ps1/rewind.c"
psx3d_skip_state psx3d_skip;
#undef malloc
#undef calloc
int main(void)
{
 // A future preset/capability mistake still cannot start Old 3DS rewind.
 for(int enabled=0;enabled<2;enabled++) {
  g_new3ds=false;allow_rewind=enabled;
  assert(!rewind_start() && !rewind_active());
  rewind_capture();assert(!rewind_step_direct());rewind_reset();
  assert(!serialized && !allocated && !workers);
 }
 g_new3ds=true;allow_rewind=false;
 assert(!rewind_start() && !serialized && !allocated && !workers);
 allow_rewind=true;
 assert(rewind_start() && rewind_active() && serialized==1 && allocated==3 && workers==1);
 assert(interval == 60);
 for(int i=0;i<59;i++) rewind_capture();
 assert(serialized==1);
 psx3d_skip.pictures++;
 rewind_capture();
 assert(serialized==1);
 rewind_capture();
 assert(serialized==2 && frame_ctr==1);
 busy=false;
 for(int i=0;i<61;i++) { psx3d_skip.pictures++; rewind_capture(); }
 assert(serialized==2);
 psx3d_skip.pictures++;
 rewind_capture();
 assert(serialized==3 && frame_ctr==3);
 busy=false;
 rewind_reset();
 assert(frame_ctr==0);
 rewind_stop();assert(!rewind_active() && joined==1);
 test_fps=50;
 joined=0;
 assert(rewind_start() && interval==50);
 for(int i=0;i<49;i++) rewind_capture();
 assert(serialized==4);
 rewind_capture();
 assert(serialized==5);
 busy=false;
 rewind_stop();
 puts("PASS: production rewind engine rejects Old 3DS before serialization, allocation or worker creation; New start/stop retained");
}
