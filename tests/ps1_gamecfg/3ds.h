#pragma once
#include <assert.h>

typedef enum { LIGHTLOCK_UNINITIALIZED, LIGHTLOCK_UNLOCKED, LIGHTLOCK_HELD } LightLock;

static inline void LightLock_Init(LightLock *lock)
{
 assert(*lock == LIGHTLOCK_UNINITIALIZED);
 *lock = LIGHTLOCK_UNLOCKED;
}

static inline void LightLock_Lock(LightLock *lock)
{
 assert(*lock == LIGHTLOCK_UNLOCKED);
 *lock = LIGHTLOCK_HELD;
}

static inline void LightLock_Unlock(LightLock *lock)
{
 assert(*lock == LIGHTLOCK_HELD);
 *lock = LIGHTLOCK_UNLOCKED;
}
