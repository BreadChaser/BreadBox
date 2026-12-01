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
 return 0;
}
