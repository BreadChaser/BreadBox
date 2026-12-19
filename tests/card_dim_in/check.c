/* Which presses answer the Continue question (app/ui/question_press.c). GPL-2.0-or-later.
 * The card's polls and frames, with the real helper, a fake motion clock and a fake compositor. Owner rule: a choice about
 * saves is never answered by a press the player made before seeing the card. Ground truth of the model: frame i is sampled
 * 1 ms after poll i and reaches the LCD when the poll after it comes; it is "readable" when it is past the dim's dark half
 * and no curl covers it; a key reported by poll k went down some time in (poll k-1, poll k], worst case right after poll k-1.
 * Safety: nothing is ever delivered for a key reported before poll (first readable frame) + 2 (its frame was on the screen
 * for the whole time the key could have gone down in). Liveness: a key reported from then on (during the visible part of the
 * dim, also with a long frame after it) is delivered, once. Held keys, stalls, curls, a next card. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdint.h>
typedef uint32_t u32;
#define __3DS_HOST_TEST 1
#define KEY_A 1u
#define KEY_B 2u
#define KEY_X 1024u
#define KEY_Y 2048u
#define KEY_UP 64u
#include "ui_style.h"
u32 ui_resume_pending;
static unsigned now_ms;
static bool curl_busy, no_dim;   /* no_dim: the card opens with nothing dimming (a cancelled question, a failed Start over) */
u32 ui_motion_clock(void) { return now_ms & 0xffffff; }
bool ui_page_turn_busy(void) { return curl_busy; }
static unsigned swap_enters, swap_masks[8], swap_calls;
static u32 swap_seen[8];
static bool aside_ok, turn_pending_value;
void ui_swap_enter(void) { swap_enters++; }
u32 ui_swap_keys(u32 keys, u32 mask) { swap_seen[swap_calls % 8] = keys; swap_masks[swap_calls++ % 8] = mask; return keys; }
bool bb_save_continue_aside(void) { return aside_ok; }
bool ui_page_turn_pending(unsigned route) { return turn_pending_value && route == 7; }
#include "../../app/ui/question_press.c"

#define POLLS 80
#define T0 100000u
static int first_readable;   /* ground truth: the first readable frame of the last play() */
static int delivered[POLLS]; /* the poll at which the card saw the key (0 = no) */
static u32 seen[POLLS];      /* what the card saw at each poll */
static unsigned at_ms[POLLS + 1];

/* The compositor's part at a frame's sample time s: WAIT becomes IN, IN ends after UI_MOTION_BUFFER_MS (ui_resume_sample). */
static bool present(unsigned s, unsigned curl_ms)
{
	u32 phase = ui_resume_pending >> UI_MOTION_PHASE_SHIFT;
	if (phase == UI_MOTION_PHASE_WAIT) ui_resume_pending = (UI_MOTION_PHASE_IN << UI_MOTION_PHASE_SHIFT) | (s & 0xffffff);
	phase = ui_resume_pending >> UI_MOTION_PHASE_SHIFT;
	unsigned age = (s - (ui_resume_pending & 0xffffff)) & 0xffffff;
	if (curl_busy && s - T0 >= curl_ms) curl_busy = false;
	bool readable = (phase == 0 || (phase == UI_MOTION_PHASE_IN && age >= READABLE_MS)) && !curl_busy;
	if (phase == UI_MOTION_PHASE_IN && age >= UI_MOTION_BUFFER_MS) ui_resume_pending = 0;
	return readable;
}
/* keys[p] is what the input layer reports at poll p; frame[p] the length of the frame after it. */
static void play(const unsigned *frame, const u32 *keys, int n, unsigned curl_ms)
{
	now_ms = T0;
	ui_resume_pending = no_dim ? 0 : UI_MOTION_PHASE_WAIT << UI_MOTION_PHASE_SHIFT;
	curl_busy = curl_ms > 0;
	question_enter();
	first_readable = -1;
	for (int p = 0; p < n; p++) {
		at_ms[p] = now_ms;
		seen[p] = question_keys(keys[p]);
		assert(!(seen[p] & ~(keys[p] | KEY_A | KEY_B | KEY_X | KEY_Y)));
		delivered[p] = (seen[p] & (KEY_A | KEY_B | KEY_X | KEY_Y)) != 0;
		if (present(now_ms + 1, curl_ms) && first_readable < 0) first_readable = p;
		now_ms += frame[p];
	}
}
static unsigned steady[POLLS], stall[POLLS];
static u32 one[POLLS];
static void press_at(int at, u32 key) { for (int i = 0; i < POLLS; i++) one[i] = i == at ? key : 0; }
static int delivered_at(void) { for (int p = 0; p < POLLS; p++) if (delivered[p]) return p; return -1; }

int main(void)
{
	for (int i = 0; i < POLLS; i++) { steady[i] = 17; }
	/* steady frames, no curl: the safety and liveness rule for a press reported at every poll */
	for (int at = 0; at < 40; at++) {
		press_at(at, KEY_A);
		play(steady, one, POLLS, 0);
		int d = delivered_at();
		assert(first_readable == 5);                                          /* the dim is half gone at 85 ms */
		if (at < first_readable + 2) assert(d == -1);                          /* before it was shown: dropped, never given later */
		else assert(d == (at < 9 ? 9 : at));                                   /* during the dim: held to its end (153 ms); after: at once */
		for (int p = 0; p < POLLS; p++) assert(p == d || !delivered[p]);       /* once */
	}
	/* the original bug: a press during the visible part of the dim, a 220 ms frame after it: kept, given after the stall */
	for (int i = 0; i < POLLS; i++) stall[i] = 17;
	stall[8] = 220;
	press_at(7, KEY_B);
	play(stall, one, POLLS, 0);
	assert(delivered_at() == 9);
	/* a long frame at the card's first frames: a press reported after it was made during it, under the dark card */
	for (int i = 0; i < POLLS; i++) stall[i] = 17;
	stall[2] = 220;
	for (int at = 0; at < 5; at++) { press_at(at, KEY_A); play(stall, one, POLLS, 0); assert(first_readable == 3 && delivered_at() == -1); }
	press_at(5, KEY_A); play(stall, one, POLLS, 0); assert(delivered_at() == 5);
	/* a stall of Home or sleep after a counted press: it is not given; the polls right after it count for nothing */
	for (int i = 0; i < POLLS; i++) stall[i] = 17;
	stall[8] = 600;
	press_at(8, KEY_A); play(stall, one, POLLS, 0); assert(delivered_at() == -1);
	press_at(10, KEY_A); play(stall, one, POLLS, 0); assert(delivered_at() == -1);
	press_at(11, KEY_A); play(stall, one, POLLS, 0); assert(delivered_at() == 11);
	/* a key still down from before the card (an input layer that reports levels): needs to be let go and pressed again */
	u32 held[POLLS];
	for (int i = 0; i < POLLS; i++) held[i] = i < 30 ? KEY_A : 0;
	play(steady, held, POLLS, 0);
	assert(delivered_at() == -1);
	for (int i = 0; i < POLLS; i++) held[i] = i < 30 ? KEY_A : (i == 31 ? KEY_A : 0);
	play(steady, held, POLLS, 0);
	assert(delivered_at() == 31);   /* let go at poll 30, pressed again at 31 */
	for (int i = 0; i < POLLS; i++) held[i] = (i < 3 || i == 9) ? KEY_B : 0;   /* down at the start, let go, pressed again during the visible dim */
	play(steady, held, POLLS, 0);
	assert(delivered_at() == 9);
	/* a page curl: nothing counts under it, also after the dim is over; after it, a fresh press acts at once */
	for (int at = 0; at < 45; at++) {
		press_at(at, KEY_A);
		play(steady, one, POLLS, 350);
		assert(first_readable >= 20);
		int d = delivered_at();
		if (at < first_readable + 2) assert(d == -1);
		else if (at > first_readable + 2) assert(d == at);   /* (the poll after the curl's last frame still sees it: one poll of lag, never early) */
	}
	/* a card that opens with no dim and no curl: poll 0 comes at any point of the frame, so its frame can miss the first vblank
	 * and the old screen stays up through poll 1; a press reported at poll 2 may have been made under it: dropped, a press at
	 * poll 3 counts (the frame shown after poll 1 followed a vblank) */
	no_dim = true;
	for (int at = 0; at < 6; at++) {
		press_at(at, KEY_A);
		play(steady, one, POLLS, 0);
		assert(delivered_at() == (at < 3 ? -1 : at));
	}
	no_dim = false;
	/* a press at the card's own first frame, or before it was drawn, never acts, whatever the frames are like */
	for (int i = 0; i < POLLS; i++) stall[i] = 17 + 40 * (i % 5);
	for (int at = 0; at < 3; at++) { press_at(at, KEY_B); play(stall, one, POLLS, 0); assert(delivered_at() == -1); }
	/* direction keys and the other keys are not touched */
	for (int i = 0; i < POLLS; i++) one[i] = KEY_UP;
	play(steady, one, POLLS, 0);
	for (int p = 0; p < POLLS; p++) assert(seen[p] == KEY_UP);
	/* a press held back by a card that closed during its dim never reaches the next card */
	press_at(first_readable + 2, KEY_B);
	now_ms = T0; ui_resume_pending = UI_MOTION_PHASE_WAIT << UI_MOTION_PHASE_SHIFT; curl_busy = false; question_enter();
	for (int p = 0; p < 12; p++) { (void)question_keys(one[p]); present(now_ms + 1, 0); now_ms += 17; }
	ui_resume_pending = 0; question_enter(); assert(question_keys(0) == 0);
	/* the entry points the callers use (same signatures as the calls they replaced in the old text) */
	now_ms = T0; ui_resume_pending = 0; curl_busy = false;
	for (int p = 0; p < 4; p++) { (void)question_keys(0); now_ms += 17; }
	assert(question_keys(KEY_A) == KEY_A);                        /* a card long open: a press counts */
	ui_question_open();                                           /* a card opens again (a cancelled question): swap gate reset, and blind again */
	assert(swap_enters == 1 && question_keys(KEY_A) == 0);
	for (int p = 0; p < 4; p++) { (void)question_keys(0); now_ms += 17; }
	aside_ok = true;
	assert(ui_question_aside() && swap_enters == 1 && question_keys(KEY_B) == KEY_B);   /* Start over worked: nothing reopens */
	aside_ok = false;
	assert(!ui_question_aside() && swap_enters == 2 && question_keys(KEY_B) == 0);     /* it failed: the card is up again, unseen */
	for (int p = 0; p < 4; p++) { (void)question_keys(0); now_ms += 17; }
	turn_pending_value = true;
	assert(ui_question_turn_pending(7) && !ui_question_turn_pending(8) && question_keys(KEY_A) == 0);   /* PlayStation: asks the page turn, opens the card */
	swap_calls = 0;
	for (int p = 0; p < 4; p++) { (void)question_keys(0); now_ms += 17; }
	assert(ui_question_swap_keys(KEY_A, KEY_A) == KEY_A && swap_calls == 1 && swap_seen[0] == KEY_A && swap_masks[0] == KEY_A);   /* the gate sees the guarded keys */
	ui_question_open();
	assert(ui_question_swap_keys(KEY_A, KEY_A) == 0 && swap_seen[1] == 0 && swap_masks[1] == KEY_A);
	puts("The Continue question is answered only by a press made while a readable frame of the card was on the screen: dropped before it, held across it, under the dim's dark start, under a page curl, after a stall; kept and given once for a press during the visible dim, also with a 220 ms frame after it; dropped after a Home/sleep stall; never to the next card PASS");
	return 0;
}
