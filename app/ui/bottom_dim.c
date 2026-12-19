/* The in-game bottom screen's idle dim: the timer and the decision (bottom_dim.h). The clock and LCD service are stubbed on hosts. */
#include "bottom_dim.h"
#include "cold_code.h"
#ifdef __3DS__
#include <3ds.h>
#include "theme_assets.h"
extern bool sw_nolcd;
#elif defined(BB_LCD_TEST)
#include "lcd_stub.h"
#endif

BB_MENU_OBJECT;
#if BD_LOG_SWITCHES
#include "app_log.h"
BB_MENU_TEXT_STRINGS;
/* Keep the formatter out of the individual failure branches. */
static __attribute__((noinline)) void switch_log(bool on, bd_reason reason, const char *result, int rc)
{
 static const char reasons[][9] BB_MENU_TEXT_CONST = {
  "idle", "touch", "pause", "notice", "game end", "suspend", "sleep", "exit", "resume"
 };
 log_printf("bottom backlight %s reason=%s result=%s rc=%08x\n",
            on ? "on" : "off", reasons[reason], result, (unsigned)rc);
}
#else
#define switch_log(on, reason, result, rc) ((void)0)
#define backlight(on, reason) backlight_release(on)
#define activity(reason) bottom_dim_activity()
#endif

bottom_dim_t g_bottom_dim;

#ifdef BB_DIM_HOST
static uint64_t host_ms;
static unsigned host_reads;
void bottom_dim_test_clock(uint64_t now_ms) { host_ms = now_ms; }
unsigned bottom_dim_test_reads(void) { return host_reads; }
static uint64_t now_ms(void) { host_reads++; return host_ms; }
#else
static uint64_t now_ms(void) { return svcGetSystemTick() / 268112ull; }   /* SYSCLOCK_ARM11 / 1000 */
#endif

/* Never keep a gsp::Lcd session across HOME. Keep a failed wake pending
 * for the next activity or lifecycle callback, even if dimming is disabled. */
#if BD_LOG_SWITCHES
static __attribute__((noinline, optimize("Oz"))) void backlight(bool on, bd_reason reason)
#else
static void backlight_release(bool on)
#endif
{
#if defined(__3DS__) || defined(BB_LCD_TEST)
 static bool dark;
 if (dark != on) return;
 if (!on) {
  uint8_t model;
  if (sw_nolcd) return;
  int rc = CFGU_GetSystemModel(&model);
  if (R_FAILED(rc)) { switch_log(on, reason, "model-error", rc); return; }
  if (model == BB_CONSOLE_MODEL_OLD2DS || model > BB_CONSOLE_MODEL_NEW2DS_XL) return;
 }
 for (int tries = on ? 3 : 1; tries; --tries) {
  int rc = gspLcdInit();
  if (R_FAILED(rc)) { switch_log(on, reason, "service-refused", rc); continue; }
  rc = on ? GSPLCD_PowerOnBacklight(GSPLCD_SCREEN_BOTTOM)
              : GSPLCD_PowerOffBacklight(GSPLCD_SCREEN_BOTTOM);
  gspLcdExit();
  switch_log(on, reason, R_FAILED(rc) ? "call-error" : "ok", rc);
  if (!R_FAILED(rc)) { dark = !on; return; }
 }
#else
 (void)on;
#endif
}

void bottom_dim_begin(bool enabled)
{
	bottom_dim_t *d = &g_bottom_dim;
	backlight(true, BD_RESUME);
	*d = (bottom_dim_t){.enabled = enabled, .wait = 1, .fresh = true};   /* (also ends a hidden touch: the game starts or resumes with the finger up) */
	if (!enabled) return;
	d->read_ms = now_ms();
	d->deadline_ms = d->read_ms + BD_IDLE_MS;
}

#if BD_LOG_SWITCHES
static __attribute__((noinline)) bool activity(bd_reason reason)
#else
bool bottom_dim_activity(void)
#endif
{
	bottom_dim_t *d = &g_bottom_dim;
	backlight(true, reason);
	if (!d->enabled) return false;
	d->shade = 0;
	d->switched = false;
	d->restart = true;
	bool was = d->dimmed;
	d->dimmed = false;
	d->dirty |= was;
	return was;
}

#if BD_LOG_SWITCHES
bool bottom_dim_activity(void)
{
	return activity(BD_NOTICE);
}
#endif

/* Every touch poll of a game, one place for every system: a finger down restarts the timer; one that lands on a dimmed screen
 * only wakes it and is hidden from the game until it lifts (so it can neither press a button nor open the Menu), a finger that
 * landed on an awake screen is never hidden. woke: this poll lifted the dim (a redraw is owed). */
bool bottom_dim_hide_touch(bool held, bool *woke)
{
	bottom_dim_t *d = &g_bottom_dim;
	if (!held) return d->hidden = false;
	if (activity(BD_TOUCH)) {*woke = true; d->hidden = true;}
	return d->hidden;
}

#if BD_LOG_SWITCHES
void bottom_dim_resume_for(bd_reason reason)
#else
void bottom_dim_resume(void)
#endif
{
	activity(reason);
	g_bottom_dim.fresh = true;
}

/* One compare per call; the clock is read only when about BD_CHECK_MS have passed, measured in calls so that a loop
 * that ticks every frame and one that ticks once a second both end up reading it about four times a second. */
bool bottom_dim_tick(void)
{
	bottom_dim_t *d = &g_bottom_dim;
	if (!d->enabled) return false;
	if (++d->calls < d->wait) return d->dirty;
	uint64_t t = now_ms(), gap = t - d->read_ms;
	if (gap < BD_CHECK_MS / 5) {
		d->wait = d->calls * 2;   /* calls close together (a game start ticks twice) say nothing about the rate: keep counting */
	} else {
		unsigned wait = (unsigned)(d->calls * (uint64_t)BD_CHECK_MS / gap);
		d->wait = wait < 1 ? 1 : wait > 120 ? 120 : wait;
		d->calls = 0;
		d->read_ms = t;
	}
	if (d->restart) {
		d->restart = false;
		d->deadline_ms = t + BD_IDLE_MS;
		d->dirty |= d->dimmed;
		d->dimmed = false;
	} else if (!d->switched && t >= d->deadline_ms) {
  /* Advance at the existing check cadence. Even a slow game shows an
   * intermediate shade and submits a black frame before power-off. */
  if (d->shade < BD_BLACK) {
   d->shade += BD_BLACK / 3;
   d->dimmed = d->dirty = true;
  } else if (!d->dirty) {
   d->switched = true;
   backlight(false, BD_IDLE);
  }
	}
	return d->dirty;
}

bool bottom_dim_wanted(unsigned marks)
{
	static unsigned drawn_marks;
	bottom_dim_t *d = &g_bottom_dim;
	bool owed = d->enabled && bottom_dim_tick();   /* the dim level changed since the last draw */
	if (!owed && !d->fresh && marks == drawn_marks) return false;
	d->fresh = false;
	drawn_marks = marks;
	return true;
}

bool bottom_dim_paint(void)
{
	g_bottom_dim.dirty = false;
	return g_bottom_dim.dimmed;
}
