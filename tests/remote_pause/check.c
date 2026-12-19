/* A key sent through the dev remote (ui-key x) reaches the pause hotkey exactly as a pressed button does:
 * the hotkey needs the key both newly down and held, so the remote's key counts as held for its one poll. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "app_input.h"
#include "bb_controls.h"

static u32 hw_held, hw_down;
void hidScanInput(void) {}
u32 hidKeysHeld(void) { return hw_held; }
u32 hidKeysDown(void) { return hw_down; }
void hidTouchRead(touchPosition *p) { memset(p, 0, sizeof(*p)); }

static unsigned actions_now(const bb_controls *c)
{
 u32 game;
 input_poll();
 return bb_controls_actions(c, input_keys_held(), input_keys_down(), &game);
}

int main(void)
{
 static bb_controls c;
 memset(&c, 0, sizeof(c));
 c.keys[2] = KEY_X;
 c.profile.value[BB_CONTROL_PAUSE] = 1;   /* the default Pause hotkey: X */

 uint32_t pad[16],a,b;
 bb_controls_map(&c,pad,&a,&b);
 assert(actions_now(&c) == 0);
 hw_held = hw_down = KEY_X;   /* a real press */
 assert(actions_now(&c) & 1);
 hw_held = hw_down = 0;

 assert(actions_now(&c) == 0);
 assert(input_remote_key("x"));   /* the same press from ui-key */
 assert(actions_now(&c) & 1);
 assert(actions_now(&c) == 0);    /* it lasts one poll only */

 assert(!input_remote_key("nonsense"));
 assert(input_remote_key("a"));
 assert(actions_now(&c) == 0 && input_keys_down() == KEY_A);   /* another key is not Pause */
 assert(actions_now(&c) == 0 && input_keys_down() == 0 && input_keys_held() == 0);
 puts("remote_pause: ok");
 return 0;
}
