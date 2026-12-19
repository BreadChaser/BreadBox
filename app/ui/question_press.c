/* GPL-2.0-or-later. Which presses answer the Continue question, and when.
 *
 * Owner rule, no exceptions: a choice about saves is never answered by a press the player made before seeing the card.
 * A press counts only if it went down while a frame that shows the card readable was on the screen: the frame is past
 * the dim's dark start (UI_MOTION_BUFFER_MS / 2 into the dim) and no page curl is still covering it. Presses made before
 * the card's first frame, while it is 94% black or curled under the page before it, or that are still held from then, are
 * dropped and need a fresh press. A stall between two frames does not make an old press new: the keys of a poll went down
 * since the poll before it, while the frame shown after the poll before THAT one was on the screen, so that frame is the
 * one that has to be readable (the frame shown after the previous poll may not have reached the LCD when the press came).
 * A press made during the readable part of the dim is kept for the first poll after it (the dim hides it from the gate
 * otherwise); one that has waited out a stall of UI_GUARD_STALL_TICKS (Home, sleep) is dropped.
 *
 * ui_question_keys sits in front of the gate of the Continue question (the other ordinary dialogs keep their own latch: the
 * shared dialog loop is also the exit dialog's). The gate and the destructive questions (a confirm waits 560 ms by its own
 * rule; B passes at once) are not touched. */
#include <stdbool.h>
#include <stdint.h>
#include "ui_style.h"
#include "ui_guard.h"
#include "cold_code.h"
#ifdef __3DS__
#include <3ds.h>   /* u32, KEY_* */
#endif
extern u32 ui_resume_pending;   /* ui_pause.h (which needs the SDK; the host test has none) */
u32 ui_motion_clock(void);
void ui_swap_enter(void);
u32 ui_swap_keys(u32 keys, u32 swap_mask);
bool bb_save_continue_aside(void);
bool ui_page_turn_pending(unsigned route);   /* page_turn.h (an enum there; not included: the host test has no SDK) */
#ifndef ui_page_turn_busy   /* (the host build of page_turn.h makes it a macro) */
bool ui_page_turn_busy(void);   /* page_turn.h: a page curl still plays */
#endif
BB_MENU_OBJECT;   /* only the Continue questions call it (prompt_loop, the PlayStation states_resume_prompt, the Start over? cancel): at launch, before the game's first frame; not reachable from exit, suspend or sleep */

#define QUESTION_KEYS (KEY_A | KEY_B | KEY_X | KEY_Y)
#define PHASE(state) ((state) >> UI_MOTION_PHASE_SHIFT)
#define CLOCK(state) ((state) & 0xffffff)
#define READABLE_MS (UI_MOTION_BUFFER_MS / 2)   /* the dim is half gone: the answers can be read */

static u32 held_back;    /* counted keys pressed while the card dimmed in, for the first poll after the dim */
static u32 suppressed;   /* keys down since a poll that did not count: they need to be let go and pressed again */
static bool ready1, ready2;   /* the frame shown after the previous poll / the one before it is readable */
static bool dimming;     /* the last poll was inside the dim */
static bool polled;     /* this card has been polled once: its first frame is being presented, a later one is known to follow a vblank */
static u32 last_poll;

/* A question card opens: nothing from an earlier card is waiting. */
static void question_enter(void)
{
	held_back = suppressed = 0;
	ready1 = ready2 = dimming = polled = false;
}

/* The card's keys of this poll, before its input gate. */
static u32 question_keys(u32 keys)
{
	u32 now = ui_motion_clock(), state = __atomic_load_n(&ui_resume_pending, __ATOMIC_ACQUIRE), phase = PHASE(state);
	u32 age = (now - CLOCK(state)) & 0xffffff;
	bool dim = phase == UI_MOTION_PHASE_WAIT || (phase == UI_MOTION_PHASE_IN && age < UI_MOTION_BUFFER_MS);
	bool readable = polled && (phase == 0 || (phase == UI_MOTION_PHASE_IN && age >= READABLE_MS)) && !ui_page_turn_busy();
	u32 act = keys & QUESTION_KEYS;
	if (polled && ((now - last_poll) & 0xffffff) > UI_GUARD_STALL_TICKS) {   /* Home, sleep: the card was not seen for that long */
		held_back = 0;
		ready1 = ready2 = false;
	}
	bool counts = ready2;   /* the frame these keys went down under was readable */
	polled = true;
	last_poll = now;
	ready2 = ready1;
	ready1 = readable;
	suppressed = (suppressed | (counts ? 0 : act)) & act;
	keys &= ~(QUESTION_KEYS & suppressed);
	act &= ~suppressed;
	if (dim) {
		dimming = true;
		held_back |= act;
		return keys & ~QUESTION_KEYS;
	}
	if (dimming) {   /* the first poll after the dim, whatever its length */
		keys |= held_back;
		held_back = 0;
		dimming = false;
	}
	return keys;
}

/* The callers' entry points. Each has the signature of the call it replaces in the old (unmarked, address-sensitive) menu
 * text, so a caller's size does not change. */
void ui_question_open(void)   /* was ui_swap_enter(): the card opens, or opens again after a cancelled question */
{
	ui_swap_enter();
	question_enter();
}
u32 ui_question_swap_keys(u32 keys, u32 swap_mask)   /* was ui_swap_keys(): the card's input gate behind the guard */
{
	return ui_swap_keys(question_keys(keys), swap_mask);
}
bool ui_question_aside(void)   /* was bb_save_continue_aside(): a failed Start over puts the card up again, not yet seen */
{
	if (bb_save_continue_aside())
		return true;
	ui_question_open();
	return false;
}
bool ui_question_turn_pending(unsigned route)   /* was ui_page_turn_pending(): the PlayStation Continue card opens, once per card */
{
	question_enter();
	return ui_page_turn_pending(route);
}
