#include "cheat_undo.h"
#include "cold_code.h"
BB_MENU_OBJECT;   /* menu code: its strings and tables go to the linker gaps */

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
static inline const bb_cheat_undo_api *cu_api(void)
{
 const bb_resident_exports *e = bb_resident_exports_get();
 return e ? e->cheat_undo : NULL;
}
BB_MENU_CODE void cheat_undo_forget(cheat_undo **state)
{
 const bb_cheat_undo_api *a = cu_api();
 if (a) a->forget(state);
}
BB_MENU_CODE void cheat_undo_clear_saved(cheat_undo *u)
{
 const bb_cheat_undo_api *a = cu_api();
 if (a) a->clear_saved(u);
}
BB_MENU_CODE void cheat_undo_sync(cheat_undo **state, const char *const *codes, int n, uint8_t *ram, void (*invalidate)(uint32_t, unsigned))
{
 const bb_cheat_undo_api *a = cu_api();
 if (a) a->sync(state, codes, n, ram, invalidate);
}
#else
#include "../../modules/resident/cheat_undo.c"
#endif
