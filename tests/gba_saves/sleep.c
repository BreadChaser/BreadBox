/* Exercise pinned libctru dispatch with an event producer racing core frames.
 * This tests caller-thread ownership, not hardware APT scheduling. */
#include <assert.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
static _Atomic unsigned aptFlags;
#define FLAG_SHOULDSLEEP 1
#define FLAG_SLEEPING 2
#define APTHOOK_ONSLEEP 1
#define APTHOOK_ONWAKEUP 2
static int aptSleepEvent;
static pthread_t main_thread;
static bool core_running;
static unsigned saves;
static void aptCallHook(int hook) {
 assert(pthread_equal(main_thread,pthread_self()));assert(!core_running);
 if(hook==APTHOOK_ONSLEEP)++saves;
}
static int envGetAptAppId(void){return 0;}
static void APT_ReplySleepNotificationComplete(int n){(void)n;}
static void LightEvent_Wait(int *p){(void)p;}
static bool aptIsActive(void){return true;}
static void GSPGPU_SetLcdForceBlack(int n){(void)n;}
static void aptHandleJumpToHome(void){}
static bool aptShouldClose(void){return false;}
#include "apt-dispatch.inc"
/* The event thread races the frames from its first notification on. The frames wait for it to be running and go on
 * (yielding) until it has caused a few sleeps: on a loaded host it may get no CPU during the first 100000 frames
 * (2026-11-25: 26 of 500 runs on a 16-core build host with every core busy), and that is scheduling, not a race. */
#define WANT_SLEEPS 3u
#define MAX_FRAMES 20000000u
static atomic_bool stop,started;
static void *events(void *p) {
 (void)p;atomic_store(&started,true);
 while(!atomic_load(&stop))atomic_fetch_or(&aptFlags,FLAG_SHOULDSLEEP);
 return NULL;
}
int main(void) {
 main_thread=pthread_self();pthread_t event;assert(!pthread_create(&event,NULL,events,NULL));
 while(!atomic_load(&started))sched_yield();
 unsigned i=0;
 for(;i<MAX_FRAMES&&(i<100000||saves<WANT_SLEEPS);i++) {
  core_running=true;for(volatile unsigned n=0;n<10;n++){}
  core_running=false;assert(aptMainLoop());
  if(i>=100000)sched_yield();   /* the event thread's turn */
 }
 atomic_store(&stop,true);assert(!pthread_join(event,NULL));assert(saves>=WANT_SLEEPS);
 printf("Pinned libctru sleep hooks: main-thread single-writer during %u frames + %u concurrent APT sleeps: PASS\n",i,saves);
}
