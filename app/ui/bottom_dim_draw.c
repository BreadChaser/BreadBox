/* The veil of the in-game bottom screen's idle dim (bottom_dim.h): drawn last, over everything the system drew. */
#include "bottom_dim.h"
#include "cold_code.h"
#include "ui_pause.h"
#include "ui_style.h"

BB_MENU_OBJECT;

/* The shared shade (the same black veil the pause card's fade uses). */
void bottom_dim_veil(void)
{
	if (bottom_dim_paint()) ui_motion_shade((float)g_bottom_dim.shade / UI_ALPHA_OPAQUE, UI_BOTTOM_SCREEN_WIDTH);
}
