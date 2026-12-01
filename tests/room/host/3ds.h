#pragma once
#include <stdint.h>
typedef uint64_t u64;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
#define SYSCLOCK_ARM11 1000000
#define CUR_THREAD_HANDLE 0
#define R_SUCCEEDED(result) ((result) >= 0)
u64 svcGetSystemTick(void);
int svcGetThreadPriority(s32 *priority, int handle);
int svcSetThreadPriority(int handle, s32 priority);
