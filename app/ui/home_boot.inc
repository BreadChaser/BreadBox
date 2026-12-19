/* The startup frame is black even when a Home look has its own backdrop. */
static void room_top(void);
static void draw_list_top(void);
static void draw_top(void *unused)
{
	(void)unused;
	if (room_intro == 0) ui_motion_shade(UI_MOTION_FULL_ALPHA, UI_TOP_SCREEN_WIDTH);
	else if (theme_is_room()) room_top();
	else draw_list_top();
}
