#include <assert.h>
#include <3ds.h>
#include "ui_guard.h"

int main(void)
{
 /* the destructive-dialog guard: A, X, Y wait until the dialog has been visible 560 ms; B, directions never wait */
 assert(UI_GUARD_DESTRUCTIVE_TICKS == 560);
 assert(ui_guard_keys(KEY_A | KEY_B, 0, UI_GUARD_DESTRUCTIVE_TICKS) == KEY_B);
 assert(ui_guard_keys(KEY_A | KEY_X | KEY_Y | KEY_DOWN | KEY_L, 559, UI_GUARD_DESTRUCTIVE_TICKS) == (KEY_DOWN | KEY_L));
 assert(ui_guard_keys(KEY_A | KEY_X | KEY_Y, 560, UI_GUARD_DESTRUCTIVE_TICKS) == (KEY_A | KEY_X | KEY_Y));
 assert(ui_guard_keys(KEY_A | KEY_TOUCH, 10, UI_GUARD_DESTRUCTIVE_TICKS) == KEY_TOUCH);
 /* a touch on a button that has just appeared: a finger already down is no press, a finger that came after a release is */
 bool armed = false;
 assert(!ui_touch_armed(&armed, true) && !ui_touch_armed(&armed, true));   /* resting there as the card came up */
 assert(ui_touch_armed(&armed, false) && ui_touch_armed(&armed, true));      /* lifted once; the next touch counts */
 return 0;
}
