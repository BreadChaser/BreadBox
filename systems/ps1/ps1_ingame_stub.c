/* PS1 pause-controls and controls-reset trampolines into romfs:/modules/ingame.bbp.
 * Lives under systems/ps1/ so real-shell files stay system-agnostic (S11 shell-guard).
 * GPL-2.0-or-later. */
#include <stdbool.h>
#include <stddef.h>
#include "cold_code.h"
#include "ingame_image.h"
#include "ps1_settings.h"

BB_MENU_OBJECT_TEXT_CONST;

static const bb_ingame_exports *acquire_exp(void)
{
 if(!bb_ingame_image_acquire())
  return NULL;
 const bb_ingame_exports *exp = bb_ingame_image_exports();
 if(!exp)
  bb_ingame_image_release_ref();
 return exp;
}

void ps1_settings_controls_reset(void)
{
 const bb_ingame_exports *exp = acquire_exp();
 if(exp && exp->sys_settings.controls_reset)
  exp->sys_settings.controls_reset();
 if(exp)
  bb_ingame_image_release_ref();
}

void ps1_pause_controls(bool game)
{
 const bb_ingame_exports *exp = acquire_exp();
 if(exp && exp->sys_settings.pause_controls)
  exp->sys_settings.pause_controls(game);
 if(exp)
  bb_ingame_image_release_ref();
}
