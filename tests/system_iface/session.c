#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "bb_registry.h"
static const char *const exta[]={".disc",".zip",NULL},*const extb[]={".cart",".zip",NULL};
static int counta(void) {return 4;}
static int countb(void) {return 7;}
static unsigned ticks;
static void tick(void){ticks++;}
static const bb_setting_desc schema[]={{.def={3,7}}};
unsigned bb_platform_model(void){return BB_NEW;}
static bool preview(const char *p,uint32_t *saved,bool (*cancel)(void *),void *arg)
{(void)p;(void)saved;(void)cancel;(void)arg;assert(0);return false;}
static unsigned probes;
static bool ready;
static void resume(bool enable){ready=enable;}
static bb_probe_result probe(const bb_probe_input *in,bb_entry *out)
{
 (void)out;
 probes++;
 return !strcmp(in->path,"mine.zip")?BB_PROBE_YES:BB_PROBE_MAYBE;
}
static const bb_shell_ops a={.count=counta,.resume=resume},b={.count=countb,.continue_path=preview};
const bb_system_t bb_system_ps1={.abi=BB_SYSTEM_ABI,.id="first",.tick=tick,.settings=schema,.nsettings=1,.short_name="A",.extensions=exta,.shell=&a,.probe=probe};
const bb_system_t bb_system_gba={.abi=BB_SYSTEM_ABI,.id="second",.short_name="B",.extensions=extb,.shell=&b};
static bool enough=true,released,claim_ok=true;
bool bb_platform_claim(const bb_system_t *s) {(void)s;assert(released);return claim_ok;}
void bb_platform_drop(void) {}
int bb_platform_count(const bb_system_t *s) {(void)s;return 0;}
bool bb_platform_release_menu(void) {assert(!released);released=true;return true;}
void bb_platform_restore_menu(void) {assert(released);released=false;}
bool bb_platform_budget(const bb_system_t *s) {(void)s;assert(released);return enough;}
int main(void) {
 _Static_assert(BB_SYSTEM_ABI==13,"scoped settings model requires ABI 13");
 assert(bb_system_ps1.settings_model==NULL);
 char counts[64];bb_system_counts(counts,sizeof(counts));assert(!strcmp(counts,"4 A + 7 B"));
 assert(bb_system_total()==11 && bb_system_for_path("test.CART")==&bb_system_gba);
 assert(!bb_system_for_path("ambiguous.zip"));
 assert(bb_system_continue_adapter("test.CART")==&bb_system_gba);
 assert(!bb_system_continue_adapter("ambiguous.zip") && !bb_system_continue_adapter("unknown"));
 assert(bb_setting(&bb_system_ps1,0)==7);
 bb_session_tick();assert(!ticks);
 assert(!bb_system_for_path("test") && !bb_system_for_path("test.unknown"));
 assert(!bb_session_active() && !bb_session_stereo);
 assert(!bb_session_resume_requested());
 probes=0;
 bb_system_resume("test.disc",true);assert(ready && probes==0);
 bb_system_resume("test.disc",false);assert(!ready && probes==0);
 bb_system_resume("mine.zip",true);assert(ready && probes==1);
 bb_system_resume("mine.zip",false);assert(!ready && probes==2);
 bb_system_resume("test.cart",true);assert(bb_session_resume_requested());
 bb_system_resume("test.cart",false);assert(!bb_session_resume_requested());
 bb_launch launch={0};
 assert(bb_session_begin(&bb_system_ps1,&launch));
 assert(!bb_session_begin(&bb_system_gba,&launch));
 bb_session_set_stereo(true);assert(bb_session_stereo);
 assert(bb_session_system()==&bb_system_ps1);bb_session_tick();assert(ticks==1);
 bb_session_end();assert(!bb_session_active() && !bb_session_stereo);
 enough=false;assert(!bb_session_begin(&bb_system_gba,&launch));assert(!bb_session_active());
 assert(!released);enough=true;claim_ok=false;assert(!bb_session_begin(&bb_system_gba,&launch));assert(!released && !bb_session_active());
 claim_ok=true;assert(bb_session_begin(&bb_system_gba,&launch));bb_session_end();
 puts("registry path selection, counts, session exclusivity and stereo cleanup PASS");
}
