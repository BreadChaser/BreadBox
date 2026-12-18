/* Minimal libctru declarations for the camera wait test. */
#pragma once
#include <stdint.h>

typedef int32_t Result;
typedef uint32_t Handle;
typedef int64_t s64;
#define R_FAILED(result) ((result) < 0)
#define R_SUCCEEDED(result) ((result) >= 0)

Result svcWaitSynchronization(Handle handle, s64 timeout);
Result svcCloseHandle(Handle handle);
