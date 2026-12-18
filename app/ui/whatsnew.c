#include "cold_code.h"
#include "whatsnew.h"

/* Fresh install or update, the card shows once for the release (whatsnew_model.c): the seen value decides, so a start
 * reads no folder to find out whether earlier data is there. (The scan it replaces took the empty folders the start
 * itself had just made for a previous install, and cost five directory opens before the first picture.) */
/* The decision itself lives in whatsnew_seen.c: this object sits in a fixed linker hole. */
PSX3D_COLD void bb_whatsnew_boot(bool had_config){bb_whatsnew_seen_boot(had_config);}
BB_MENU_CODE bool bb_whatsnew_due(void){return bb_whatsnew_seen_take(false);}
PSX3D_COLD void bb_whatsnew_defer(void){bb_whatsnew_seen_defer();}
PSX3D_COLD bool bb_whatsnew_take(void){return bb_whatsnew_seen_take(true);}
