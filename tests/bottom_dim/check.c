/* The in-game bottom screen's idle dim, one test per rule (include/breadbox/bottom_dim.h): the real timer
 * (app/ui/bottom_dim.c), the real calls the linker routes the PlayStation and Game Boy Advance code through
 * (app/ui/bottom_dim_hooks.c) and the real touch panel (app/ui/ui_play_controls.c), with a clock the test moves. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bottom_dim.h"
#include "bb_system.h"
#include "statsview.h"
#include "ui_play_controls.h"

/* What the pinned code calls (build/3ds/Makefile wraps each of these to __wrap_<name>). */
void __wrap_statsview_begin(const char *title);
bool __wrap_statsview_redraw(int osd_frames);
void __wrap_statsview_draw(void);
void __wrap_ui_play_poll(ui_play_controls *panel, input_contact_t contact);
void __wrap_ui_game_notice(const char *text, bool alert);

/* The originals, and what the linker does not give the test. */
static int setting = 1;
static bool stats_changed;
static const bb_system_t *active_sys;
static unsigned begins, notices, drawn, veils;
const bb_system_t *bb_session_system(void) { return active_sys; }
int config_auto_dim(void) { return setting; }
bool config_auto_dim_for(const bb_system_t *sys)
{
	if (setting == 0) return false;
	if (setting == 1) return true;
	return !(sys && sys->auto_dim_off);
}
void __real_statsview_begin(const char *title) { (void)title; begins++; }
bool __real_statsview_redraw(int osd) { (void)osd; bool d = stats_changed; stats_changed = false; return d; }
bool statsview_draw_corner(void) { return false; }
void __real_statsview_draw(void) { drawn++; }
void __real_ui_game_notice(const char *text, bool alert) { (void)text; (void)alert; notices++; }
/* Exercise the original poll here. tests/play_panel covers the shared panel for all styles. */
bool play_panel_poll(ui_play_controls *panel, input_contact_t contact) { (void)panel; (void)contact; return false; }
void bottom_dim_veil(void) { veils++; bottom_dim_paint(); }   /* bottom_dim_draw.c minus the shade */

static void at(uint64_t ms) { bottom_dim_test_clock(ms); }
static void start(bool on) { setting = on ? 1 : 0; __wrap_statsview_begin("game"); }
/* One pass of a frame loop over the bottom screen: statsview_redraw says whether to draw it, the draw ends with
 * statsview_draw (the veil). Returns true when it drew. */
static bool frame(void)
{
	if (!__wrap_statsview_redraw(0)) return false;
	__wrap_statsview_draw();
	return true;
}
/* Run frames every 16 ms from `from` to `to`; returns how many drew. */
static unsigned run(uint64_t from, uint64_t to)
{
	unsigned draws = 0;
	for (uint64_t t = from; t < to; t += 16) {at(t); draws += frame();}
	return draws;
}
static void poll(ui_play_controls *p, int x, int y, bool held, bool down)
{
	__wrap_ui_play_poll(p, (input_contact_t){x, y, held, down});
}
static void dim_at(uint64_t t0)   /* a game started at t0 and left alone until it is dimmed and drawn */
{
	at(t0); start(true);
	run(t0, t0 + BD_IDLE_MS + 1500);
	assert(g_bottom_dim.dimmed && !g_bottom_dim.dirty);
}

/* Rule 1: a touch on an awake screen does what it does awake; the touch that lands on a dimmed screen only wakes it. */
static void rule1_wake_touch(void)
{
	ui_play_layout l = {.new_model = false, .stick = true};
	l.slots[0].visible = l.slots[1].visible = true;   /* two virtual buttons and the virtual right stick */
	ui_play_geometry(&l);
	ui_play_controls p = {0};
	ui_play_begin(&p, &l);
	poll(&p, 0, 0, false, false);
	ui_play_rect b = l.slots[0].rect;
	int mx = 4, my = 4;                           /* inside the Menu button */

	/* awake: a press reaches the game at once and a press on Menu opens it */
	at(0); start(true);
	poll(&p, b.x + 2, b.y + 2, true, true);
	assert(p.active == 0 && p.pressed);
	poll(&p, 0, 0, false, false);
	poll(&p, mx, my, true, true); assert(ui_play_take_menu(&p));
	poll(&p, 0, 0, false, false);

	/* dimmed: the touch only wakes. No button, and the game never sees it, for as long as the finger stays ... */
	dim_at(100000);
	poll(&p, b.x + 2, b.y + 2, true, true);
	assert(!g_bottom_dim.dimmed && g_bottom_dim.dirty && p.dirty);   /* awake again, the awake screen owed */
	assert(p.active < 0 && !p.pressed);
	poll(&p, b.x + 2, b.y + 2, true, false); assert(p.active < 0 && !p.pressed);
	poll(&p, 0, 0, false, false);
	/* ... and the next, separate touch is an ordinary one */
	poll(&p, b.x + 2, b.y + 2, true, true); assert(p.active == 0 && p.pressed);
	poll(&p, 0, 0, false, false);

	/* a wake touch that lands ON the Menu button does not open it, a separate touch on Menu does */
	dim_at(200000);
	poll(&p, mx, my, true, true);
	assert(!g_bottom_dim.dimmed && !ui_play_take_menu(&p));
	for (int i = 0; i < 30; i++) {poll(&p, mx, my, true, false); assert(!ui_play_take_menu(&p));}
	poll(&p, 0, 0, false, false);
	poll(&p, mx, my, true, true); assert(ui_play_take_menu(&p));
	poll(&p, 0, 0, false, false);

	/* a touch held from the dim through the wake never fires: it lands on an empty spot, slides onto Menu and a button, stays */
	dim_at(300000);
	poll(&p, 160, 120, true, true);
	poll(&p, mx, my, true, false); assert(!ui_play_take_menu(&p));
	poll(&p, b.x + 2, b.y + 2, true, false); assert(p.active < 0 && !p.pressed);
	poll(&p, 0, 0, false, false);
	/* the virtual stick, dragged by a finger that landed on a dimmed screen, does not move until that finger lifts */
	dim_at(400000);
	poll(&p, 160 + 30, 120, true, true);
	poll(&p, 160 + 60, 120, true, false);
	assert(p.stick_x == 0);
	poll(&p, 0, 0, false, false);
	/* a blank screen: the first touch on a dimmed one wakes it, the next one opens the Menu */
	ui_play_layout blank = {0};
	ui_play_begin(&p, &blank); poll(&p, 0, 0, false, false);
	dim_at(500000);
	poll(&p, 150, 80, true, true); assert(!ui_play_take_menu(&p));
	poll(&p, 0, 0, false, false);
	poll(&p, 150, 80, true, true); assert(ui_play_take_menu(&p));
	poll(&p, 0, 0, false, false);

	/* the shared runner asks the one function directly (retro_ctr.c): the same rule, nothing per system */
	bool woke = false;
	dim_at(600000);
	assert(bottom_dim_hide_touch(true, &woke) && woke && !g_bottom_dim.dimmed);   /* the waking poll is hidden */
	woke = false; assert(bottom_dim_hide_touch(true, &woke) && !woke);            /* so is every poll until the lift */
	assert(!bottom_dim_hide_touch(false, &woke));
	assert(!bottom_dim_hide_touch(true, &woke) && !woke);                         /* a separate touch on the awake screen is not hidden */
	assert(!bottom_dim_hide_touch(false, &woke));
	/* a game that starts or resumes with the finger up has nothing hidden */
	dim_at(700000);
	assert(bottom_dim_hide_touch(true, &woke)); start(true);
	assert(!bottom_dim_hide_touch(true, &woke));
	setting = 0; start(false);
	assert(!bottom_dim_hide_touch(true, &woke));                                  /* setting off: nothing hidden (the callers do not even ask) */
	setting = 1;
}

/* Rule 2: the timer restarts for a bottom touch, a notice, a game starting and a return from HOME, the lid or the pause card;
 * physical buttons used for play are not in the list; no dimming while a notice is up. */
static void rule2_restarts(void)
{
	ui_play_layout l = {.new_model = true};
	l.slots[2].visible = true;
	ui_play_geometry(&l);
	ui_play_controls p = {0};
	ui_play_begin(&p, &l); poll(&p, 0, 0, false, false);
	/* a finger on the screen keeps it awake as long as it stays */
	at(0); start(true);
	for (uint64_t t = 0; t < 60000; t += 16) {at(t); poll(&p, 5, 5, true, t == 0); frame(); assert(!g_bottom_dim.dimmed);}
	/* after the finger lifts it dims 15 s later, not before */
	assert(!run(60000, 60000 + BD_IDLE_MS - 300) && !g_bottom_dim.dimmed);
	run(60000 + BD_IDLE_MS - 300, 60000 + BD_IDLE_MS + 600);
	assert(g_bottom_dim.dimmed);
	/* a touch that lands on the dimmed screen lifts it again and owes the redraw */
	poll(&p, 5, 5, true, true);
	assert(!g_bottom_dim.dimmed && g_bottom_dim.dirty && p.dirty);
	poll(&p, 0, 0, false, false);

	/* a notice, every frame it is up: it never dims while one is showing, and dims 15 s after the last */
	dim_at(100000);
	for (uint64_t t = 150000; t < 190000; t += 16) {at(t); __wrap_ui_game_notice("Saved", false); frame();}
	assert(notices > 0 && !g_bottom_dim.dimmed);
	assert(!run(190000, 190000 + BD_IDLE_MS - 600) && !g_bottom_dim.dimmed);
	run(190000 + BD_IDLE_MS - 600, 190000 + BD_IDLE_MS + 1500);
	assert(g_bottom_dim.dimmed);

	/* a game starting, or coming back from the pause card, starts from scratch */
	unsigned b = begins;
	dim_at(300000);
	start(true);
	assert(begins == b + 2 && !g_bottom_dim.dimmed && !g_bottom_dim.dirty);

	/* HOME, the lid, the pause card: all end in playlog_pause(false), which restarts the timer. A one-second absence
	 * wakes a dimmed screen at once and the dim stays off for another 15 s. */
	dim_at(400000);
	at(401700); bottom_dim_activity();
	assert(!g_bottom_dim.dimmed && g_bottom_dim.dirty);
	assert(run(401700, 401700 + BD_IDLE_MS - 600) == 1 && !g_bottom_dim.dimmed);   /* the one draw is the awake screen */
	/* a short absence while awake also restarts it (an absence of 1 s at 10 s of idle) */
	at(450000); start(true);
	run(450000, 460000); at(461000); bottom_dim_activity();
	assert(!run(461000, 461000 + BD_IDLE_MS - 600) && !g_bottom_dim.dimmed);
	/* a stall that is not an absence (a long disc read, a long save, skipped frames) restarts nothing: 5 s without a
	 * tick, then the loop goes on: still dimmed on schedule, and dimmed stays dimmed */
	at(500000); start(true);
	run(500000, 510000); at(515000);
	assert(!frame() && !g_bottom_dim.dimmed);
	run(515016, 515016 + 5000 + 700);
	assert(g_bottom_dim.dimmed);
	at(530000); for (int i = 0; i < 100; i++) {at(530000 + 5000 * i); frame();}
	assert(g_bottom_dim.dimmed);
	/* physical buttons are not a hook at all: a game played with the pad dims on schedule */
	at(600000); start(true);
	run(600000, 600000 + BD_IDLE_MS + 1500);
	assert(g_bottom_dim.dimmed);
}

/* Rule 3: dimmed, the bottom screen is drawn only when something on it changed, at the dim level. */
static void rule3_draw_only_on_change(void)
{
	dim_at(0);
	assert(run(16512, 80000) == 0);                        /* nothing changed: nothing drawn */
	drawn = 0;
	stats_changed = true;                                   /* the FPS panel (or a highlight) changed ... */
	at(80000); assert(frame() && drawn == 1 && g_bottom_dim.dimmed);   /* ... one draw, still at the dim level */
	assert(bottom_dim_paint());                             /* what the veil sees while dimmed */
	assert(run(80016, 90000) == 0);
	/* a static screen (Game Boy, NES, SNES): one draw when play starts, then only on a change, awake or dimmed */
	at(0); start(true);
	unsigned frames = 0, draws = 0;
	for (uint64_t t = 0; t < BD_IDLE_MS - 500; t += 16) {at(t); frames++; if (bottom_dim_wanted(0)) {draws++; bottom_dim_veil();}}
	assert(frames > 800 && draws == 1);
	at(BD_IDLE_MS - 400); assert(bottom_dim_wanted(1));   /* fast forward on: drawn once, awake */
	assert(!bottom_dim_wanted(1));
	at(BD_IDLE_MS - 300); assert(bottom_dim_wanted(0));
	for (uint64_t t = BD_IDLE_MS - 500; t < BD_IDLE_MS + 3000; t += 16) {at(t); if (bottom_dim_wanted(0)) bottom_dim_veil();}
	assert(g_bottom_dim.dimmed);
	for (uint64_t t = BD_IDLE_MS + 3000; t < 120000; t += 16) {at(t); assert(!bottom_dim_wanted(0));}
	at(120016); assert(bottom_dim_wanted(1));              /* a fast forward mark appeared: drawn, at the dim level */
	bottom_dim_veil();
	assert(g_bottom_dim.dimmed && !bottom_dim_wanted(1));
}

/* Rule 4: no system call per frame; with the setting off the wraps return the original's answer and do nothing. */
static void rule4_cost(void)
{
	at(0); start(true);
	unsigned reads = bottom_dim_test_reads(), calls = 0;
	for (uint64_t t = 0; t < 12000; t += 16) {at(t); frame(); calls++;}     /* PlayStation awake, 60 frames a second */
	unsigned used = bottom_dim_test_reads() - reads;
	assert(calls > 700 && used <= 12000 / BD_CHECK_MS * 2 + 4);
	/* a slow loop (Game Boy Advance asks once a second) reads at every call: that is once a second */
	at(0); start(true);
	reads = bottom_dim_test_reads();
	for (uint64_t t = 1000; t < 20000; t += 1000) {at(t); frame();}
	assert(bottom_dim_test_reads() - reads == 19);
	assert(g_bottom_dim.dimmed);                              /* and it still dims on time */
	/* Game Boy Advance starts a game with two ticks in the same millisecond (begin, then a redraw), then one a second:
	 * the dim still comes on time, not a couple of minutes late */
	at(0); start(true); frame();
	for (uint64_t t = 1000; t < BD_IDLE_MS + 3000; t += 1000) {at(t); frame();}
	assert(g_bottom_dim.dimmed);
	/* dimmed: no draw, and a read only at the same slow rate */
	dim_at(0);
	reads = bottom_dim_test_reads();
	run(16512, 80000);
	assert(bottom_dim_test_reads() - reads <= 60000 / BD_CHECK_MS * 2 + 4);
	/* the setting off */
	at(0); start(false);
	reads = bottom_dim_test_reads();
	stats_changed = true;
	assert(__wrap_statsview_redraw(3) && !stats_changed);      /* the original's answer, nothing added */
	assert(!__wrap_statsview_redraw(3));
	for (uint64_t t = 0; t < 100000; t += 16) {at(t); assert(!frame()); __wrap_ui_game_notice("x", false);}
	ui_play_controls p = {0};
	poll(&p, 5, 5, true, true);
	assert(bottom_dim_test_reads() == reads && !g_bottom_dim.dimmed && !g_bottom_dim.restart);
	assert(bottom_dim_wanted(0) && !bottom_dim_wanted(0));      /* setting off: one draw after the start, then only on change */
	assert(bottom_dim_wanted(1) && !bottom_dim_wanted(1));
	start(false); assert(bottom_dim_wanted(1));                  /* play (re)starts: owed again (the pause card drew over it) */
	assert(!bottom_dim_wanted(1)); bottom_dim_resume(); assert(bottom_dim_wanted(1));   /* back from HOME or the lid */
	veils = 0; __wrap_statsview_draw();
	assert(veils == 0 && drawn > 0);                            /* the draw wrap does not even enter the veil */
}

#include "lcd_stub.h"
bool sw_nolcd, refuse;
unsigned model, opens, closes, ons, offs, fail_wake;
#if BD_LOG_SWITCHES
#include <stdarg.h>
static char events[4][128];
static unsigned lines;
void log_printf(const char *format, ...)
{
 va_list args;
 va_start(args,format);
 vsnprintf(events[lines++ % 4],sizeof(events[0]),format,args);
 va_end(args);
}
static void check_logs(void)
{
 model=0;
 bottom_dim_resume();
 lines=0;
 refuse=true;dim_at(0);refuse=false;
 assert(lines==1 && !strcmp(events[0],"bottom backlight off reason=idle result=service-refused rc=fffffffe\n"));
 dim_at(0);
 assert(lines==2 && !strcmp(events[1],"bottom backlight off reason=idle result=ok rc=00000000\n"));
 fail_wake=1;
 bottom_dim_resume_for(BD_PAUSE);
 bottom_dim_resume_for(BD_PAUSE);
 assert(lines==4 && !strcmp(events[2],"bottom backlight on reason=pause result=call-error rc=ffffffff\n"));
 assert(!strcmp(events[3],"bottom backlight on reason=pause result=ok rc=00000000\n"));
 dim_at(0);bool woke=false;
 bottom_dim_hide_touch(true,&woke);
 assert(woke && !strcmp(events[1],"bottom backlight on reason=touch result=ok rc=00000000\n"));
 dim_at(0);__wrap_ui_game_notice("Saved",false);
 assert(!strcmp(events[3],"bottom backlight on reason=notice result=ok rc=00000000\n"));
 static const char *const causes[]={"game end","suspend","sleep","exit","resume"};
 for(int i=BD_GAME_END;i<=BD_RESUME;i++) {
  dim_at(0);bottom_dim_resume_for(i);
  assert(strstr(events[(lines-1)%4],causes[i-BD_GAME_END]));
 }
}
#endif

static void power(void)
{
 for(model=0;model<=BB_CONSOLE_MODEL_NEW2DS_XL;model++){
  unsigned before=offs, wakes=ons, switches=model!=BB_CONSOLE_MODEL_OLD2DS;
  at(0);start(true);
  for(int i=1;i<=20;i++){
   at(i*1000);frame();
   if(i<15)assert(!g_bottom_dim.shade);
   if(i==15 || i==16)assert(g_bottom_dim.shade && g_bottom_dim.shade<BD_BLACK);
   if(i>=17)assert(g_bottom_dim.shade==BD_BLACK);
   assert(offs==before+(i>=18 && switches));
  }
  bottom_dim_resume();bottom_dim_resume();
  assert(!g_bottom_dim.shade && ons==wakes+switches && opens==closes);
 }
 model=0;
 dim_at(0);unsigned n=ons;
 __wrap_ui_game_notice("Saved",false);assert(ons==n+1);
 dim_at(0);bool woke=false;
 assert(bottom_dim_hide_touch(true,&woke) && woke && ons==n+2);
 dim_at(0);fail_wake=1;start(false);assert(ons==n+4 && opens==closes);
 n=opens;run(0,60000);assert(opens==n);
 /* A failed restore remains owed, including after a change to Off. */
 dim_at(0);n=ons;fail_wake=3;
 start(false);assert(ons==n+3);
 bottom_dim_resume();bottom_dim_resume();assert(ons==n+4 && opens==closes);
 /* Never switch an unknown model, or when the service is disabled. */
 n=opens;model=255;dim_at(0);bottom_dim_resume();
 model=0;sw_nolcd=true;dim_at(0);bottom_dim_resume();sw_nolcd=false;
 assert(opens==n);
}

static void auto_dim_defaults_by_system(void)
{
	static const bb_system_t sys_ps1 = { .id = "ps1", .auto_dim_off = true };
	static const bb_system_t sys_gba = { .id = "gba", .auto_dim_off = false };
	static const bb_system_t sys_gb  = { .id = "gb",  .auto_dim_off = false };
	static const bb_system_t sys_nes = { .id = "nes", .auto_dim_off = false };

	/* Auto (-1): Off on PS1, On on GBA/GB/NES. */
	setting = -1;
	active_sys = &sys_ps1; __wrap_statsview_begin("ps1"); assert(!g_bottom_dim.enabled);
	active_sys = &sys_gba; __wrap_statsview_begin("gba"); assert(g_bottom_dim.enabled);
	active_sys = &sys_gb;  __wrap_statsview_begin("gb");  assert(g_bottom_dim.enabled);
	active_sys = &sys_nes; __wrap_statsview_begin("nes"); assert(g_bottom_dim.enabled);

	/* Explicit Off (0): Off everywhere. */
	setting = 0;
	active_sys = &sys_ps1; __wrap_statsview_begin("ps1"); assert(!g_bottom_dim.enabled);
	active_sys = &sys_gba; __wrap_statsview_begin("gba"); assert(!g_bottom_dim.enabled);

	/* Explicit On (1): On everywhere (including PS1). */
	setting = 1;
	active_sys = &sys_ps1; __wrap_statsview_begin("ps1"); assert(g_bottom_dim.enabled);
	active_sys = &sys_gba; __wrap_statsview_begin("gba"); assert(g_bottom_dim.enabled);

	active_sys = NULL;
	setting = 1;
}

int main(void)
{
 auto_dim_defaults_by_system();
 power();
#if BD_LOG_SWITCHES
 check_logs();
#endif
	rule1_wake_touch();
	rule2_restarts();
	rule3_draw_only_on_change();
	rule4_cost();
	puts("PASS: bottom-screen idle dim, one test per rule");
	return 0;
}
