#include "cold_code.h"
#include "settings_turn.h"

#ifdef __3DS__
BB_MENU_CODE bool bb_settings_visible(void)
{
 return !aptShouldClose() && gspHasGpuRight();
}

BB_MENU_CODE bool bb_settings_turn(void)
{
 return aptMainLoop() && bb_settings_visible();
}
#endif
