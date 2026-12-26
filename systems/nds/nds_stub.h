/* The stand-in Nintendo DS core: two 256x192 pictures with a test pattern. GPL-2.0-or-later.
 * It runs no cartridge code. It exists to prove the two-screen plumbing before a real core is loaded;
 * a real core fills the same two pictures. No SDK headers: it is tested natively. */
#ifndef BB_NDS_STUB_H
#define BB_NDS_STUB_H
#include <stdbool.h>
#include <stdint.h>

#define BB_NDS_W 256
#define BB_NDS_H 192
#define BB_NDS_MARK 16          /* edge of the four corner squares */

enum {                          /* the DS buttons, a bit each */
	BB_NDS_A = 1, BB_NDS_B = 2, BB_NDS_SELECT = 4, BB_NDS_START = 8,
	BB_NDS_RIGHT = 16, BB_NDS_LEFT = 32, BB_NDS_UP = 64, BB_NDS_DOWN = 128,
	BB_NDS_R = 256, BB_NDS_L = 512, BB_NDS_X = 1024, BB_NDS_Y = 2048
};

typedef struct {
	uint32_t keys;              /* BB_NDS_* held */
	bool touching;              /* the stylus is down on the bottom picture */
	unsigned touch_x, touch_y;  /* inside 0..255 x 0..191 when touching */
} bb_nds_input;

typedef struct {
	uint16_t top[BB_NDS_W * BB_NDS_H];       /* RGB565, row by row, no padding */
	uint16_t bottom[BB_NDS_W * BB_NDS_H];
	uint32_t frame;
} bb_nds_stub;

void bb_nds_stub_reset(bb_nds_stub *);
/* One frame: both pictures are rewritten as a function of the frame count and the input only. */
void bb_nds_stub_frame(bb_nds_stub *, const bb_nds_input *);
/* How the two pictures are shown (Settings: Screen size, Smoothing): fit draws both at 1.25x (the bottom one fills the
 * touch pad), the original size draws them centered at 1x. */
void bb_nds_view_set(bool fit, bool smooth);
bool bb_nds_view_smooth(void);
float bb_nds_view_scale(void);   /* 1.0 or 1.25 */
/* The 3DS touch pad (320x240) onto the bottom picture as the view shows it; false in the border. */
bool bb_nds_touch_to_screen(unsigned pad_x, unsigned pad_y, unsigned *x, unsigned *y);

#endif
