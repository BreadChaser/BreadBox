/* Minimal libctru declarations for testing the real SNES wait backend. GPL-2.0-or-later. */
#ifndef SNES_HOST_CTR_H
#define SNES_HOST_CTR_H

#include <cstddef>
#include <cstdint>

using Handle = uint32_t;
using s32 = int32_t;
using Thread = struct FakeThread*;

#define R_FAILED(result) ((result) < 0)
#define R_SUCCEEDED(result) ((result) >= 0)
#define SYSCLOCK_ARM11 268123480

Thread threadCreate(void (*entry)(void*), void* arg, std::size_t stack, int priority, int core, bool detached);
int threadJoin(Thread thread, int64_t timeout);
void threadFree(Thread thread);
int svcGetProcessorID();
uint64_t svcGetSystemTick();
void svcSleepThread(int64_t timeout);
int svcCreateSemaphore(Handle* handle, int initial_count, int max_count);
int svcCloseHandle(Handle handle);
int svcWaitSynchronization(Handle handle, int64_t timeout);
int svcReleaseSemaphore(s32* previous, Handle handle, int count);

#endif
