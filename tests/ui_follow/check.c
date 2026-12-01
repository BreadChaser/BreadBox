#include <assert.h>
#include "ui_follow.h"

#define OBJ 7u

int main(void)
{
 ui_follow f = {0};
 /* nothing started: keys pass through and nothing is due */
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, 0) == KEY_A);
 assert(!ui_follow_due(&f, false, 0, false, OBJ, 0));

 /* A, A: the repeat is taken off the keys, kept once, applied when the transition ended */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, 0, false, OBJ, .1f) == 0 && !ui_follow_due(&f, true, 0, false, OBJ, .1f));
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .2f) == 0);   /* pressed again: still one */
 assert(!ui_follow_due(&f, true, 0, false, OBJ, .3f));                   /* still playing */
 assert(ui_follow_due(&f, false, 0, false, OBJ, 1.05f));
 assert(!ui_follow_due(&f, false, 0, false, OBJ, 1.05f));                /* once */

 /* B or any other key calls the kept press off and passes through */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 assert(ui_follow_filter(&f, KEY_B, false, OBJ, .2f) == KEY_B);
 assert(!ui_follow_due(&f, false, 0, false, OBJ, 1));

 /* A with another key in the same poll is no repeat */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A | KEY_Y, false, OBJ, .1f) == KEY_Y && !ui_follow_due(&f, false, 0, false, OBJ, 1));

 /* a move calls it off, even with A */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 assert(ui_follow_filter(&f, KEY_DOWN, true, OBJ, .2f) == KEY_DOWN && !ui_follow_due(&f, false, 0, false, OBJ, 1));
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, true, OBJ, .1f) == 0 && !ui_follow_due(&f, false, 0, false, OBJ, 1));

 /* a different object (a tap on another box) calls it off: it never acts on something else */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 assert(!ui_follow_due(&f, false, 0, false, OBJ + 1, 1));
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ + 1, .1f) == 0 && !ui_follow_due(&f, false, 0, false, OBJ, 1));

 /* a short life: the box was not out within UI_FOLLOW_LIFE_S, the press is dropped */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .5f) == 0);
 assert(!ui_follow_due(&f, false, 0, false, OBJ, UI_FOLLOW_LIFE_S + .01f));
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, UI_FOLLOW_LIFE_S + .01f) == 0 && !ui_follow_due(&f, false, 0, false, OBJ, UI_FOLLOW_LIFE_S + .02f));
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, UI_FOLLOW_LIFE_S - .01f) == 0 && ui_follow_due(&f, false, 0, false, OBJ, UI_FOLLOW_LIFE_S - .01f));

 /* a tap on the card is A with the touch bit: it counts as the repeat */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A | KEY_TOUCH, false, OBJ, .1f) == KEY_TOUCH);
 assert(ui_follow_due(&f, false, 0, false, OBJ, 1));

 /* a new transition forgets a stale press; leaving the screen cancels */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 ui_follow_begin(&f, KEY_A, OBJ, 2);
 assert(!ui_follow_due(&f, false, 0, false, OBJ, 2.1f));
 ui_follow_begin(&f, KEY_A, OBJ, 2);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, 2.1f) == 0);
 ui_follow_cancel(&f);
 assert(!ui_follow_due(&f, false, 0, false, OBJ, 2.2f));
 /* keys of the ending poll call it off like while it played: B on the very frame the transition ends */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 assert(!ui_follow_due(&f, false, KEY_B, false, OBJ, 1));
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 assert(!ui_follow_due(&f, false, KEY_DOWN, true, OBJ, 1));
 /* a fresh A on that frame is the same press, not two */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 assert(ui_follow_due(&f, false, KEY_A, false, OBJ, 1));

 /* the transition's later stage: the life counts from it (cover wait, then the lift) */
 ui_follow_begin(&f, KEY_A, OBJ, 0);
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, .1f) == 0);
 ui_follow_stage(&f, 1.0f);
 assert(ui_follow_filter(&f, 0, false, OBJ, 2.0f) == 0);
 assert(ui_follow_due(&f, false, 0, false, OBJ, 1.0f + UI_FOLLOW_LIFE_S - .01f));

 /* once over, it follows nothing: later presses of the key pass and nothing is kept (no stale strip) */
 assert(ui_follow_filter(&f, KEY_A, false, OBJ, 5) == KEY_A && !ui_follow_due(&f, false, 0, false, OBJ, 5));
 ui_follow_begin(&f, KEY_B, OBJ, 0);
 assert(!ui_follow_due(&f, false, 0, false, OBJ, 1) && ui_follow_filter(&f, KEY_B, false, OBJ, 1.1f) == KEY_B);
 return 0;
}
