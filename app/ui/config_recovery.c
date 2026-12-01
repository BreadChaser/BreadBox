/* Use the shared questions on the rare boot that cannot read config.ini. */
#include "app_config.h"
#include "bb_platform.h"
#include "ui.h"
#include "ui_words.h"

config_result config_recovery_prompt(config_result result)
{
 while(result==CONFIG_UNREADABLE || result==CONFIG_PARTIAL){
  if(!bb_platform_menu_running())break;
  const char *message=result==CONFIG_PARTIAL ?
   "BreadBox could only read part of your settings. Try again or use defaults for now." :
   "BreadBox could not read your settings. Try again or use defaults for now.";
  bool retry=ui_confirm_notice(UI_SETTINGS_UNAVAILABLE,message,"A  Try again","B  Defaults",false);
  if(aptShouldClose())break;
  if(!gspHasGpuRight())continue;
  if(retry){result=config_load();continue;}
  bool reset=ui_confirm_destructive("Use default settings?",
   "Keep your settings file and use defaults for this session, or set the file aside and start over.",
   "A  Start over","B  This session",false);
  if(aptShouldClose())break;
  if(!gspHasGpuRight())continue;
  if(!reset)break;
  if(config_recover_defaults())return CONFIG_MISSING;
  ui_confirm_ok("Settings file kept","BreadBox could not set the file aside. Changes for this session are temporary.",false);
  break;
 }
 return result;
}
