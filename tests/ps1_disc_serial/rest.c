/* What the real disc check, core rules and presets refer to and this test never reaches. */
#include "psxcommon.h"
#include "r3000a.h"
#include "new_dynarec/new_dynarec.h"

struct ndrc_globals ndrc_g;
int padToggleAnalog(unsigned int index) { (void)index; return 0; }
int padAnalogMode(unsigned int index) { (void)index; return 0; }
unsigned char McdDisable[2];
void options_mark_updated(void) {}
int config_controller(void) { return 0; }
int config_in_game(void) { return 0; }
void cheats_disc_changed(void) {}
