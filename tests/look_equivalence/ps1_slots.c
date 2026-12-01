/* Real PS1 postcard browser (full savestates.c + statefile.c);
 * only GPU textures and core serialization are platform boundaries. */
#define BB_PS1_EQ
#include "dialogs.c"
#include "postcards.h"
#include "savestates.h"
#include "statefile.h"
#include "bb_slots.h"
#include "ui_trace_postcards.h"
#include "ui_motion.h"
#include "ui_words.h"
#include "safefile.h"
#include "postcard_files.h"
#include "../../core/libpcsxcore/psxcommon.h"
#include "../../core/libpcsxcore/r3000a.h"
#include "../../core/libpcsxcore/gpu.h"
#include "../../core/include/psemu_plugin_defs.h"
#include <sys/stat.h>

struct PcsxSaveFuncs SaveFuncs;
PcsxConfig Config;
bool __real_retro_serialize(void *data,size_t size){(void)data;(void)size;return false;}
bool __real_retro_unserialize(const void *data,size_t size){(void)data;(void)size;return false;}

#ifndef GPU_RGB565
#define GPU_RGB565 2
#endif
#ifndef GPU_LINEAR
#define GPU_LINEAR 1
#endif
#define PS1_STATE_SIZE 0x440000u
#define PS1_SPU_AT (32 + sizeof(u32) + sizeof(boolean) + 128 * 96 * 3 + 0x200000 + 0x80000 + 0x10000 + \
 offsetof(psxRegisters, gteBusyCycle) + sizeof(GPUFreeze_t) + 1024 * 512 * 2)
#define PS1_SPU_LEN (sizeof(SPUFreeze_t) + 512 * 1024 + 0x1000)

static bool ps1_head_ok(const void *h){return !strncmp(h,"STv4 PCSX",9) || !strncmp(h,"RASTATE",7);}
safe_format_t emu_state_format(void){return (safe_format_t){PS1_STATE_SIZE,32,ps1_head_ok};}
int dev_ui_take(void){return 0;}
void emu_osd_alert(const char *text){(void)text;}
bool video_snapshot(u16 *px,int w,int h){memset(px,0,(size_t)w*(size_t)h*2);return true;}
bool C3D_TexInit(C3D_Tex *tex,u16 w,u16 h,int fmt){(void)fmt;tex->size=(u32)w*(u32)h*2;tex->data=calloc(1,tex->size);return tex->data!=NULL;}
void C3D_TexFlush(C3D_Tex *tex){(void)tex;}
void C3D_TexSetFilter(C3D_Tex *tex,int mag,int min){(void)tex;(void)mag;(void)min;}
void C3D_TexDelete(C3D_Tex *tex){free(tex->data);tex->data=NULL;tex->size=0;}
bool cards_backup_group(int card,char *group,size_t gl,char *ext,size_t el,const char **label){(void)card;(void)group;(void)gl;(void)ext;(void)el;(void)label;return false;}
int card_saves(const void *data,size_t size){(void)data;(void)size;return 0;}
int cards_saves_now(int card){(void)card;return 0;}
void bb_later_do(bb_later_task *t){t->fn(t->arg);t->state=BB_LATER_DONE;}
bool bb_later_done(bb_later_task *t){return t->state==BB_LATER_DONE;}
void bb_continue_present_top(const char *t,C3D_Tex *tex,float w,float h,u32 s){(void)t;(void)tex;(void)w;(void)h;(void)s;}
void bb_continue_present_card(const char *t,C3D_Tex *tex,float w,float h,u32 s,const char *sys,bool older,bool fail){(void)t;(void)tex;(void)w;(void)h;(void)s;(void)sys;(void)older;(void)fail;}
const ui_button_t bb_continue_bar[4]={0};
int bb_continue_input(u32 k,bool older){(void)k;(void)older;return 0;}

void pc_card_clear(pc_card *c){memset(c,0,sizeof(*c));}
void pc_open(pc_view *v,bool saving,bool cont,const char *title,const char *stamp){memset(v,0,sizeof(*v));v->saving=saving;v->has_continue=cont;v->game=title;v->stamp=stamp;}
void pc_close(pc_view *v){(void)v;}
void pc_notice(pc_view *v,const char *text){v->notice=text;v->notice_t=2.5f;}
void pc_animate(pc_view *v,int anim,int card){v->anim=anim;v->anim_card=card;sfx_play(SFX_TOSS);}
bool pc_animating(const pc_view *v){return v->anim!=PC_ANIM_NONE;}
static void big_update(pc_view *v){(void)v;}
#include "page_turn.h"
#include "postcards-controller.inc"
#include "postcards-trace.inc"
#include "ps1-slots-real.inc"
#include "ps1-slots-view.inc"

static void draw_tex(C3D_Tex *t,float x,float y,float w,float h,float z){(void)t;(void)x;(void)y;(void)w;(void)h;(void)z;}
static void draw_preview(C3D_Tex *t,int sel,const char *empty,const char *line){(void)t;(void)sel;(void)empty;(void)line;}
static void draw_top(void *b){(void)b;}
static void resume_top(void *b){(void)b;}
static void resume_bottom(void *b){(void)b;}
static void draw_bottom(void *data)
{
 browser_t *b=data;
 if(b->page==STATES_PAGE_SLOTS)ui_trace_postcards(&slot_view,pc_layout);
 else {int n=b->page==STATES_PAGE_RING?SLOTS:b->cards_n;int sel=b->page==STATES_PAGE_RING?b->ring_sel:b->card_sel;ui_trace_begin(b->page==STATES_PAGE_RING?"Auto-saves":"Memory cards",n,sel,(int)state_list.scroll_target);for(int i=0;i<n;i++)ui_trace_row(i,"Backup","",0);}
 ui_button_t bar[UI_BAR_MAX];ui_bar_draw(bar,states_bar(b,bar));
}

static void write_real_ps1_state(const char *path,u8 tag,u32 saved_at)
{
 u8 *buf=calloc(1,PS1_STATE_SIZE);assert(buf);
 memcpy(buf,"STv4 PCSX v5.0",14);
 buf[64]=tag;
 u32 spu=PS1_SPU_LEN;
 memcpy(buf+PS1_SPU_AT,&spu,sizeof(spu));
 size_t at=PS1_SPU_AT+sizeof(spu)+spu;
 size_t pos=at+37018;
 memcpy(buf+pos,"ariblks",8);
 int32_t blks=0;
 memcpy(buf+pos+8,&blks,4);
 pos+=12;
 for(int i=0;i<8;i++){
  PadDataS pad={0};pad.saveSize=sizeof(PadDataS);
  memcpy(buf+pos,&pad,sizeof(pad));pos+=sizeof(pad);
 }
 state_trailer_t tr={0};
 memcpy(tr.magic,"PSX3Dsv1",8);
 tr.version=1;tr.data_len=(unsigned)pos;tr.tail=37018;tr.saved=saved_at;tr.id=tag;
 memcpy(buf+PS1_STATE_SIZE-sizeof(tr),&tr,sizeof(tr));
 assert(state_seal(buf,PS1_STATE_SIZE));
 assert(state_check(buf,PS1_STATE_SIZE)==STATE_OK);
 FILE *f=fopen(path,"wb");assert(f && fwrite(buf,1,PS1_STATE_SIZE,f)==PS1_STATE_SIZE && !fclose(f));
 free(buf);
}

static int run_case(const char *name,const char *keys,bool saving)
{
 setup(name,keys);int slot=0;states_pick_t pick={0};int answer=states_run(saving,"ps1","Test PS1",&slot,&pick);
 printf("%u %s answer=%d slot=%d page=%d exists=%d deleted=%d\n",step++,name,answer,slot,pick.page,access("ps1.st0",F_OK)==0,states_deleted.done);
 return answer;
}
/* ".." press, `gap` idle polls, press again, then B to cancel the question and B to leave */
static void gap_keys(char *out,size_t cap,char press,int gap)
{
 size_t n=0;out[n++]='.';out[n++]='.';out[n++]=press;
 for(int i=0;i<gap && n+8<cap;i++)out[n++]='.';
 out[n++]=press;memcpy(out+n,".b.b",5);
}
static bool interrupt_listing(void *unused){(void)unused;return false;}
static void unavailable_backups(void)
{
 browser_t b={.page=STATES_PAGE_RING};
 {bool loaded=false;ring_load(&b,"missing",&loaded);}assert(!strcmp(state_value(0,&b),"Empty"));
 release(&b);
 memset(&b,0,sizeof(b));b.page=STATES_PAGE_RING;
 history_set_checkpoint(interrupt_listing,NULL);
 {bool loaded=false;ring_load(&b,"ps1",&loaded);}
 history_set_checkpoint(NULL,NULL);
 assert(b.ring_n<0 && !strcmp(state_value(0,&b),"Unavailable"));
 ui_button_t bar[UI_BAR_MAX];int n=states_bar(&b,bar);
 for(int i=0;i<n;i++)assert(bar[i].key!=KEY_A);
 if(theme_is_room()) {
  host_text_begin();backups_card(&b);host_text_on=false;
  assert(host_text_find("Auto-saves")>=0 && host_text_find("Unavailable")>=0);
  b.page=STATES_PAGE_CARDS;
  host_text_begin();backups_card(&b);host_text_on=false;
  assert(host_text_find("Memory cards")>=0 && host_text_find("No memory card copies yet")<0);
 }
 release(&b);
}
int main(int argc,char **argv)
{
 assert(argc==2&&!FT_Init_FreeType(&ft));assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));config_reset_defaults();g_cfg.theme=theme_from_saved_id(argv[1]);history_set_root("history");
 write_real_ps1_state("ps1.st0",0x42,1762905540u);
 run_case("load","..a",false);run_case("replace-cancel","..a.b.b",true);
 /* A replace or a toss asks first; its confirm is the same button again and counts only once the question has been visible
  * 0.56 s. Presses 1, 2 and 20 frames (60 Hz) after the question must only keep asking: the card stays, a B ends it. */
 {const u64 slow=script_step;script_step=SYSCLOCK_ARM11/60;
  static const int gaps[]={1,2,20};
  for(unsigned g=0;g<sizeof(gaps)/sizeof(*gaps);g++){
   char keys[64],name[40];
   gap_keys(keys,sizeof(keys),'a',gaps[g]);snprintf(name,sizeof(name),"replace-gap-%d",gaps[g]);
   assert(run_case(name,keys,true)==-1 && access("ps1.st0",F_OK)==0);
   gap_keys(keys,sizeof(keys),'x',gaps[g]);snprintf(name,sizeof(name),"delete-gap-%d",gaps[g]);
   assert(run_case(name,keys,false)==-1 && access("ps1.st0",F_OK)==0 && !states_deleted.done);
  }
  /* The same presses a visible 0.56 s later count: the control that the guard is a wait, not a block. */
  {char keys[96];size_t n=0;keys[n++]='.';keys[n++]='.';keys[n++]='a';for(int i=0;i<36;i++)keys[n++]='.';keys[n++]='a';for(int i=0;i<16;i++)keys[n++]='.';memcpy(keys+n,"b.b",4);   /* the confirm hands over through a 0.15 s dim: idle polls after it */
   assert(run_case("replace-after-wait",keys,true)!=-1);}
  script_step=slow;}
 run_case("delete-cancel","..x.b.b",false);run_case("delete","..x...x..b",false);assert(access("ps1.st0",F_OK));
 {char st[16];int before=0;for(int i=1;i<=9;i++){snprintf(st,sizeof(st),"ps1.st%d",i);before+=access(st,F_OK)==0;}
  assert(run_case("save-down-with-a","..q..b",true)==-1);assert(run_case("load-down-with-a","..q..b",false)==-1);
  run_case("delete-down-with-x","..w..w..b",false);
  int after=0;for(int i=1;i<=9;i++){snprintf(st,sizeof(st),"ps1.st%d",i);after+=access(st,F_OK)==0;}
  assert(after==before);}
 run_case("empty-save","..a",true);run_case("all-slots","..d.d.d.d.r.r.u.u.l.l.b",true);
 run_case("backup-pages","..r.d.u.r.d.u.l.l.b",false);run_case("backup-ends","..R.u.u.d.R.u.L.L.b",false);run_case("touch-slot","..t.b",true);
 hist_entry_t entries[4];assert(history_list("ps1",false,entries,4)==1);
 FILE *saved=fopen(entries[0].path,"rb");assert(saved);
 u8 head[68]={0};assert(fread(head,1,sizeof(head),saved)==sizeof(head));fclose(saved);
 assert(!memcmp(head,"STv4 PCSX v5.0",14) && head[64]==0x42);
 unavailable_backups();
 if(!theme_is_room()) {
  unsigned kept=sound;pc_view v;pc_open(&v,false,false,"Test","PS1");
  for(int i=0;i<PC_SLOTS;i++)v.card[i].used=true;
  for(int i=0;i<60;i++)pc_tick(&v,1/60.0f);
  assert(v.card[0].lift>.99f);
  float x,y,w,h,t;pc_layout(&v,0,&x,&y,&w,&h,&t);
  fake_touch=(touchPosition){(u16)x,(u16)(y-h/2-1)};
  u32 k=KEY_TOUCH;assert(!pc_input(&v,&k) && v.sel==0);
  fake_touch=(touchPosition){(u16)x,(u16)y};k=KEY_TOUCH;assert(pc_input(&v,&k));
  sound=kept;
 }
 puts("BACKUP state");return 0;
}
