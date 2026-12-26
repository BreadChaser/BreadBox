#include "cold_code.h"
#include "settings_turn.h"

#ifdef __3DS__
#include <3ds.h>
static aptHookCookie read_hook BB_LATE_BSS;
static BB_MENU_CODE void stop_read(APT_HookType event,void *arg)
{
 if(event==APTHOOK_ONSUSPEND || event==APTHOOK_ONSLEEP || event==APTHOOK_ONEXIT)
  __atomic_store_n((int *)arg,1,__ATOMIC_RELEASE);
}
BB_MENU_CODE void bb_settings_watch_read(int *stop)
{
 if(stop)aptHook(&read_hook,stop_read,stop);
 else aptUnhook(&read_hook);
}
BB_MENU_CODE bool bb_settings_visible(void)
{
 return !aptShouldClose() && gspHasGpuRight();
}

BB_MENU_CODE bool bb_settings_turn(void)
{
 return aptMainLoop() && bb_settings_visible();
}
#endif
