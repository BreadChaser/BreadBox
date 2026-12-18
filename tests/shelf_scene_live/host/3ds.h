// Host-only HID substitute for the frontend input/config regression checks.
#ifndef LIVE_HOST_3DS_H
#define LIVE_HOST_3DS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef struct { u16 px, py; } touchPosition;
typedef struct { int dx, dy; } circlePosition;
enum {
 KEY_A=1<<0, KEY_B=1<<1, KEY_X=1<<2, KEY_Y=1<<3,
 KEY_L=1<<4, KEY_R=1<<5, KEY_ZL=1<<6, KEY_ZR=1<<7,
 KEY_START=1<<8, KEY_SELECT=1<<9, KEY_DUP=1<<10, KEY_DDOWN=1<<11,
 KEY_DLEFT=1<<12, KEY_DRIGHT=1<<13, KEY_TOUCH=1<<14,
};
#define KEY_UP KEY_DUP
#define KEY_DOWN KEY_DDOWN
#define KEY_LEFT KEY_DLEFT
#define KEY_RIGHT KEY_DRIGHT
void hidScanInput(void);
u32 hidKeysHeld(void);
u32 hidKeysDown(void);
void hidCircleRead(circlePosition *p);
void irrstCstickRead(circlePosition *p);
void hidTouchRead(touchPosition *p);
bool aptMainLoop(void);
size_t linearSpaceFree(void);

#define KEY_CPAD_UP (1u<<28)
#define KEY_CPAD_DOWN (1u<<29)
#define KEY_CPAD_LEFT (1u<<30)
#define KEY_CPAD_RIGHT (1u<<31)

typedef int APT_HookType;
typedef void (*aptHookFn)(APT_HookType, void *);
typedef struct tag_aptHookCookie {
 struct tag_aptHookCookie *next;
 aptHookFn callback;
 void *param;
} aptHookCookie;
enum { APTHOOK_ONSUSPEND = 1, APTHOOK_ONRESTORE, APTHOOK_ONSLEEP, APTHOOK_ONWAKEUP, APTHOOK_ONEXIT };
#ifdef HOST_APT_HOOKS_EXTERN
void aptHook(aptHookCookie *c, aptHookFn f, void *p);
void aptUnhook(aptHookCookie *c);
#else
/* Simple HOME / sleep tests call the one registered hook. */
static aptHookFn host_apt_hook __attribute__((unused));
static inline void aptHook(aptHookCookie *c, aptHookFn f, void *p) { (void)c; (void)p; host_apt_hook = f; }
static inline void aptUnhook(aptHookCookie *c) { (void)c; host_apt_hook = NULL; }
#endif

typedef int32_t s32;
typedef int64_t s64;
typedef int Handle;
typedef int Result;
typedef struct { int unused; } LightLock;
#define CUR_PROCESS_HANDLE 0
#define SYSCLOCK_ARM11 268111856ULL
u64 svcGetSystemTick(void);
Result svcStoreProcessDataCache(Handle h, u32 addr, u32 size);
size_t vramSpaceFree(void);
bool gspHasGpuRight(void);
typedef void *Thread;
typedef struct { int state; } LightEvent;
void LightLock_Init(LightLock *l);
void LightLock_Lock(LightLock *l);
int LightLock_TryLock(LightLock *l);
void LightLock_Unlock(LightLock *l);
void LightEvent_Init(LightEvent *e, int mode);
void LightEvent_Signal(LightEvent *e);
void LightEvent_Wait(LightEvent *e);
void LightEvent_Clear(LightEvent *e);
void *linearAlloc(size_t n);
void linearFree(void *p);
u64 osGetTime(void);
void svcSleepThread(s64 ns);
#endif
