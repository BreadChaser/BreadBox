#pragma once
#include "cold_code.h"
/* Host harnesses build each controller separately. The device links one copy. */
#if defined(__3DS__) && !defined(BB_DEFINE_QUICK_NOTICES)
#define QUICK_NOTICE(name,text) extern const char name[]
#else
#define QUICK_NOTICE(name,text) const char name[] BB_MENU_TEXT_CONST=text
#endif
QUICK_NOTICE(quick_missing,"No quick save yet.");
QUICK_NOTICE(quick_saved,"Quick saved.");
QUICK_NOTICE(quick_loaded,"Quick loaded. Undo is available in Pause.");
QUICK_NOTICE(quick_failed,"Could not save or load. Check the SD card.");
#undef QUICK_NOTICE
void bb_quick_wait(bool save,bool show_game);
void bb_undo_mark(void);
const char *bb_undo_age(void);
