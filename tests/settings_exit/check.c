/* BreadBox: the settings file at the app's end (platform/3ds/bb_settings_exit.c). Bounded, the applet loop serviced
 * while it waits, and never started when the exit was abandoned. Fakes for the clock, APT and the writer. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "3ds.h"
static uint64_t now_ms;static int saves,pumps,settles;static bool abandoned,closing,written;
static int answer_after=-1;   /* settles until the writer is done; -1: it never answers */
static int apt_left=1000;
uint64_t osGetTime(void){return now_ms;}
bool aptShouldClose(void){return closing;}
bool aptMainLoop(void){pumps++;return --apt_left>0;}
bool bb_exit_abandoned(void){return abandoned;}
void config_save(void){saves++;}
bool config_last_save_ok(void){return written;}
bool bb_save_settle_timeout(uint64_t ns)
{
 settles++;
 if(answer_after>=0 && settles>answer_after){written=true;return true;}
 now_ms+=ns/1000000;return false;
}
void log_printf(const char *f,...){(void)f;}
#include "../../platform/3ds/bb_settings_exit.c"
static void reset(void){now_ms=0;saves=pumps=settles=0;abandoned=closing=written=false;answer_after=-1;apt_left=1000;}
int main(void)
{
 reset();answer_after=3;
 assert(bb_platform_settings_exit() && saves==1 && pumps==3);   /* waits for the writer, the applet loop serviced meanwhile */
 puts("Exit: the settings write is asked for and waited for while APT is serviced PASS");
 reset();
 assert(!bb_platform_settings_exit() && saves==1 && now_ms>=SETTINGS_EXIT_MS && now_ms<SETTINGS_EXIT_MS+100);
 puts("Exit: a writer that never answers ends the wait in bounded time PASS");
 reset();apt_left=2;
 assert(!bb_platform_settings_exit() && pumps==2);   /* once APT says the app ends, it is not called again */
 reset();closing=true;answer_after=2;
 assert(bb_platform_settings_exit() && !pumps);   /* a close already requested: APT is not pumped */
 puts("Exit: APT is pumped only while it runs PASS");
 reset();abandoned=true;written=true;
 assert(bb_platform_settings_exit() && !saves && !settles);
 reset();abandoned=true;
 assert(!bb_platform_settings_exit() && !saves && !settles);
 puts("Exit: an abandoned exit starts no settings write and does not wait PASS");
 return 0;
}
