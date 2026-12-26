/* Input and navigation for the shared dialog, including numbered choices. */
#include "bb_loading.h"
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "app_input.h"
#include "bb_pause.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "devtools.h"
#include "page_turn.h"
#ifdef __3DS__
#include "r15_screens.h"
#include "bottom_dim.h"
#ifdef BB_HOME_IMAGE_BUILD
#include "bb_pause_host_state.h"
#endif
#endif
#include "settings_ui.h"
#include "ui.h"
#ifdef __3DS__
#define UI_ACTION_ICONS_SECTION BB_MENU_TEXT_CONST
#endif
#include "ui_actions.h"
#include "ui_destination.h"
#include "ui_pause.h"
#include "ui_trace_card.h"
#include "uisound.h"

#ifdef __3DS__
BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;
#endif

// Destructive settings actions require a fresh A press. B always cancels.
// n: tabs shown, the last n of bar (1: a notice with only A's answer).
typedef struct { const char *title, *message, *action; ui_button_t bar[2]; char word[24], back[24]; int page, pages, n;
#ifdef __3DS__
	r15_dialog_t d;
#endif
} confirm_t;
/* The buttons shown: B's answer, a way back a page, and A (its answer, "Next" until the last page). */
static int confirm_buttons(const confirm_t *c, ui_button_t out[3])
{
	ui_button_t bar[2] = { c->bar[0], c->bar[1] };
	if (c->page + 1 < c->pages) { bar[1].label = "Next"; bar[1].icon = UI_ICON_RIGHT; }   /* the answer comes on the last page */
	int n = 0;
	if (c->n == 2) out[n++] = bar[0];
#ifdef __3DS__
	if (c->page) out[n++] = (ui_button_t){ KEY_UP, "Prev", UI_ICON_LEFT, false };
#endif
	out[n++] = bar[1];
	return n;
}
static void confirm_draw(void *ud)
{
	confirm_t *c = ud;
	ui_button_t bar[3];
	int n = confirm_buttons(c, bar);
#ifdef __3DS__
	ui_trace_dialog(c->title, c->message, c->page);
	r15_dialog_draw(&c->d, c->title, bar, n);
#else
	ui_dialog_draw_page(c->title,config_in_game()?ui_fit(bb_session_title(),UI_FONT_META,150):"BreadBox",c->message,c->page,bar,n);
#endif
}

static void question_enter(void)
{
#ifdef __3DS__
 bottom_dim_resume_for(BD_NOTICE);
#endif
 ui_swap_enter();
}

bool ui_confirm(const char *title, const char *message, bool show_game)
{
	return ui_confirm_destructive_action(title, message, "A  Reset to defaults", show_game);
}

bool ui_confirm_action(const char *title, const char *message, const char *action, bool show_game)
{
	return ui_confirm_choice(title, message, action, NULL, show_game);
}

// A tab's caption from a prompt like "A  Restart game": the words after the key.
static const char *confirm_label(const char *s, char key)
{
	if (s[0] == key && s[1] == ' ')
		s++;
	while (*s == ' ') s++;
	return s;
}

// A question with two tabs (or compact themed popup on 3DS), the safe answer chosen first:
// left / right (or a tap) moves the choice, A answers the chosen one, B always says no.
#ifdef __3DS__
#ifdef BB_HOME_IMAGE_BUILD
#define g_pick_bg (bb_pause_host_state_get()->pick_bg)
#define g_pick_bg_ud (bb_pause_host_state_get()->pick_bg_ud)
#else
static void (*g_pick_bg)(void *);
static void *g_pick_bg_ud;
void ui_confirm_set_bg(void (*draw)(void *), void *ud) { g_pick_bg = draw; g_pick_bg_ud = ud; }
#endif
#endif
typedef struct { const char *title, *message; ui_button_t tab[2]; int lit; } pick_t;
static void pick_draw(void *ud)
{
	pick_t *p = ud;
 ui_trace_pick(p->title,p->lit,p->tab[UI_LOOK_ZERO].label,p->tab[UI_LOOK_ONE].label);
#ifdef __3DS__
	if (g_pick_bg) g_pick_bg(g_pick_bg_ud);
	r15_draw_confirm_popup(p->title, p->message, p->tab[0].label, p->tab[1].label, p->lit, g_pick_bg != NULL);
#else
	ui_dialog_body(p->title, NULL, p->message, 0);
	ui_tabs_draw(p->tab, 2, p->lit);
#endif
}
static bool pick_update_loop(const char *title, const char *message, const char *yes, const char *no, void (*update)(void *), void *userdata)
{
	pick_t p = { title, message, { { 0, yes, (u8)ui_action_icon(yes, UI_ICON_EXIT), false }, { 0, no, (u8)ui_action_icon(no, UI_ICON_CROSS), false } }, 1 };
	bool released = false;
 sfx_play(SFX_DIALOG);question_enter();
	while (aptMainLoop() && gspHasGpuRight()) {
		if (update) update(userdata);
		input_poll();
		dev_tick_keys();
		u32 held = input_keys_held(), k = input_keys_down();
#ifdef __3DS__
		int hit = -1;
		if (k & KEY_TOUCH) { touchPosition tp; hidTouchRead(&tp); hit = r15_confirm_popup_hit((float)tp.px, (float)tp.py); }
#else
		int hit = ui_tabs_hit(2, k);
#endif
		int lit = p.lit;
		if (hit >= 0 && released) {
			if (hit == p.lit) k |= KEY_A;
			p.lit = hit;
		}
		if (released && (k & (KEY_LEFT | KEY_CPAD_LEFT | KEY_L))) p.lit = 0;
		if (released && (k & (KEY_RIGHT | KEY_CPAD_RIGHT | KEY_R))) p.lit = 1;
		if (p.lit != lit) {sfx_now(SFX_MOVE);k = ui_moved(k);}
        k=ui_swap_confirm_keys(released ? k : k & KEY_B,UI_SWAP_MENU);
		if ((k & KEY_B)) { sfx_play(SFX_DENY); return false; }
		if (released && (k & KEY_A)) { sfx_play(p.lit == 0 ? SFX_CONFIRM : SFX_DENY); return p.lit == 0; }
		if (!(held & (KEY_A | KEY_B | KEY_TOUCH))) released = true;
		ui_begin();
		ui_page_present(false, ui_menu_top, pick_draw, &p);
	}
	return false;
}
/* Every question is a page of the notebook: it turns in and back (also in the room, where the camera stays). */
bool ui_confirm_pick_update(const char *title, const char *message, const char *yes, const char *no, void (*update)(void *), void *userdata)
{
	ui_page_navigate(PAGE_QUESTION_OPEN);
	bb_loading_pause(true);
 bool answer = pick_update_loop(title, message, yes, no, update, userdata);
 bb_loading_pause(false);
	if (aptMainLoop()) ui_page_navigate(PAGE_QUESTION_BACK);
	return answer;
}
bool ui_confirm_pick(const char *title, const char *message, const char *yes, const char *no)
{
 return ui_confirm_pick_update(title,message,yes,no,NULL,NULL);
}


BB_MENU_CODE bool ui_confirm_pick_exit(const char *title, const char *message, const char *yes, const char *no)
{
#ifndef __3DS__
 ui_page_navigate(PAGE_QUESTION_OPEN);
#endif
 bool answer = pick_update_loop(title, message, yes, no, NULL, NULL);
#ifdef __3DS__
 if (aptMainLoop() && answer) ui_page_navigate(PAGE_QUIT);
#else
 if (aptMainLoop()) ui_page_navigate(answer ? PAGE_QUIT : PAGE_QUESTION_BACK);
#endif
 return answer;
}

// Each answer's own icon (ui_actions.h): "Try again", "Other choices", "Next", "Quit"... not one check and one
// cross for every dialog. bar[0] is B's answer, bar[1] A's.
static void confirm_icons(ui_button_t *bar, const char *a_answer, const char *b_answer)
{
	bar[1].icon = (u8)ui_action_icon(a_answer, UI_ICON_CHECK);
	bar[0].icon = (u8)ui_action_icon(b_answer ? b_answer : "Cancel", UI_ICON_CROSS);
}
// With the default Cancel, A shows the action's first word. With a named B,
// both tabs show the whole action.
/* Keep in-game questions on the framed Pause scene (never show_game=true, which draws the full-size PlayStation
 * frame behind the CRT); launch-time refusals with no paused scene fall back to the menu top instead of black. */
static void confirm_top(void *unused)
{
	(void)unused;
	if (!bb_pause_scene_top(NULL))
		ui_menu_top(NULL);
}
static bool confirm_loop(const char *title, const char *message, const char *action, const char *back, bool show_game, int n, bool destructive)
{
 u64 scene_tick = svcGetSystemTick();
	const char *label = confirm_label(action, 'A');
	confirm_t c = { .title = title, .message = message, .action = action, .bar = { { KEY_B, "Cancel", UI_ICON_CROSS, R15_BAR_ANSWERS }, { KEY_A, NULL, UI_ICON_CHECK, false } }, .n = n };
#ifdef __3DS__
	r15_dialog_open(&c.d, message);
	c.pages = c.d.pages;
#else
	c.pages = ui_dialog_pages(message);
#endif
	snprintf(c.word, sizeof(c.word), "%.*s", back ? (int)strlen(label) : (int)strcspn(label, " "), label);
	c.bar[1].label = c.word;
	if (back) {
		snprintf(c.back, sizeof(c.back), "%s", confirm_label(back, 'B'));
		c.bar[0].label = c.back;
	}
	confirm_icons(c.bar, label, back);
	bool released = false;
 sfx_play(SFX_DIALOG);question_enter();
#ifndef __3DS__
 ui_room_card_text_open();   /* its sheet opens at its first page, whatever was on the last one */
#endif
	while (aptMainLoop() && gspHasGpuRight()) {
		input_poll();
		// The pause menu also keeps answering the remote loop while this is open.
		if ((settings_ui_active() || show_game) && (dev_tick(show_game) || dev_ui_pending())) return false;
		else if (!settings_ui_active() && !show_game) dev_tick_keys();
		ui_button_t bar[3];
		int nbar = confirm_buttons(&c, bar);
#ifdef __3DS__
		u32 held = input_keys_held(), k = r15_bar_card_touch(bar, nbar, false, 0, NULL, input_keys_down());
#else
		u32 held = input_keys_held(), k = ui_bar_input(bar, nbar, input_keys_down());
#endif
        k=ui_swap_confirm_keys_for(released ? k : k & KEY_B,destructive,UI_SWAP_MENU);
		if ((k & KEY_B)) { sfx_play(SFX_DENY); return false; }
		// pages: A or down goes on, up goes back; A answers only on the last page
		int page_was = c.page;
		if (released && (k & (KEY_DOWN | KEY_CPAD_DOWN)) && c.page + 1 < c.pages) c.page++;
		else if (released && (k & (KEY_UP | KEY_CPAD_UP)) && c.page) c.page--;
		else if (released && (k & KEY_A) && c.page + 1 < c.pages) { c.page++; released = false; }
#ifdef __3DS__
		else if (released && (k & KEY_A)) { sfx_play(SFX_CONFIRM); return true; }
#else
		else if (released && (k & KEY_A) && ui_room_card_text_settled()) { sfx_play(SFX_CONFIRM); return true; }
#endif
		else sfx_cancel();   // A before the press was let go, or before the last page is in place: nothing happened
		if (c.page != page_was) {
#ifdef __3DS__
			r15_dialog_goto(&c.d, message, c.page);
#endif
			if (destructive) ui_swap_rearm();
			if (!ui_page_navigate(c.page < page_was ? PAGE_QUESTION_PREV : PAGE_QUESTION_NEXT)) sfx_play(SFX_MOVE);
		}
		if (!(held & (KEY_A | KEY_B | KEY_TOUCH))) released = true;
		ui_begin();
		ui_pause_frame();
        u64 now = svcGetSystemTick();
        if (!show_game) ui_dialog_scene_tick((float)(now - scene_tick) / SYSCLOCK_ARM11);
        scene_tick = now;
		ui_page_present(false, show_game ? confirm_top : ui_menu_top, confirm_draw, &c);
	}
	return false;
}
/* A question is a page of the notebook: it turns in, and back when answered (in the room too, where the camera stays). */
static bool confirm_run(const char *title, const char *message, const char *action, const char *back, bool show_game, int n, bool destructive)
{
	ui_page_navigate(destructive ? PAGE_DESTRUCTIVE_OPEN : PAGE_QUESTION_OPEN);
	bb_loading_pause(true);
 bool answer = confirm_loop(title, message, action, back, show_game, n, destructive);
 bb_loading_pause(false);
	if (aptMainLoop()) ui_page_navigate(PAGE_QUESTION_BACK);
	return answer;
}
bool ui_confirm_choice(const char *title, const char *message, const char *action, const char *back, bool show_game)
{
	return confirm_run(title, message, action, back, show_game, 2, false);
}
/* Numbered help pages supply their own route for the answer that was taken. */
BB_MENU_CODE bool ui_confirm_page(const char *title, const char *message, const char *action, const char *back, bool show_game)
{
 return confirm_loop(title, message, action, back, show_game, UI_CONFIRM_PAIR, false);
}
BB_MENU_CODE bool ui_confirm_notice(const char *title, const char *message, const char *action, const char *back, bool show_game)
{
 ui_page_navigate(PAGE_NOTICE_OPEN);
 bb_loading_pause(true);
 bool answer = confirm_loop(title, message, action, back, show_game, back ? UI_CONFIRM_PAIR : UI_CONFIRM_SINGLE, false);
 bb_loading_pause(false);
 if (aptMainLoop()) ui_page_navigate(PAGE_ERROR_BACK);
 return answer;
}
// A question whose yes loses progress (Reset, Start over, Lose the progress, Restore, Put back, ...): the same, and A
// counts only once it has been visible UI_GUARD_DESTRUCTIVE_TICKS. Every dialog is ordinary unless its call site
// says so here (tests/ui_confirm lists each call site with its class).
BB_MENU_CODE bool ui_confirm_destructive(const char *title, const char *message, const char *action, const char *back, bool show_game)
{
	return confirm_run(title, message, action, back, show_game, 2, true);
}
BB_MENU_CODE bool ui_confirm_destructive_action(const char *title, const char *message, const char *action, bool show_game)
{
	return ui_confirm_destructive(title, message, action, NULL, show_game);
}
// Something the player only takes note of: one answer (A); B closes it too.
void ui_confirm_ok(const char *title, const char *message, bool show_game)
{
	confirm_run(title, message, "A  OK", NULL, show_game, 1, false);
}

// A question with up to UI_BAR_MAX answers, as a normal list (the owner's pick): the body's lines, then one row per
// answer, on the shared card with its highlight mark; Up / Down (or a tap) moves the choice, A answers the
// highlighted row; B, HOME > Close or a power-off answer -1. `lit` is chosen first: the safe answer, so A pressed
// twice from the screen before never picks another one (and ui_swap_confirm_keys drops it).
enum { PICK_LINES = 6, PICK_LINE = 64 };
typedef struct { const char *title; ui_button_t tab[UI_BAR_MAX]; int n, lit, lines; flist_t list; char line[PICK_LINES][PICK_LINE], word[UI_BAR_MAX][24]; const char *value[UI_BAR_MAX]; } pick_n_t;
#ifdef __3DS__
// The body wrapped to the card's rows, then the answers: the same bar card as every list (r15_dialog_wrap).
static int pick_wrap(const char *s, char out[][PICK_LINE])
{
	int n = r15_dialog_wrap(s, &out[0][0], PICK_LINE, 0, PICK_LINES);
	return n < PICK_LINES ? n : PICK_LINES;
}
#else
// The body wrapped to a card row (the Room card's text room, the narrower one; a line break starts a new row).
static int pick_wrap(const char *s, char out[][PICK_LINE])
{
	const float room = UI_CARD_X + UI_CARD_W - UI_CARD_RIGHT - UI_CARD_TEXT_X - UI_CARD_NUDGE;
	int n = 0;
	char line[PICK_LINE] = "", t[2 * PICK_LINE];
	for (; *s && n < PICK_LINES;) {
		int w = 0;
		while (s[w] && s[w] != ' ' && s[w] != '\n') w++;
		snprintf(t, sizeof(t), "%s%s%.*s", line, line[0] ? " " : "", w, s);
		if (line[0] && (strlen(t) >= PICK_LINE || ui_text_width(NULL, UI_CARD_ROW_SIZE, t) > room)) {
			memcpy(out[n++], line, PICK_LINE);
			snprintf(line, sizeof(line), "%.*s", w, s);
		} else { t[PICK_LINE - 1] = 0; memcpy(line, t, PICK_LINE); }
		s += w;
		if (*s == '\n' && n < PICK_LINES) { memcpy(out[n++], line, PICK_LINE); line[0] = 0; }
		if (*s) s++;
	}
	if (line[0] && n < PICK_LINES) memcpy(out[n++], line, PICK_LINE);
	return n;
}
#endif
static void pick_n_row(int i, void *ud, ui_card_row_t *r)
{
	const pick_n_t *p = ud;
	*r = i < p->lines ? (ui_card_row_t){ .label = p->line[i] } : (ui_card_row_t){ .label = p->tab[i - p->lines].label, .icon = p->tab[i - p->lines].icon, .value = p->value[i - p->lines] };
}
#ifdef __3DS__
static void pick_n_r15_row(int i, void *ud, r15_row_view *r)
{
	ui_card_row_t row = { 0 };
	pick_n_row(i, ud, &row);
	*r = (r15_row_view){ .label = row.label, .value = row.value };
}
#endif
void ui_dialog_card(const flist_t *f, int n, int sel, void (*row)(int, void *, ui_card_row_t *), void *ud, const char *title, const ui_button_t *bar, int nbar);   // ui_dialog.c
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Save Slots' Earlier saves (ui_confirm_pick_x): X on a row deletes that one; every other pick has Back and Choose */
static const ui_button_t pick_x_bar[] = { { KEY_B, "Back", UI_ICON_CROSS, false }, { KEY_X, "Delete", UI_ICON_TRASH, false },
	{ KEY_A, "Choose", UI_ICON_CHECK, false } };
static bool pick_x BB_LATE_BSS;
#define PICK_BAR (pick_x ? pick_x_bar : pick_n_bar)
#define PICK_BARS (pick_x ? 3 : 2)
#else
#define PICK_BAR pick_n_bar
#define PICK_BARS 2
#define pick_x false
#endif
static const ui_button_t pick_n_bar[] = { { KEY_B, "Back", UI_ICON_CROSS, false }, { KEY_A, "Choose", UI_ICON_CHECK, false } };
static void pick_n_draw(void *ud)
{
	pick_n_t *p = ud;
#ifdef __3DS__
	r15_bar_card_draw_cb(&p->list, p->title, NULL, NULL, p->lines + p->n, p->lines + p->lit, pick_n_r15_row, p, PICK_BAR, PICK_BARS);
#else
	ui_dialog_card(&p->list, p->lines + p->n, p->lines + p->lit, pick_n_row, p, p->title, PICK_BAR, PICK_BARS);
#endif
}
static int pick_n_loop(const char *title, const char *message, const char *const *answers, int n, int lit)
{
	pick_n_t p = { .title = title, .n = n < UI_BAR_MAX ? n : UI_BAR_MAX, .lit = lit };
	if (p.n < 1 || p.lit < 0 || p.lit >= p.n)
		return -1;
	for (int i = 0; i < p.n; i++) {   // "Current\t11/29 3:14 PM": the word, and a value at the row's right
		snprintf(p.word[i], sizeof(p.word[i]), "%s", answers[i]);
		char *tab = strchr(p.word[i], '\t');
		if (tab) { *tab = 0; p.value[i] = strchr(answers[i], '\t') + 1; }
		p.tab[i] = (ui_button_t){ 0, p.word[i], (u8)ui_action_icon(p.word[i], UI_ICON_CHECK), false };
	}
	p.lines = pick_wrap(message ? message : "", p.line);
	const int rows = p.lines + p.n;
	int sel = p.lines + p.lit;
	ui_card_snap(&p.list, sel, rows);
	bool released = false;
	sfx_play(SFX_DIALOG);   // the sounds and the menu-only swap of every other question (ui_confirm_pick_update)
	question_enter();
	while (aptMainLoop() && gspHasGpuRight()) {
		input_poll();
		dev_tick_keys();
#ifdef __3DS__
		const int sel_before = sel;
		u32 held = input_keys_held(), k = r15_bar_card_touch(PICK_BAR, PICK_BARS, false, rows, &sel, input_keys_down());   // a tap on a row chooses it; on the chosen one it answers
		if (!released || sel < p.lines) sel = sel_before;   // opening press or tap on body text keeps current choice
#else
		u32 held = input_keys_held(), k = ui_bar_input(PICK_BAR, PICK_BARS, input_keys_down());
#endif
		if (released) {
			k = ui_card_input_from(&p.list, rows, p.lines, &sel, k);   // the body's rows are read, never chosen
			if (sel < p.lines) sel = p.lines;   // so is a tap on the body's words
			p.lit = sel - p.lines;
		}
		k = ui_swap_confirm_keys_for(released ? k : k & KEY_B, true, UI_SWAP_MENU);   // every use is a question about a save: destructive class
		if ((k & KEY_B)) { sfx_play(SFX_DENY); return -1; }
		if (released && (k & KEY_A)) { sfx_play(SFX_CONFIRM); return p.lit; }
		if (released && pick_x && (k & KEY_X)) { sfx_play(SFX_CONFIRM); return -2 - p.lit; }
		if (!(held & (KEY_A | KEY_B | KEY_TOUCH))) released = true;
		ui_card_update(&p.list, sel, rows);
		ui_begin();
		ui_page_present(false, ui_menu_top, pick_n_draw, &p);
	}
	return -1;
}
PSX3D_COLD int ui_confirm_pick_n_page(const char *title, const char *message, const char *const *answers, int n, int lit,
                                    page_route open, page_route back)
{
	ui_page_navigate(open);
	bb_loading_pause(true);
 int answer = pick_n_loop(title, message, answers, n, lit);
 bb_loading_pause(false);
	if (aptMainLoop()) ui_page_navigate(back);
	return answer;
}

PSX3D_COLD int ui_confirm_pick_n(const char *title, const char *message, const char *const *answers, int n, int lit)
{
	return ui_confirm_pick_n_page(title, message, answers, n, lit, PAGE_DESTRUCTIVE_OPEN, PAGE_QUESTION_BACK);
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* ui_confirm_pick_n with X on a row: -2 - row (Earlier saves: delete that one); -1 Back; else the row chosen. */
PSX3D_COLD int ui_confirm_pick_x(const char *title, const char *message, const char *const *answers, int n, int lit)
{
	pick_x = true;
	int answer = ui_confirm_pick_n(title, message, answers, n, lit);
	pick_x = false;
	return answer;
}
#endif
