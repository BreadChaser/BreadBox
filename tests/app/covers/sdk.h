// Exercise the actual cover lifecycle and curl driver with small SDK substitutes.
#define BB_VERSION "test"
#define PSX3D_COLD
#define COVERS_STOP_DEADLINE_MS 65000
_Bool covers_stop_wait(void);
_Bool covers_stop_wait_apt(void);
_Bool covers_stop_wait_exit(void);
const char *covers_stop_pending(void);
#define COVER_HINT_MAX_ASK 512
void covers_hint(const int *games, int n, unsigned key);
_Bool covers_hint_stale(unsigned key);
#define PSX3D_DIR "."
#define BBP_ROOT "."
#define PATH_LEN 512
#define CUR_THREAD_HANDLE 0
#define RESET_ONESHOT 0
#define R_SUCCEEDED(x) ((x)>=0)
#define GPU_RGB565 0
#define GPU_RGBA8 1
#define GPU_RGBA4 2
#define GPU_LINEAR 0
#define GPU_CLAMP_TO_EDGE 0
#define SYSCLOCK_ARM11 268111856ULL
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <time.h>
#include <sys/stat.h>
#include <unistd.h>
#include <curl/curl.h>
#include "../../../include/breadbox/mem_limits.h"
static bb_mem_limits test_mem_limits = {
	.tier = BB_MEM_OLD_STANDARD, .region_kib = 64u * 1024u,
	.heap_pool_kib = 14u * 1024u, .linear_pool_kib = 19u * 1024u,
	.launch_heap_kib = 2112u, .launch_linear_kib = 4096u,
	.margin_heap_kib = 1024u, .margin_linear_kib = 512u,
};
const bb_mem_limits *bb_memory_limits(void) { return &test_mem_limits; }
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef unsigned long long u64;
typedef int32_t s32;
typedef void *Thread;
#ifdef COVERS_THREADED
#include <pthread.h>
typedef pthread_mutex_t LightLock;
#else
typedef int LightLock;
#endif
typedef int LightEvent;
typedef int aptHookCookie;
typedef enum { APTHOOK_ONSUSPEND, APTHOOK_ONSLEEP, APTHOOK_ONRESTORE, APTHOOK_ONWAKEUP, APTHOOK_ONEXIT } APT_HookType;
typedef struct { void *data; int width, height; } C3D_Tex;
typedef struct { unsigned short width, height; float left, top, right, bottom; } Tex3DS_SubTexture;
#ifdef COVERS_THREADED
typedef struct { char *cover_key, *title, *group; int ndiscs; char *discs[8]; } game_t;
#else
typedef struct { char *cover_key, *title, *group; int ndiscs; char *discs[8]; } game_t;
#endif
static char game_key[256]="cover",game_title[64]="Cover Title";
static game_t game = { .cover_key = game_key, .title = game_title };
static bool sw_nocovers,sw_nonet;
bool dev_remote = true;
// The daily data pack check (datapack.c) has its own host test.
static bool test_datapack_due;
bool datapack_due(void) { return test_datapack_due; }
void datapack_work(int (*fetch)(const char *, const char *, size_t, long *), bool (*stop)(void)) { (void)fetch; (void)stop; }
static bool blocked, g_new3ds;
bool dev_covers_blocked(void) { return blocked; }
static void (*video_pre_draw)(void);
static int cancel_after, sleeps;
#ifdef COVERS_FAKE_TIME
u64 osGetTime(void);
#else
u64 test_clock_skew_ms;   // a test moves the clock forward without sleeping
u64 osGetTime(void) { struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (u64)t.tv_sec*1000+t.tv_nsec/1000000 + test_clock_skew_ms; }
#endif
static void svcSleepThread(long long ns);
#ifndef COVERS_THREADED
static void LightLock_Init(LightLock *l) {*l=0;}
static void LightLock_Lock(LightLock *l) {assert(!*l);*l=1;}
static void LightLock_Unlock(LightLock *l) {assert(*l);*l=0;}
static int LightLock_TryLock(LightLock *l) {if(*l)return 1;*l=1;return 0;}
#else
static void LightLock_Init(LightLock *l) {assert(!pthread_mutex_init(l,NULL));}
static void LightLock_Lock(LightLock *l) {assert(!pthread_mutex_lock(l));}
static void LightLock_Unlock(LightLock *l) {assert(!pthread_mutex_unlock(l));}
static int LightLock_TryLock(LightLock *l) {return pthread_mutex_trylock(l);}
#endif
static void LightEvent_Init(LightEvent *e,int mode) {(void)e;(void)mode;}
static void LightEvent_Signal(LightEvent *e) {(void)e;}
static void LightEvent_WaitTimeout(LightEvent *e,long long ns) {(void)e;(void)ns;usleep(1000);}
static int socInit(void *p,int n) {(void)p;(void)n;return 0;}
static void socExit(void) {}
static void aptHook(aptHookCookie *c,void (*f)(APT_HookType,void*),void *p) {(void)c;(void)f;(void)p;}
static void aptUnhook(aptHookCookie *c) {(void)c;}
/* HOME: what covers_home_frame allows, a rejected press (one-shot), jumps to the HOME Menu */
#define KEY_B (1u << 1)
#define KEY_TOUCH (1u << 20)
static bool closing, gpu_right=true;
static unsigned keys_down, keys_held;static bool hold_on;
static bool aptMainLoop(void) {return !closing;}
static bool aptShouldClose(void) {return closing;}
static bool gspHasGpuRight(void) {return gpu_right;}
static void hidScanInput(void) {}
static unsigned hidKeysDown(void) {unsigned keys=keys_down;keys_down=0;return keys;}
static unsigned hidKeysHeld(void) {unsigned keys=keys_held|(hold_on?KEY_TOUCH:0);keys_held=0;return keys;}
static bool home_allowed=true,home_rejected;static int home_jumps;
static void aptSetHomeAllowed(bool on) {home_allowed=on;}
static bool aptCheckHomePressRejected(void) {bool r=home_rejected;home_rejected=false;return r;}
static void aptJumpToHomeMenu(void) {assert(home_allowed);home_jumps++;}
static void svcGetThreadPriority(s32 *p,int h) {(void)h;*p=0x30;}
static int created_prio[8]={0},created_core[8]={0},creates;   // by lane (the thread argument): what covers_lanes_start asked for
static bool fake_threads;static char fake_th[8];static unsigned freed_threads;   // a test may ask for threads that exist only as handles
static Thread threadCreate(void (*f)(void*),void *p,int n,int prio,int core,bool detached) {(void)f;(void)n;(void)detached;int lane=(int)(intptr_t)p;assert(lane>=0&&lane<8);created_prio[lane]=prio;created_core[lane]=core;creates++;return fake_threads?(Thread)&fake_th[lane]:NULL;}
static int threadJoin(Thread t,long long ns) {(void)t;(void)ns;return 0;}
static void threadFree(Thread t) {(void)t;freed_threads++;}
#if defined(COVERS_CUSTOM_LIBRARY)
// the including test supplies library_get / library_count
#elif defined(COVERS_THREADED)
// Two queue entries may point at the same owned metadata for this fixture.
static const game_t *library_get(int i) {assert(i==0 || i==1);return &game;}
static int library_count(void) {return 2;}
#else
static const game_t *library_get(int i) {assert(i==0);return &game;}
static int library_count(void) {return 1;}
#endif
#if defined(COVERS_LOG_CAPTURE)
void log_printf(const char *fmt,...);
#elif defined(COVERS_THREADED)
static void log_printf(const char *fmt,...);
#else
static void log_printf(const char *fmt,...) {(void)fmt;}
#endif
static size_t live_tex_bytes;
static bool fail_rgba4_tex_init;
static void C3D_TexDelete(C3D_Tex *t) {
 if (t->data) live_tex_bytes -= t->width * t->height * 2u;
 free(t->data); t->data = NULL;
}
static bool C3D_TexInit(C3D_Tex *t,int w,int h,int fmt) {
 if (fmt == GPU_RGBA4 && fail_rgba4_tex_init) return false;
 t->width=w;t->height=h;t->data=malloc(w*h*2);
 if (t->data) live_tex_bytes += w*h*2u;
 return !!t->data;
}
/* linear memory: what is left of test_linear_base once the live textures are taken from it */
static size_t test_linear_base = (size_t)1 << 30;
__attribute__((unused)) static size_t linearSpaceFree(void) { return test_linear_base - live_tex_bytes; }
static void C3D_TexSetFilter(C3D_Tex *t,int a,int b) {(void)t;(void)a;(void)b;}
static void C3D_TexSetWrap(C3D_Tex *t,int a,int b) {(void)t;(void)a;(void)b;}
static unsigned long long svcGetSystemTick(void) {return osGetTime()*(SYSCLOCK_ARM11/1000); }
static void GSPGPU_FlushDataCache(void *p,int n) {(void)p;(void)n;}
CURLMcode __real_curl_multi_poll(CURLM*,struct curl_waitfd*,unsigned,int,int*);
CURLMcode __wrap_curl_multi_poll(CURLM *m,struct curl_waitfd *f,unsigned n,int ms,int *num)
{assert(ms==0);return __real_curl_multi_poll(m,f,n,ms,num);}
void room_pace_diagnostic(void) {}
