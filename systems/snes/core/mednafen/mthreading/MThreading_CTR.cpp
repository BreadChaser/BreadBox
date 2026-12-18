/* libctru backend for the Supafaust picture and MSU1 workers. GPL-2.0-or-later. */
#include "mednafen/mednafen.h"
#include "mednafen/MThreading.h"

#include <3ds.h>
#include <atomic>
#include <cstring>
#include <memory>

extern "C" [[noreturn]] void bb_snes_worker_timeout(void);
extern "C" bool bb_snes_emulator_test(void);

namespace Mednafen {
namespace MThreading {

struct Thread {
    ::Thread handle;
    int (*entry)(void *);
    void *data;
    int result;
    std::atomic<int> processor{-1};
};

struct Sem {
    Handle handle;
};

static void run(void *arg)
{
    auto *thread = static_cast<Thread *>(arg);
    const int processor = svcGetProcessorID();
    thread->processor.store(processor, std::memory_order_release);
    if (processor != 2)
        return;
    thread->result = thread->entry(thread->data);
}

Thread *Thread_Create(int (*entry)(void *), void *data, const char *name)
{
    if (!bb_snes_emulator_test() || !name || std::strcmp(name, "PPU Render"))
        throw MDFN_Error(0, "This SNES worker is unavailable on 3DS.");
    std::unique_ptr<Thread> thread(new Thread{});
    thread->entry = entry;
    thread->data = data;
    thread->handle = threadCreate(run, thread.get(), 64 * 1024, 0x30, 2, false);
    if (!thread->handle)
        throw MDFN_Error(0, "Could not start the SNES worker.");
    const uint64 deadline = CTR_ClockMS() + 100;
    int processor;
    while ((processor = thread->processor.load(std::memory_order_acquire)) < 0) {
        if (CTR_ClockMS() >= deadline)
            bb_snes_worker_timeout();
        svcSleepThread(1000000);
    }
    if (processor != 2) {
        Thread_Wait(thread.release(), nullptr);
        throw MDFN_Error(0, "The SNES worker did not start on core 2.");
    }
    MDFN_printf("SNES PPU worker verified on core %d\n", processor);
    return thread.release();
}

void Thread_Wait(Thread *thread, int *status)
{
    if (threadJoin(thread->handle, 250000000) != 0)
        bb_snes_worker_timeout();
    if (status)
        *status = thread->result;
    threadFree(thread->handle);
    delete thread;
}

uint64 Thread_SetAffinity(Thread *, uint64)
{
    // libctru sets the core when it creates the worker.
    return 0;
}

Sem *Sem_Create()
{
    std::unique_ptr<Sem> sem(new Sem{});
    if (R_FAILED(svcCreateSemaphore(&sem->handle, 0, INT32_MAX)))
        throw MDFN_Error(0, "Could not create an SNES worker semaphore.");
    return sem.release();
}

void Sem_Destroy(Sem *sem)
{
    svcCloseHandle(sem->handle);
    delete sem;
}

bool Sem_Wait(Sem *sem)
{
    // The idle PPU worker is woken by submitted work or by shutdown.
    return svcWaitSynchronization(sem->handle, -1) == 0;
}

bool Sem_TimedWait(Sem *sem, unsigned ms)
{
    // An informational timeout is positive. Only zero acquires the semaphore.
    return svcWaitSynchronization(sem->handle, (int64_t)ms * 1000000) == 0;
}

bool Sem_Post(Sem *sem)
{
    s32 previous;
    return R_SUCCEEDED(svcReleaseSemaphore(&previous, sem->handle, 1));
}

uint64 CTR_ClockMS(void)
{
    return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000);
}

}
}
