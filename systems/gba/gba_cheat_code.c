#include "gba_cheat_code.h"
#include "cold_code.h"
BB_MENU_OBJECT;

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
BB_MENU_CODE bool gba_cheat_code_valid(const char *code)
{
 const bb_resident_exports *e = bb_resident_exports_get();
 return e && e->codebreaker ? e->codebreaker->valid(code) : false;
}
#else
#include "../../modules/resident/gba_cheat_code.c"
#endif
