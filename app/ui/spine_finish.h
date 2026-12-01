#pragma once

#include <stdbool.h>
#include <3ds.h>

enum { SPINE_FINISH_CARTON, SPINE_FINISH_INLAY };

bool spine_finish_open(void);
void spine_finish_close(void);

/* Paint the material into the bound spine atlas before drawing the lettering. */
void spine_finish(float x, float y, float w, float h, int kind, u32 stock, u32 seed);
