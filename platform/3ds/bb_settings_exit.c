/* The settings file at the app's end: asked for once, waited for at most SETTINGS_EXIT_MS while the applet loop keeps
 * being serviced (as settle_on_exit does for the saves), never started when the exit was abandoned (a thread still owns
 * what a write could touch). Whatever the wait ends with, the file is the whole old or the whole new one (safefile). */
#include <stdbool.h>
#include <stdint.h>
#include "cold_code.h"
#include "bb_platform.h"
#include "bb_system.h"
#include "bb_save.h"
#include "app_config.h"
#include "app_log.h"
BB_MENU_OBJECT;

#define SETTINGS_EXIT_MS 5000ULL   /* three tries of a slow card fit many times over */

static const char settings_exit_skipped[] = "exit: abandoned, the settings writer is not started\n";
static const char settings_exit_late[] = "exit: settings writer still busy after %llu ms\n";

bool bb_platform_settings_exit(void)
{
 if(bb_exit_abandoned()){log_printf(settings_exit_skipped);return config_last_save_ok();}
 config_save();
 bool apt_running=!aptShouldClose();
 u64 start=osGetTime();
 while(!bb_save_settle_timeout(50000000ULL)){
  if(apt_running)apt_running=aptMainLoop();
  if(osGetTime()-start>=SETTINGS_EXIT_MS){log_printf(settings_exit_late,SETTINGS_EXIT_MS);return false;}
 }
 return config_last_save_ok();
}
