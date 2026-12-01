// Gate app GPU work on both APT close and the current GSP right.
#pragma once
#include <3ds.h>
static inline bool video_gpu_accepting(void) { return gspHasGpuRight() && !aptShouldClose(); }
