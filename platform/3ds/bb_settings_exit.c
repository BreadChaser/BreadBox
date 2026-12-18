/* Exit settings share the save watchdog and are always written on a worker. */
#include <stdbool.h>
#include "cold_code.h"
#include "bb_platform.h"
#include "bb_system.h"
#include "app_config.h"
#include "app_log.h"
BB_MENU_OBJECT;

static const char settings_exit_skipped[] = "exit: abandoned, the settings writer is not started\n";

bool bb_platform_settings_exit(void)
{
 if(bb_exit_abandoned()){log_printf(settings_exit_skipped);return config_last_save_ok();}
 config_save_on_exit();
 return bb_platform_exit_drain_saves() && config_last_save_ok();
}
