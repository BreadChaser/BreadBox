/* Exercise the libctru wait adapter with the 3DS informational timeout. GPL-2.0-or-later. */
#include "mednafen/mednafen.h"
#include "mednafen/MThreading.h"

#include <3ds.h>
#include <cassert>
#include <cstdio>

namespace MThreading = Mednafen::MThreading;

struct FakeThread {};
struct WatchdogExit {};

constexpr int timeout_result = 0x09401bfe;
static_assert(R_SUCCEEDED(timeout_result), "The SDK success macro also accepts informational results");

static FakeThread fake_thread;
static int wait_result;
static int64_t wait_deadline;
static int join_result;
static bool thread_freed;

Thread threadCreate(void (*entry)(void*), void* arg, size_t, int, int core, bool detached)
{
    assert(core == 2 && !detached);
    entry(arg);
    return &fake_thread;
}

int threadJoin(Thread thread, int64_t timeout)
{
    assert(thread == &fake_thread && timeout == 250000000);
    return join_result;
}

void threadFree(Thread thread)
{
    assert(thread == &fake_thread);
    thread_freed = true;
}

int svcGetProcessorID() { return 2; }
uint64_t svcGetSystemTick() { return 0; }
void svcSleepThread(int64_t) { assert(false); }

int svcCreateSemaphore(Handle* handle, int initial_count, int)
{
    assert(initial_count == 0);
    *handle = 1;
    return 0;
}

int svcCloseHandle(Handle handle)
{
    assert(handle == 1);
    return 0;
}

int svcWaitSynchronization(Handle handle, int64_t timeout)
{
    assert(handle == 1 && timeout == wait_deadline);
    return wait_result;
}

int svcReleaseSemaphore(s32* previous, Handle handle, int count)
{
    assert(handle == 1 && count == 1);
    *previous = 0;
    return 0;
}

extern "C" bool bb_snes_emulator_test() { return true; }
extern "C" [[noreturn]] void bb_snes_worker_timeout() { throw WatchdogExit{}; }
void Mednafen::MDFN_printf(const char*, ...) {}

int main()
{
    auto* sem = MThreading::Sem_Create();
    wait_result = timeout_result;
    assert(!MThreading::Sem_TimedWait(sem, 0));
    wait_deadline = 1000000;
    assert(!MThreading::Sem_TimedWait(sem, 1));
    wait_deadline = -1;
    assert(!MThreading::Sem_Wait(sem));
    wait_result = -1;
    assert(!MThreading::Sem_Wait(sem));
    wait_result = 0;
    assert(MThreading::Sem_Wait(sem));
    MThreading::Sem_Destroy(sem);

    auto* thread = MThreading::Thread_Create([](void*) { return 42; }, nullptr, "PPU Render");
    join_result = timeout_result;
    int status = -1;
    bool stopped = false;
    try {
        MThreading::Thread_Wait(thread, &status);
    } catch (const WatchdogExit&) {
        stopped = true;
    }
    assert(stopped && status == -1 && !thread_freed);
    join_result = 0;
    MThreading::Thread_Wait(thread, &status);
    assert(status == 42 && thread_freed);
    std::puts("SNES 3DS semaphore and thread join reject informational timeouts");
}
