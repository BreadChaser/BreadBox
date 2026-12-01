/* Input and navigation for the shared dialog, including numbered choices. */
#include <stdio.h>
#include <string.h>
#include "app_config.h"
#include "app_input.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "devtools.h"
#include "page_turn.h"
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
typedef struct { const char *title, *message, *action; ui_button_t bar[2]; char word[24], back[24]; int page, pages, n; } confirm_t;
static void confirm_draw(void *ud)
{
	confirm_t *c = ud;
 ui_button_t bar[2]={c->bar[0],c->bar[1]};
 if(c->page+1<c->pages){bar[1].label="Next";bar[1].icon=UI_ICON_RIGHT;}   /* the answer comes on the last page */
 ui_dialog_draw_page(c->title,config_in_game()?ui_fit(bb_session_title(),UI_FONT_META,150):"BreadBox",c->message,c->page,bar+2-c->n,c->n);
}

bool ui_confirm(const char *title, const char *message, bool show_game)
{
	return ui_confirm_destructive_action(title, message, "A  Reset to defaults", show_game);
}

bool ui_confirm_action(const char *title, const char *message, const char *action, bool show_game)
{
	return ui_confirm_choice(title, message, action, NULL, show_game);
}

// A tab's caption from a prompt like "A  Reset game": the words after the key.
static const char *confirm_label(const char *s, char key)
{
	if (s[0] == key && s[1] == ' ')
		s++;
	while (*s == ' ') s++;
	return s;
}

// A question with two tabs (the room bar's look), the safe answer chosen first: left / right (or a tap)
// moves the choice, A answers the chosen one, B always says no.
typedef struct { const char *title, *message; ui_button_t tab[2]; int lit; } pick_t;
static void pick_draw(void *ud)
{
	pick_t *p = ud;
 ui_trace_pick(p->title,p->lit,p->tab[UI_LOOK_ZERO].label,p->tab[UI_LOOK_ONE].label);
	ui_dialog_body(p->title, NULL, p->message, 0);
	ui_tabs_draw(p->tab, 2, p->lit);
}
static bool pick_update_loop(const char *title, const char *message, const char *yes, const char *no, void (*update)(void *), void *userdata)
{
	pick_t p = { title, message, { { 0, yes, (u8)ui_action_icon(yes, UI_ICON_EXIT), false }, { 0, no, (u8)ui_action_icon(no, UI_ICON_CROSS), false } }, 1 };
	bool released = false;
 sfx_play(SFX_DIALOG);ui_swap_enter();
	while (aptMainLoop() && gspHasGpuRight()) {
		if (update) update(userdata);
		input_poll();
		dev_tick_keys();
		u32 held = input_keys_held(), k = input_keys_down();
		int hit = ui_tabs_hit(2, k), lit = p.lit;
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
	bool answer = pick_update_loop(title, message, yes, no, update, userdata);
	if (aptMainLoop()) ui_page_navigate(PAGE_QUESTION_BACK);
	return answer;
}
bool ui_confirm_pick(const char *title, const char *message, const char *yes, const char *no)
{
 return ui_confirm_pick_update(title,message,yes,no,NULL,NULL);
}


BB_MENU_CODE bool ui_confirm_pick_exit(const char *title, const char *message, const char *yes, const char *no)
{
 ui_page_navigate(PAGE_QUESTION_OPEN);
 bool answer = pick_update_loop(title, message, yes, no, NULL, NULL);
 if (aptMainLoop()) ui_page_navigate(answer ? PAGE_QUIT : PAGE_QUESTION_BACK);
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
static bool confirm_loop(const char *title, const char *message, const char *action, const char *back, bool show_game, int n, bool destructive)
{
 u64 scene_tick = svcGetSystemTick();
	const char *label = confirm_label(action, 'A');
	confirm_t c = { title, message, action, { { KEY_B, "Cancel", UI_ICON_CROSS, false }, { KEY_A, NULL, UI_ICON_CHECK, false } }, "", "", 0, ui_dialog_pages(message), n };
	snprintf(c.word, sizeof(c.word), "%.*s", back ? (int)strlen(label) : (int)strcspn(label, " "), label);
	c.bar[1].label = c.word;
	if (back) {
		snprintf(c.back, sizeof(c.back), "%s", confirm_label(back, 'B'));
		c.bar[0].label = c.back;
	}
	confirm_icons(c.bar, label, back);
	bool released = false;
 ui_room_card_text_open();   /* its sheet opens at its first page, whatever was on the last one */
 sfx_play(SFX_DIALOG);ui_swap_enter();
	while (aptMainLoop() && gspHasGpuRight()) {
		input_poll();
		// The pause menu also keeps answering the remote loop while this is open.
		if ((settings_ui_active() || show_game) && (dev_tick(show_game) || dev_ui_pending())) return false;
		else if (!settings_ui_active() && !show_game) dev_tick_keys();
		u32 held = input_keys_held(), k = ui_bar_input(c.bar + 2 - c.n, c.n, input_keys_down());
        k=ui_swap_confirm_keys_for(released ? k : k & KEY_B,destructive,UI_SWAP_MENU);
		if ((k & KEY_B)) { sfx_play(SFX_DENY); return false; }
		// pages: A or down goes on, up goes back; A answers only on the last page
		int page_was = c.page;
		if (released && (k & (KEY_DOWN | KEY_CPAD_DOWN)) && c.page + 1 < c.pages) c.page++;
		else if (released && (k & (KEY_UP | KEY_CPAD_UP)) && c.page) c.page--;
		else if (released && (k & KEY_A) && c.page + 1 < c.pages) { c.page++; released = false; }
		else if (released && (k & KEY_A) && ui_room_card_text_settled()) { sfx_play(SFX_CONFIRM); return true; }
		else sfx_cancel();   // A before the press was let go, or before the last page is in place: nothing happened
		if (c.page != page_was) {
			if (destructive) ui_swap_rearm();
			if (!ui_page_navigate(c.page < page_was ? PAGE_QUESTION_PREV : PAGE_QUESTION_NEXT)) sfx_play(SFX_MOVE);
		}
		if (!(held & (KEY_A | KEY_B | KEY_TOUCH))) released = true;
		ui_begin();
		ui_pause_frame();
        u64 now = svcGetSystemTick();
        if (!show_game) ui_dialog_scene_tick((float)(now - scene_tick) / SYSCLOCK_ARM11);
        scene_tick = now;
		ui_page_present(show_game, show_game ? NULL : ui_menu_top, confirm_draw, &c);
	}
	return false;
}
/* A question is a page of the notebook: it turns in, and back when answered (in the room too, where the camera stays). */
static bool confirm_run(const char *title, const char *message, const char *action, const char *back, bool show_game, int n, bool destructive)
{
	ui_page_navigate(destructive ? PAGE_DESTRUCTIVE_OPEN : PAGE_QUESTION_OPEN);
	bool answer = confirm_loop(title, message, action, back, show_game, n, destructive);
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
 bool answer = confirm_loop(title, message, action, back, show_game, back ? UI_CONFIRM_PAIR : UI_CONFIRM_SINGLE, false);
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

// A question with up to UI_BAR_MAX tabs (ui_confirm_pick's look): left / right (or a tap) moves the choice,
// A answers the chosen one; B, HOME > Close or a power-off answer -1. `lit` is chosen first: the safe answer,
// so A pressed twice from the screen before never picks another one (and ui_swap_confirm_keys drops it).
typedef struct { const char *title, *message; ui_button_t tab[UI_BAR_MAX]; int n, lit; } pick_n_t;
static void pick_n_draw(void *ud)
{
	pick_n_t *p = ud;ui_trace_choices(p->title,p->tab,p->n,p->lit);
	ui_dialog_body(p->title, NULL, p->message, 0);
	ui_tabs_draw(p->tab, p->n, p->lit);
}
static int pick_n_loop(const char *title, const char *message, const char *const *answers, int n, int lit)
{
	pick_n_t p = { title, message, { { 0, NULL, 0, false } }, n < UI_BAR_MAX ? n : UI_BAR_MAX, lit };
	if (p.n < 1 || p.lit < 0 || p.lit >= p.n)
		return -1;
	for (int i = 0; i < p.n; i++)
		p.tab[i] = (ui_button_t){ 0, answers[i], (u8)ui_action_icon(answers[i], UI_ICON_CHECK), false };
	bool released = false;
	sfx_play(SFX_DIALOG);   // the sounds and the menu-only swap of every other question (ui_confirm_pick_update)
	ui_swap_enter();
	while (aptMainLoop() && gspHasGpuRight()) {
		input_poll();
		dev_tick_keys();
		u32 held = input_keys_held(), k = input_keys_down();
		int hit = ui_tabs_hit(p.n, k), lit = p.lit;
		if (hit >= 0 && released) {
			if (hit == p.lit) k |= KEY_A;
			p.lit = hit;
		}
		if (released && (k & (KEY_LEFT | KEY_CPAD_LEFT | KEY_L)) && p.lit > 0) p.lit--;
		if (released && (k & (KEY_RIGHT | KEY_CPAD_RIGHT | KEY_R)) && p.lit + 1 < p.n) p.lit++;
		if (p.lit != lit) {sfx_now(SFX_MOVE);k = ui_moved(k);}
		k = ui_swap_confirm_keys_for(released ? k : k & KEY_B, true, UI_SWAP_MENU);   // every use is a question about a save: destructive class
		if ((k & KEY_B)) { sfx_play(SFX_DENY); return -1; }
		if (released && (k & KEY_A)) { sfx_play(SFX_CONFIRM); return p.lit; }
		if (!(held & (KEY_A | KEY_B | KEY_TOUCH))) released = true;
		ui_begin();
		ui_page_present(false, ui_menu_top, pick_n_draw, &p);
	}
	return -1;
}
PSX3D_COLD int ui_confirm_pick_n_page(const char *title, const char *message, const char *const *answers, int n, int lit,
                                    page_route open, page_route back)
{
	ui_page_navigate(open);
	int answer = pick_n_loop(title, message, answers, n, lit);
	if (aptMainLoop()) ui_page_navigate(back);
	return answer;
}

PSX3D_COLD int ui_confirm_pick_n(const char *title, const char *message, const char *const *answers, int n, int lit)
{
	return ui_confirm_pick_n_page(title, message, answers, n, lit, PAGE_DESTRUCTIVE_OPEN, PAGE_QUESTION_BACK);
}
