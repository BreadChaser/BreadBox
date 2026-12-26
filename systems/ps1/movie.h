// 24-bit pictures (movies) and the GPU renderer's copy of VRAM (movie.c).
#pragma once
#include <stdbool.h>

#define MOVIE_OFF 536870912   // gldbg: movies and transfers to VRAM as before, all of it (A/B)

// renderer_update_caches, but a movie's rectangles wait until the GPU
// renderer's copy of VRAM is about to be used
void movie_update_caches(int x, int y, int w, int h, int state_changed);
// before GPU drawing is copied back to software VRAM
void movie_before_readback(void);
// uploadskip.c: a copy of these pixels is no use. The renderer has newer ones,
// or it doesn't take part (an unchanged strip of a movie costs it nothing).
bool movie_no_snapshot(int x, int y, int w, int h);
extern int uploadskip_rows;   // rows of uploadskip.c's copy
