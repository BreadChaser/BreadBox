#include "bb_session_undo.h"
#include <assert.h>
static void undo_quick_load(void){assert(0);}
#include <stdio.h>
#include <string.h>
#include "bb_registry.h"
#include "bb_memprobe.h"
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
static void release_a(void),release_b(void);
static const bb_shell_ops a={.count=counta,.resume=resume,.release_menu=release_a},b={.count=countb,.continue_path=preview,.release_menu=release_b};
const bb_system_t bb_system_ps1={.abi=BB_SYSTEM_ABI,.id="first",.models=BB_MODEL_ALL,.budget={[BB_NEW]={0,0,512,0}},.tick=tick,.settings=schema,.nsettings=1,.short_name="A",.extensions=exta,.shell=&a,.probe=probe};
const bb_system_t bb_system_gba={.abi=BB_SYSTEM_ABI,.id="second",.models=BB_MODEL_NEW,.budget={[BB_NEW]={2112,4096,8320,0}},.short_name="B",.extensions=extb,.shell=&b};
static bool released,claim_ok=true;
static size_t heap_block=8u<<20,linear_block=8u<<20;
static unsigned claims,releases,system_releases,shelf_releases;
static size_t shelf_bytes;
size_t bb_exec_capacity(void){return 8320u<<10;}
static void release_a(void){assert(released && system_releases==0);system_releases++;}
static void release_b(void){assert(released && system_releases==1);system_releases++;}
bool bb_platform_claim(const bb_system_t *s) {(void)s;assert(released);claims++;return claim_ok;}
void bb_platform_drop(void) {}
int bb_platform_count(const bb_system_t *s) {(void)s;return 0;}
bool bb_platform_release_menu(void) {assert(!released);releases++;system_releases=0;released=true;return true;}
void bb_platform_restore_menu(void) {assert(released);released=false;}
void bb_mem_probe(const char *label,bb_mem *out)
{
 (void)label;
 assert(released && system_releases==2);
 *out=(bb_mem){.heap_largest=heap_block,.linear_largest=linear_block};
}
bool covers_kept_shelf_release(void)
{
 if(!shelf_bytes)return false;
 shelf_releases++;
 linear_block+=shelf_bytes;
 shelf_bytes=0;
 return true;
}
static void refuse_at_budget(void)
{
 unsigned before=claims;
 assert(!bb_session_begin(&bb_system_gba,NULL));
 assert(!released && !bb_session_active() && claims==before);
}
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
 bb_session_undo=undo_quick_load;
 assert(!bb_session_begin(&bb_system_gba,&launch) && bb_session_undo);
 bb_session_set_stereo(true);assert(bb_session_stereo);
 assert(bb_session_system()==&bb_system_ps1);bb_session_tick();assert(ticks==1);
 bb_session_end();assert(!bb_session_active() && !bb_session_stereo);
 assert(!bb_session_undo);
 bb_system_t old_only=bb_system_ps1;
 old_only.models=BB_MODEL_OLD;
 unsigned before=releases;
 assert(!bb_session_begin(&old_only,&launch) && releases==before);
 /* Enough total memory in either pool, but no contiguous block large enough. */
 shelf_bytes=512u<<10;
 heap_block=(2112u<<10)-1;refuse_at_budget();
 assert(shelf_bytes && !shelf_releases); /* dropping linear memory cannot repair the heap */
 shelf_bytes=0;
 heap_block=2112u<<10;linear_block=(4096u<<10)-1;refuse_at_budget();
 shelf_bytes=512u<<10;
 linear_block=(4096u<<10)-shelf_bytes;
 assert(bb_session_begin(&bb_system_gba,&launch) && shelf_releases==1);
 bb_session_end();
 shelf_bytes=512u<<10;linear_block=(4096u<<10)-shelf_bytes-1;
 refuse_at_budget();
 assert(shelf_releases==2 && !shelf_bytes);
 linear_block=4096u<<10;
 claim_ok=false;assert(!bb_session_begin(&bb_system_gba,&launch));assert(!released && !bb_session_active());
 claim_ok=true;assert(bb_session_begin(&bb_system_gba,&launch));bb_session_end();
 const char *ids[]={"gba","gb","nes","ps1"};
 for(unsigned i=0;i<4;i++) {
  bb_system_t next=bb_system_gba;
  next.id=ids[i];
  assert(bb_session_begin(&bb_system_ps1,&launch));
  bb_session_undo=undo_quick_load;
  bb_session_end();
  assert(!bb_session_undo);
  bb_session_undo=undo_quick_load; /* exercise start independently */
  assert(bb_session_begin(&next,&launch) && !bb_session_undo);
  bb_session_end();
 }
 puts("registry path selection, counts, session exclusivity and stereo cleanup PASS");
}
