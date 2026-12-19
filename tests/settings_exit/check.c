/* Closing saves enqueue once, use the shared drain and keep old settings on a failed write. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include "3ds.h"

static unsigned saves, drains;
static bool abandoned, settled, written;
bool bb_exit_abandoned(void){return abandoned;}
void config_save_on_exit(void){saves++;}
bool config_last_save_ok(void){return written;}
bool bb_platform_exit_drain_saves(void){drains++;return settled;}
void log_printf(const char *fmt,...){(void)fmt;}
#include "../../platform/3ds/bb_settings_exit.c"

int main(void)
{
 settled=written=true;
 assert(bb_platform_settings_exit() && saves==1 && drains==1);
 settled=false;
 assert(!bb_platform_settings_exit() && saves==2 && drains==2);
 settled=true;written=false;
 assert(!bb_platform_settings_exit() && saves==3 && drains==3);
 abandoned=true;
 assert(!bb_platform_settings_exit() && saves==3 && drains==3);
 written=true;
 assert(bb_platform_settings_exit() && saves==3 && drains==3);
 puts("Exit: settings use the shared drain, report failure and never start after abandonment PASS");
 return 0;
}
