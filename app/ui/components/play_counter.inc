/* The words in the play pad's foot. Beside the bar the counter, "60 FPS" over "100% Speed" (the numbers are statsview.c's
 * cached texts, so a repaint formats nothing); in the outer corner the app's name. */
#ifdef __3DS__
#include "theme_assets.h"
#include "ui.h"
static void counter_text(float x, float y, float pixels, float room, bool right, const char *text)
{
	ui_text_pixels(theme_assets_body_font(), x, y, pixels, R15_ZERO, -room, theme_pack_active()->colors.play_ink,
		right ? C2D_AlignRight : R15_ZERO, text);
}
#else
void counter_text(float x, float y, float pixels, float room, bool right, const char *text);   /* the host test records it */
#endif
static void counter_line(float x, int line, const char *text, const char *tag)
{
	char number[R15_PP_FPS_CHARS];
	unsigned n = strspn(text, "0123456789%");
	if (n >= sizeof(number)) n = sizeof(number) - R15_ONE;
	memcpy(number, text, n);
	number[n] = '\0';
	float y = R15_PP_FPS_BASELINE + line * R15_PP_FPS_LINE;
	counter_text(x, y, R15_PP_FPS_PIXELS, R15_PP_FPS_NUMBER_W, false, number);
	counter_text(x + R15_PP_FPS_TAG_X, y, R15_PP_FPS_TAG_PIXELS, R15_PP_FPS_TAG_W, false, tag);
}

void play_panel_counter(const char *fps, const char *speed, bool mirrored)
{
	float x = R15_PP_PAD_X0 + R15_PP_FPS_INSET;
	if (mirrored) x = R15_SCREEN_W - x - R15_PP_FPS_W;
	counter_line(x, R15_PP_FPS_TOP, fps, "FPS");
	counter_line(x, R15_PP_FPS_FOOT, speed, "Speed");
}

void play_panel_draw(const r15_play_panel *p)
{
	r15_play_panel_draw(p);
	float right = R15_PP_PAD_X1 - R15_PP_NAME_INSET;
	counter_text(p->mirrored ? R15_SCREEN_W - right : right, R15_PP_FPS_BASELINE + R15_PP_FPS_LINE,
		R15_PP_NAME_PIXELS, R15_PP_NAME_W, !p->mirrored, "BreadBox");
}
