/* A shortcut start's wait for folders, the library and the game's checks: the
 * launch-wait card with the game's name, and B or the card's Cancel. The wait
 * has no deadline of its own: the search is bounded by the library. */
#include "bb_loading.h"
#include <3ds.h>
#include <string.h>

#include "app_input.h"
#include "bb_forwarder_app.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "r15_screens.h"
#include "ui.h"
#include "ui_format.h"

BB_MENU_OBJECT;


static const bb_forwarder_launch *wait_launch BB_MENU_BSS;
static bool wait_released BB_MENU_BSS, wait_stopped BB_MENU_BSS;   // stopped: the answer stays true

void bb_forwarder_wait_begin(const bb_forwarder_launch *launch)
{
 wait_launch = launch;
 wait_released = wait_stopped = false;
}

bool bb_forwarder_waiting(void) { return wait_launch != NULL; }

bool bb_forwarder_wait_canceled(void)
{
 if (!wait_launch)
  return false;
 if (wait_stopped || !aptMainLoop())
  return wait_stopped = true;
 bb_loading_tick(true);
 input_poll();
 u32 keys = input_keys_down();
 if (bb_loading_visible()) keys = r15_progress_touch(keys);
 bool pressed = wait_released && (keys & KEY_B);
 if (!(input_keys_held() & (KEY_B | KEY_TOUCH)))
  wait_released = true;
 return wait_stopped = pressed;
}
