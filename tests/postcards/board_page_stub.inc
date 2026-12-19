/* The side-bar page the postcard board stands in, as the host tests see it: its content area, and a touch that is no
 * press (the resident module draws and hits the real ones). */
#include "r15_screens.h"
void r15_frame_active(r15_frame_geo *f) { memset(f, 0, sizeof(*f)); f->content = (r15_rect){ 72, 2, 246, 236 }; }
uint32_t r15_bar_card_touch(const struct ui_button *bar, int nbar, bool has_notice, int nrows, int *sel, uint32_t keys)
{ (void)bar; (void)nbar; (void)has_notice; (void)nrows; (void)sel; return keys & ~KEY_TOUCH; }
