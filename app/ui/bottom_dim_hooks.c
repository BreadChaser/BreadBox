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
#include "bb_system.h"
#include "cold_code.h"
#include "statsview.h"
#include "ui_play_controls.h"
#include "play_panel.h"

BB_MENU_OBJECT;
#ifdef __3DS__
#include <citro2d.h>
#include "../../psx3d/vendor/citro2d/internal.h"
#include "app_input.h"
#include "app_log.h"
#include "bb_loading.h"
#include "ui.h"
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
	bottom_dim_begin(config_auto_dim_for(bb_session_system()));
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
#ifdef __3DS__
	ui_c2d_check_full(NULL, 0);
#endif
}

#ifdef __3DS__
void ui_c2d_drop_log(unsigned vp, unsigned vc, unsigned ip, unsigned ic, unsigned gp, unsigned gc)
{
	static u64 next_tick;
	u64 now = svcGetSystemTick();
	if (now < next_tick) return;
	next_tick = now + SYSCLOCK_ARM11 * 5ULL;
	log_printf("c2d: full vtx=%u/%u idx=%u/%u g=%u/%u\n", vp, vc, ip, ic, gp, gc);
}

void ui_c2d_check_full(C2D_TextBuf tb, unsigned glyph_cap)
{
	C2Di_Context *ctx = C2Di_GetContext();
	unsigned gp = tb ? (unsigned)C2D_TextBufGetNumGlyphs(tb) : 0;
	bool geom = ctx && (ctx->flags & C2DiF_Active) &&
		(ctx->vtxBufPos + 4 > ctx->vtxBufSize || ctx->idxBufPos + 6 > ctx->idxBufSize);
	bool text = tb && glyph_cap && gp >= glyph_cap;
	if (geom || text)
		ui_c2d_drop_log(ctx ? ctx->vtxBufPos : 0, ctx ? ctx->vtxBufSize : 0,
			ctx ? ctx->idxBufPos : 0, ctx ? ctx->idxBufSize : 0, gp, glyph_cap);
}
#endif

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
