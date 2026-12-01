/* Three pencil dots fill in one by one while a cover arrives. The list preview
 * draws them directly. Room paints them into the front of its case texture. */
#ifndef BREADBOX_COVER_WAIT_H
#define BREADBOX_COVER_WAIT_H
#include <stdint.h>

#define COVER_WAIT_DOTS 3
#define COVER_WAIT_STEPS (COVER_WAIT_DOTS + 1)
#define COVER_WAIT_STEP_MS 450

/* 1 + the dots filled now (1..COVER_WAIT_STEPS), from any steady clock in milliseconds. 0 is "nothing is coming". */
int cover_wait_phase(uint64_t ms);

/* Paint the dots for `wait` (1 + dots filled; 0 or less: none, the face is made plain again) into the front of a case
 * texture: `tex` is the PICA-tiled RGB565 memory, `tex_w` its width (a multiple of 8). `body` is the face's colour,
 * `ink` the pencil's. Only the rectangle the dots live in is touched. */
void cover_wait_paint(uint16_t *tex, int tex_w, uint16_t body, uint16_t ink, int wait);

/* the rectangle cover_wait_paint writes, in texels of the front (x, y, w, h): what a caller must re-send to the GPU */
void cover_wait_area(int *x, int *y, int *w, int *h);
#endif
