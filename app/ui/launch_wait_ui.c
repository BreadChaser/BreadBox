/* A launch wait presents directly: page-turn preparation can enqueue the
 * very reads that the launch drain is waiting to finish. */
#include <string.h>
#include <3ds.h>
#include "cold_code.h"
#include "bb_loading.h"
#include "platform_video.h"
#include "ui.h"
#include "ui_trace.h"
#include "r15_screens.h"

void ui_begin_text(void);

static BB_MENU_CODE void wait_top(void *text)
{
	ui_progress_card_draw(text, "", -1);
}

static BB_MENU_CODE void wait_bottom(void *text)
{
	r15_draw_progress_screen(text, "B to cancel", -1, true);
}

BB_MENU_CODE void bb_launch_wait_frame(const char *what, unsigned waited_ms)
{
	if (!gspHasGpuRight()) return;
	if (bb_loading_active()) { bb_loading_tick(what != NULL); svcSleepThread(1000000); return; }
	if (!what) return;
	char text[48];
	size_t n = strnlen(what, sizeof(text) - 4);
	if (n && what[n - 1] == '.') n--;
	memcpy(text, what, n);
	memcpy(text + n, "...", 3);
	text[n + 1 + (waited_ms / 400) % 3] = 0;
	ui_begin_text();
	video_present_vsync(false, wait_top, wait_bottom, text);
}

/* A synchronous menu read cannot take B. Present once before entering the
 * system adapter, without advancing the page turn or polling another key. */
typedef struct {
	const char *title;
	void (*top)(void *);
	void *ud;
} read_frame;

static BB_MENU_CODE void read_top(void *arg)
{
	read_frame *frame = arg;
	frame->top(frame->ud);
}

static BB_MENU_CODE void read_bottom(void *arg)
{
	const char *title = ((read_frame *)arg)->title;
	ui_trace_begin(title, 0, 0, 0);
	r15_draw_progress_screen(title, NULL, -1, false);
}

BB_MENU_CODE void ui_menu_read_frame(const char *title, void (*top)(void *), void *ud)
{
	if (!gspHasGpuRight()) return;
	ui_begin_text();
	read_frame frame = {title, top ? top : ui_menu_top, ud};
	video_present_vsync(false, read_top, read_bottom, &frame);
}
