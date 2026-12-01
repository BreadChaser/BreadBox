#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define SYSCLOCK_ARM11 268111856u
void *linearAlloc(size_t);
void linearFree(void *);
size_t linearSpaceFree(void);
bool gspHasGpuRight(void);
uint32_t vramSpaceFree(void);
typedef uint64_t u64;
typedef void *Thread;
#define U64_MAX UINT64_MAX
bool aptShouldClose(void);
u64 svcGetSystemTick(void);
Thread threadCreate(void (*entry)(void *), void *arg, size_t stack, int prio, int core, bool detached);
int threadJoin(Thread t, u64 timeout);
void threadFree(Thread t);
void svcSleepThread(int64_t ns);
u64 osGetTime(void);
