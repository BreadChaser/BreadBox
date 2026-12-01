/* Run the real tablet editor, shared destructive picker, page presenter and sound queue. */
#include <assert.h>
#include "app_input.h"
#include "citro2d.h"
#include "cold_code.h"
#include "devtools.h"
#include "doodle.h"
#include "input_transport.h"
#include "page_turn.h"
#include "theme.h"
#include "ui.h"
#include "ui_style.h"
#include "uisound.h"

extern int f_effects[SFX_COUNT];
enum { CANCEL_ERASE = 24, TRY_ERASE_AGAIN = 27, ACCEPT_ERASE = 90, DONE = 92, POLLS = DONE + 3 };
static struct { u32 keys; int x, y; } script[POLLS] = {
	[2] = { KEY_TOUCH, 150, 120 },
	[3] = { .keys = KEY_L },   /* from soft pencil to eraser */
	[4] = { KEY_TOUCH, UI_BOTTOM_SCREEN_WIDTH / 2, BAR_TOP + 1 },
	[CANCEL_ERASE] = { .keys = KEY_B },
	[TRY_ERASE_AGAIN] = { KEY_TOUCH, UI_BOTTOM_SCREEN_WIDTH / 2, BAR_TOP + 1 },
	[ACCEPT_ERASE - 2] = { .keys = KEY_LEFT },
	[ACCEPT_ERASE] = { .keys = KEY_A },
	[DONE] = { .keys = KEY_B },
};
static int poll, question, images;
static bool curling_look, canceled_to_ink, erased_to_blank;

void input_poll(void)
{
	assert(poll + 1 < POLLS);
	poll++;
}
u32 input_keys_down(void) { return script[poll].keys; }
u32 input_keys_held(void) { return script[poll].keys; }
input_contact_t input_contact(void)
{
	bool touch = input_keys_down() & KEY_TOUCH;
	return (input_contact_t){ script[poll].x, script[poll].y, touch, touch };
}
bool dev_tick(bool playing) { return false; }
int dev_ui_pending(void) { return 0; }
bool dev_transition(void) { return false; }
void dev_tick_keys(void) {}
void svcSleepThread(s64 ns) { assert(!"drawing lost the GPU"); }
void svcStoreProcessDataCache(u32 handle, u32 address, u32 size) {}

bool C3D_TexInit(C3D_Tex *t, int w, int h, int format)
{
	/* Only the drawing and its editor state may be live before the first tile is allocated. */
	assert(f_linear_live == (w == UI_DOODLE_TILE_W ? 2 : 3));
	assert(!ui_page_turn_busy());
	*t = (C3D_Tex){ .data = linearAlloc((size_t)w * h), .size = (size_t)w * h, .fmt = format };
	return t->data != NULL;
}
void C3D_TexSetFilter(C3D_Tex *t, int mag, int min) {}
void C3D_TexSetWrap(C3D_Tex *t, int s, int t_wrap) {}
void C3D_DepthTest(bool on, int func, int mask) {}
void C2D_DrawTriangle(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float x2, float y2, u32 c2, float z) {}
void C2D_DrawLine(float x0, float y0, u32 c0, float x1, float y1, u32 c1, float w, float z) {}
void C2D_DrawRectSolid(float x, float y, float z, float w, float h, u32 c) {}
void C2D_PlainImageTint(C2D_ImageTint *tint, u32 colour, float blend) {}
void C2D_DrawImageAt(C2D_Image image, float x, float y, float z, const C2D_ImageTint *tint, float w, float h) { images++; }
u32 theme_row(const theme_t *t, int row, int alpha) { return 0; }

void ui_begin(void) {}
void ui_menu_top(void *ud) {}
void ui_tabs_icons(const ui_button_t *buttons, int n, int selected) {}
void ui_tabs_draw(const ui_button_t *buttons, int n, int selected) {}
int ui_tabs_hit(int n, u32 keys) { return -1; }
void ui_confirm_ok(const char *title, const char *message, bool show_game) { assert(!"unexpected drawing notice"); }
void ui_dialog_body(const char *title, const char *eyebrow, const char *message, int page) {}
static void ui_trace_choices(const char *title, const ui_button_t *buttons, int n, int selected) {}
static int ui_action_icon(const char *label, int fallback) { return fallback; }
static u32 ui_moved(u32 keys) { return keys & ~KEY_A; }
static void ui_swap_enter(void)
{
	assert(ui_page_turn_pending(PAGE_DRAWINGS_ERASE_OPEN) == curling_look);
	question++;
	sfx_flush();
}
static u32 ui_swap_confirm_keys_for(u32 keys, bool destructive, u32 swap_mask)
{
	assert(destructive && swap_mask == UI_SWAP_MENU);
	sfx_flush();
	sfx_new_frame();
	return keys;
}
#include "pick_n.inc"

static void canvas(void *ud)
{
	images = 0;
	doodle_page_next();
	doodle_layer();
	if (poll == CANCEL_ERASE + 1) canceled_to_ink = images == 2;
	if (poll == ACCEPT_ERASE + 1) erased_to_blank = images == 0;
}

void f_drawings(bool curls)
{
	curling_look = curls;
	int before = f_sounds;
	doodle_store_root(getenv("BB_DRAWING_TEST_ROOT"));
	script[0].keys = KEY_TOUCH;
	script[0].x = UI_DOODLE_PEN_CX;
	script[0].y = UI_DOODLE_PEN_CY;
	const doodle_page_draw page = { .bottom = canvas };
	assert(doodle_page_input(KEY_TOUCH, "settings/top", &page) == 0);
	sfx_flush();
	assert(question == 2 && canceled_to_ink && erased_to_blank && poll == DONE + 2);
	assert(f_sounds - before == (curls ? 5 : 1));   /* two in, two back, one tool sound */
	assert(f_effects[SFX_TOSS] == 1 && f_effects[SFX_CONFIRM] == 0);
	assert(!ui_page_turn_busy() && f_linear_live == 4);   /* only the editor, drawing and their two tiles */
	doodle_release();
}
