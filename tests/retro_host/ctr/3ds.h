/* Just enough of libctru/citro for tests/retro_host/ctr_run.c: the shared 3DS runner compiled unchanged on the host. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32; typedef int16_t s16; typedef int64_t s64;
typedef u32 Handle;
typedef s32 Result;
#define CUR_PROCESS_HANDLE 0xffff8001u
#define R_SUCCEEDED(result) ((result) >= 0)
#define R_FAILED(result) ((result) < 0)
#define SYSCLOCK_ARM11 268111856u
enum { KEY_A = 1, KEY_B = 2, KEY_SELECT = 4, KEY_START = 8, KEY_RIGHT = 16, KEY_LEFT = 32, KEY_UP = 64, KEY_DOWN = 128, KEY_R = 256,
       KEY_L = 512, KEY_X = 1024, KEY_Y = 2048, KEY_TOUCH = 1 << 20, KEY_CPAD_UP = 1 << 24, KEY_CPAD_DOWN = 1 << 25,
       KEY_CPAD_LEFT = 1 << 26, KEY_CPAD_RIGHT = 1 << 27 };
typedef struct { u16 px, py; } touchPosition;
typedef int APT_HookType;
enum { APTHOOK_ONSUSPEND, APTHOOK_ONRESTORE, APTHOOK_ONSLEEP, APTHOOK_ONWAKEUP, APTHOOK_ONEXIT };
typedef struct { int unused; } aptHookCookie;
void *linearAlloc(size_t);
void linearFree(void *);
u64 svcGetSystemTick(void);
Result svcDuplicateHandle(Handle *, Handle);
Result svcFlushProcessDataCache(Handle, uintptr_t, size_t);
Result svcCloseHandle(Handle);
void svcSleepThread(s64);
bool aptMainLoop(void);
bool aptShouldClose(void);
void aptHook(aptHookCookie *, void (*)(APT_HookType, void *), void *);
void aptUnhook(aptHookCookie *);
bool gspHasGpuRight(void);
int GSPGPU_FlushDataCache(const void *, u32);
