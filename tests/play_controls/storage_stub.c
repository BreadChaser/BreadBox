#include "gba_touch.h"
#include "bb_controls.h"
bb_controls bb_active_controls;
gba_touch_config gba_touch_settings={{-1,-1,-1,-1},0,0};
bool gba_touch_overridden(unsigned i) {(void)i;return false;}
bool gba_touch_inherited(unsigned i,int *v) {(void)i;*v=0;return true;}

int control_side(void){return 0;}


bool ps1_touch_descriptor(unsigned f,bool n,control_descriptor_t *d){(void)f;(void)n;(void)d;return false;}

/* The touch buttons' own (Clean / Flat) panel: the pen panel has its own test (tests/play_panel). */
bool test_pen_panel;
bool play_panel_pen(bool newer){(void)newer;return test_pen_panel;}
