/* The Load rail comes from the same production board on every system. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "postcards.h"
#include "ui_rail_flags.h"

static void load_rail(bool used, bool numbered, bool image_ready)
{
 ui_button_t bar[UI_BAR_MAX];
 int count = pc_bar_build(bar, false, false, used, numbered, image_ready);
 assert(count == (image_ready ? 4 : 3));
 assert(bar[0].key == KEY_B && !strcmp(bar[0].label, "Back"));
 assert(bar[1].key == KEY_X && !strcmp(bar[1].label, "Toss"));
 assert(bar[2].key == KEY_A && !strcmp(bar[2].label, "Load"));
 assert((bar[1].on & R15_BAR_DISABLED) == (used && numbered ? 0 : R15_BAR_DISABLED));
 assert((bar[2].on & R15_BAR_DISABLED) == (used ? 0 : R15_BAR_DISABLED));
 if (image_ready) {
  assert(bar[3].key == KEY_R && !strcmp(bar[3].label, "Backups"));
  assert(!(bar[3].on & R15_BAR_DISABLED));
 }
}

int main(void)
{
 load_rail(false, true, true);
 load_rail(false, true, false);
 load_rail(true, true, true);
 load_rail(true, true, false);
 load_rail(true, false, true);  // Continue can load and stays protected from Toss.
 puts("Load rail: stable action positions, disabled empty actions and missing image fallback PASS");
}
