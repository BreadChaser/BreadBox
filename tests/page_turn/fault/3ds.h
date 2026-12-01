#pragma once
#include "stubs.h"
u64 svcGetSystemTick(void);
bool gspHasGpuRight(void);
bool aptMainLoop(void);
void svcSleepThread(s64 ns);
void svcStoreProcessDataCache(u32 handle, u32 address, u32 size);
