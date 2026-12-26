#pragma once
#include <stdbool.h>
/* Whether a button on the bottom screen does something in the running game. Host builds without the controls say no. */
#if defined(__3DS__) || defined(TEST_BUTTON_WRAPPERS)
#include "bb_feature_ui.h"
static inline bool touch_buttons_used(void)
{
 const bb_controls *c=&bb_active_controls;
 for(unsigned i=c->profile.model==BB_NEW?2:0;i<4;i++)   /* a New 3DS has real ZL and ZR: slots 0 and 1 are not drawn */
  if(bb_controls_target(c,BB_CONTROL_TOUCH+i))return true;
 return false;
}
#else
static inline bool touch_buttons_used(void){return false;}
#endif
