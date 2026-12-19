/* How the PlayStation and Game Boy Advance screens reach the idle dim (bottom_dim.h) without a byte of their pinned
 * frame code growing: the linker routes five calls through these (--wrap in build/3ds/Makefile). Each calls the
 * original and adds one compare; with the setting off it returns the original's answer and does nothing else.
 *   statsview_begin    a game starts, or comes back from the pause card
 *   statsview_redraw   the idle clock (every frame in PlayStation, once a second in Game Boy Advance); says whether
 *                      the bottom screen is owed a redraw at the dim level
 *   statsview_draw     the last thing either of them draws on the bottom screen: the dim
 *   ui_play_poll       a finger on the screen restarts the timer; one that lands on a dimmed screen is hidden from the panel until it
 *                      lifts; the touch goes to the pen panel (play_panel.c) or, in Detailed mode, to the original
 *   ui_game_notice     a notice is being shown (every system draws its notices here) */
#include "bottom_dim.h"
#include "app_config.h"
#include "cold_code.h"
#include "statsview.h"
#include "ui_play_controls.h"
#include "play_panel.h"

BB_MENU_OBJECT;
#ifdef __3DS__
#include "app_input.h"
#include "bb_loading.h"
#endif

void __real_statsview_begin(const char *title);
bool __real_statsview_redraw(int osd_frames);
void __real_statsview_draw(void);
void __real_ui_play_poll(ui_play_controls *panel, input_contact_t contact);
void __real_ui_game_notice(const char *text, bool alert);

void __wrap_statsview_begin(const char *title)
{
#ifdef __3DS__
 /* The core has restored its state, before the first frame opens. On a
  * return from Pause there is no launch and the report is inert. */
 bb_loading_report(940,960,350,false);
 input_buttons_begin();
#endif
	__real_statsview_begin(title);
	bottom_dim_begin(config_auto_dim());
}

bool __wrap_statsview_redraw(int osd_frames)
{
#ifdef __3DS__
 /* The core has returned and its workers have synchronized. Never serialize
  * from the input callback, which may be inside retro_run. */
 if(bb_button_command)input_buttons_commit();
#endif
 bool changed = __real_statsview_redraw(osd_frames);
	if (!g_bottom_dim.enabled) return changed;
	changed |= bottom_dim_tick();
	return changed;
}

void __wrap_statsview_draw(void)
{
	if (!statsview_draw_corner()) __real_statsview_draw();
	if (g_bottom_dim.enabled) bottom_dim_veil();
}

void __wrap_ui_play_poll(ui_play_controls *p, input_contact_t t)
{
#ifdef __3DS__
 /* Only the extended adapter supplies a symbol renderer. Ignore the preparatory
  * poll that clears the initial contact lock before the first real poll. */
 if (p->layout.mark && !p->blocked && input_buttons_poll()) p->menu=true;
#endif
	bool woke = false;
	if (g_bottom_dim.enabled && bottom_dim_hide_touch(t.held, &woke)) t = (input_contact_t){0};   /* the touch that wakes the screen does nothing else */
	if (woke) p->dirty = true;   /* it was dimmed: draw the awake screen */
	if (!t.held && !p->blocked && p->owner < 0) {   /* settled, no finger: the original's own first exit, nothing more */
		p->pressed = false;
		return;
	}
	if (!play_panel_poll(p, t)) __real_ui_play_poll(p, t);   /* the pen panel's geometry, else the original's */
}

void __wrap_ui_game_notice(const char *text, bool alert)
{
	if (g_bottom_dim.enabled) bottom_dim_activity();
	__real_ui_game_notice(text, alert);
}
