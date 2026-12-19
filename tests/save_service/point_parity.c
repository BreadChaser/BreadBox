/* Real cartridge service and PS1 Continue writer, with a deterministic core
 * and the production final queue, archive protocol and storage on both sides. */
#define main legacy_check_main
#include "check.c"
#undef main
#include "bb_final.h"
#include "bb_state_disk.h"
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
#define PATH_LEN 512
#define PSX3D_COLD_FN(name)
#define PSX3D_STATE_DIR "."
#define PS1_FORMAT_GROUP snprintf
enum {STATE_AUTO=10,STATE_WHY_MANUAL,STATE_WHY_EXIT,STATE_WHY_TIMER,UNDO_START};
static unsigned state_reason;
static const char game_name[]="ps1-parity";
static bool continue_frozen;
bool clip_replay_session;
static const bool g_new3ds=true;
static bool dev_remote_game(void){return false;}
static void autosave_wait(void){bb_save_settle();}
static size_t retro_serialize_size(void){return sizeof(bb_state_header)+144;}
static bool retro_serialize(void *p,size_t n)
{
 memset(p,position,n);memcpy(p,"STv4 PCSX",9);
 ((unsigned char *)p)[9]=state_reason;
 return true;
}
static bool valid(const void *p){return !memcmp(p,"STv4 PCSX",9);}
static safe_format_t emu_state_format(void)
{return (safe_format_t){.size=retro_serialize_size(),.head=32,.valid=valid};}
static void state_ext(char *p,size_t n,int slot){assert(slot==STATE_AUTO);snprintf(p,n,".sta");}
static void make_path(char *p,size_t n,const char *root,const char *ext){snprintf(p,n,"%s/%s%s",root,game_name,ext);}
static void state_seal(void *p,size_t n){(void)p;(void)n;}
static u16 *state_thumb_take(void){return NULL;}
static bool state_thumb_save_at(const char *p,int slot,const u16 *px,u32 saved)
{(void)p;(void)slot;(void)px;(void)saved;return false;}
static void state_file_info(const char *p,unsigned *reason,unsigned *saved,unsigned *id)
{
 FILE *f=fopen(p,"rb");*reason=*saved=*id=0;
 if(f){assert(!fseek(f,9,SEEK_SET));*reason=fgetc(f);*saved=time(NULL);*id=fgetc(f);fclose(f);}
}
typedef struct {hist_entry_t e;unsigned id;} save_ref_t;
static time_t saved_at(const char *p){unsigned r,t,id;state_file_info(p,&r,&t,&id);return t;}
static save_ref_t ref_entry(const hist_entry_t *e){return (save_ref_t){.e=*e};}
static bool ref_of(const char *p,hist_kind_t kind,save_ref_t *r)
{r->e.kind=kind;r->e.when=saved_at(p);r->id=1;return r->e.when!=0;}
static void undo_set(int kind,int slot,save_ref_t *r){(void)kind;(void)slot;(void)r;}
static void osd(const char *text){(void)text;}
u64 osGetTime(void){return 0;}
static bool postcard_script;
static void state_thumb_save_file(const char *path,u16 *p)
{
 struct {char magic[4];u16 w,h;u32 saved;} header={{'P','3','T','H'},256,192,history_now()};
 FILE *f=fopen(path,"wb");
 assert(f && fwrite(&header,1,sizeof header,f)==sizeof header);
 assert(fwrite(p,2,256*192,f)==256*192 && !fclose(f));
}
static bool save_take(const char *why,void **data,size_t *n,u16 **thumb,void *unused)
{
 (void)why;(void)unused;*n=retro_serialize_size();*data=malloc(*n);*thumb=NULL;
 if(postcard_script){
  *thumb=malloc(256*192*2);assert(*thumb);
  for(int i=0;i<256*192;i++)(*thumb)[i]=position;
 }
 return *data && retro_serialize(*data,*n);
}
#include "point_ps1.inc"
static int value(const char *path)
{
 FILE *f=fopen(path,"rb");assert(f && !fseek(f,32,SEEK_SET));int c=fgetc(f);fclose(f);return c;
}
static void compare(const char *group)
{
 hist_entry_t list[3*HIST_RING];
 int n=history_list(group,false,list,3*HIST_RING);
 assert(n==3);
 assert(!strcmp(history_ring_tag(list[0].kind),"Before start over"));
 assert(!strcmp(history_ring_tag(list[1].kind),"While playing"));
 assert(!strcmp(history_ring_tag(list[2].kind),"Before load"));
 assert(list[0].kind==HIST_START && value(list[0].path)==4);
 assert(list[1].kind==HIST_TIMER && value(list[1].path)==1);
 assert(list[2].kind==HIST_LOAD && value(list[2].path)==3);
 for(int i=0;i<18;i++)assert(history_add(group,HIST_SAVE,".sav",&i,sizeof i));
 assert(history_add(group,HIST_DELETE,".st0","toss",4));
 assert(history_add(group,HIST_SAVE,".state1","over",4));
 char why[80];hist_entry_t row={.kind=HIST_DELETE,.ext=".state13"};
 history_ring_why(why,sizeof why,&row);assert(!strcmp(why,"Postcard 11 before you tossed it"));
 strcpy(row.ext,".st11");row.kind=HIST_SAVE;history_ring_why(why,sizeof why,&row);
 assert(!strcmp(why,"Postcard 12 before you saved over it"));
 history_session_begin(true,group);
 for(int i=0;i<30;i++){
  assert(history_add(group,HIST_PAUSE,".sta",&i,sizeof i));
  assert(history_add(group,HIST_TIMER,".sta",&i,sizeof i));
 }
 history_session_begin(false,NULL);
 assert(history_list(group,false,list,3*HIST_RING)==2*HIST_RING+4);
 for(int i=0;i<HIST_RING;i++)assert(hist_auto(list[i].kind));
 assert(safe_verify(list[10].path,"over",4) && safe_verify(list[11].path,"toss",4));
 for(int i=12;i<22;i++)assert(!strcmp(list[i].ext,".sav"));
 assert(list[22].kind==HIST_START && list[23].kind==HIST_LOAD);
 printf("%s: before load, timer, start over, separate state and battery limits PASS\n",group);
}
/* Sparse states exercise real archive sizes and pruning without writing game data. */
static void write_sparse(const char *path,long bytes)
{
 FILE *f=fopen(path,"wb");
 assert(f && !ftruncate(fileno(f),bytes) && !fclose(f));
}
static void sized_point(const char *group,hist_kind_t kind,const char *ext,long bytes)
{
 write_sparse("sized-point",bytes);
 assert(history_adopt(group,kind,ext,"sized-point",NULL,0,NULL));
}
static long sized_ring(const char *group,long state_bytes,int autos,int safety,int batteries)
{
 hist_entry_t entries[3*HIST_RING];
 int counts[3]={0},n=history_list(group,false,entries,3*HIST_RING);
 long bytes[3]={0};
 for(int i=0;i<n;i++){
  int cls=!strcmp(entries[i].ext,".sav")?2:hist_auto(entries[i].kind);
  counts[cls]++;
  bytes[cls]+=entries[i].size;
 }
 assert(counts[0]==safety && counts[1]==autos && counts[2]==batteries);
 assert(bytes[0]==safety*state_bytes && bytes[1]==autos*state_bytes && bytes[2]==batteries*131072L);
 return bytes[0]+bytes[1];
}
static void fill_cart_ring(const char *group,long state_bytes)
{
 history_session_begin(true,group);
 for(int i=0;i<30;i++){
  sized_point(group,HIST_PAUSE,".sta",state_bytes);
  sized_point(group,HIST_TIMER,".sta",state_bytes);
 }
 hist_entry_t entries[HIST_RING];
 assert(history_list(group,false,entries,HIST_RING)==HIST_RING);

 for(int i=0;i<15;i++){
  sized_point(group,HIST_LOAD,".sta",state_bytes);
  sized_point(group,HIST_SAVE,".sav",131072);
 }
 sized_point(group,HIST_SAVE,".st0",state_bytes);
 sized_point(group,HIST_DELETE,".st0",state_bytes);
 history_session_begin(false,NULL);
 sized_ring(group,state_bytes,HIST_RING,HIST_RING,HIST_RING);
}
static void upgrade_ps1_ring(const char *group)
{
 const long state_bytes=4600000;
 for(int i=0;i<HIST_RING;i++){
  char legacy[600];
  assert(history_next(group,HIST_EXIT,".sta",1762905540+i,legacy,sizeof legacy));
  write_sparse(legacy,state_bytes);   /* already published by the old version */
 }
 history_session_begin(true,group);
 sized_ring(group,state_bytes,HIST_RING,0,0);
 sized_point(group,HIST_TIMER,".sta",state_bytes);
 sized_ring(group,state_bytes,HIST_RING,0,0);
 hist_entry_t latest;
 assert(history_list(group,false,&latest,1)==1 && latest.kind==HIST_TIMER);
 for(int i=1;i<=5;i++){
  sized_point(group,i%2?HIST_SAVE:HIST_DELETE,".st0",state_bytes);
  sized_ring(group,state_bytes,HIST_RING-i,i,0);
 }
 history_session_begin(false,NULL);
}
static void label_parity(void)
{
 /* Timer, pause, HOME, sleep, quit. The frozen PS1 producer collapses
  * the causes before storing them; cartridges keep their exact stamps. */
 const hist_kind_t ps1[]={HIST_TIMER,HIST_TIMER,HIST_EXIT,HIST_EXIT,HIST_EXIT};
 const hist_kind_t cart[]={HIST_TIMER,HIST_PAUSE,HIST_HOME,HIST_SLEEP,HIST_EXIT};
 for(int i=0;i<5;i++){
  hist_entry_t ps={.kind=ps1[i],.ext=".sta"},gb={.kind=cart[i],.ext=".state10"};
  char ps_why[80],gb_why[80];
  const char *tag=i<2?"While playing":"On quit";
  assert(!strcmp(history_ring_tag(ps.kind),tag) && !strcmp(history_ring_tag(gb.kind),tag));
  history_ring_why(ps_why,sizeof ps_why,&ps);
  history_ring_why(gb_why,sizeof gb_why,&gb);
  assert(!strcmp(ps_why,gb_why));
  assert(!strcmp(ps_why,i<2?"Auto-saved while you played":"Taken when you left the game"));
 }
}
#include "point_cuts.inc"
#include "restore_cuts.inc"
#include "numbered_cuts.inc"
int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]));
 label_parity();
 numbered_sweep();
 restore_sweep();
 sweep();
 history_set_root("history");
 unsigned char state[sizeof(bb_state_header)+144];
 position=1;state_reason=STATE_WHY_TIMER;
 assert(retro_serialize(state,sizeof state) && write_file("./ps1-parity.sta",state,sizeof state,true));
 state_reason=STATE_WHY_MANUAL;position=3;save_ref_t r;
 assert(safety_copy(HIST_LOAD,NULL,&r));
 position=4;assert(state_save_auto_later());bb_save_settle();assert(!bb_final_failed());
 assert(continue_declined());compare(game_name);
 const char *ids[]={"gba","gb","nes"};
 for(unsigned i=0;i<3;i++){
  assert(!mkdir(ids[i],0700) && !chdir(ids[i]));
  bb_system_t sys=test_system;sys.id=ids[i];
  bb_save_ops cart=ops;cart.state_magic=i?"BBSTATE1":"BBGBAST1";sys.save=&cart;
  config.system=&sys;config.key="parity";history_set_root("history");
  begin();assert(bb_save_runnable());
  position=2;assert(bb_save_state(1,true));
  position=1;assert(!bb_save_timer_tick(0,false));assert(bb_save_flush());
  assert(bb_save_timer_tick(300000,false));bb_save_settle();
  bool undo=false;position=3;assert(bb_save_state_expected(1,false,NULL,NULL,&undo) && undo && position==2);
  position=4;assert(bb_save_pause_take());bb_save_pause_put();
  assert(bb_save_state_end(BB_SLOT_CONTINUE,true) && bb_save_end(false));bb_save_settle();
  begin();assert(bb_save_continue_aside());assert(bb_save_end(false));bb_save_settle();
  char group[64];snprintf(group,sizeof group,"%s-parity",ids[i]);compare(group);
  snprintf(group,sizeof group,"%s-sized",ids[i]);
  fill_cart_ring(group,i==0?400000:i==1?150000:100000);
  assert(!chdir(".."));
 }
 history_session_begin(true,"oversized");
 sized_point("oversized",HIST_TIMER,".sta",1);
 sized_point("oversized",HIST_EXIT,".sta",49L<<20);
 hist_entry_t oversized[HIST_RING];
 assert(history_list("oversized",false,oversized,HIST_RING)==1 && oversized[0].size==(49L<<20));
 history_session_begin(false,NULL);
 const char *const ps1_groups[]={"ps1-sized-a","ps1-sized-b","ps1-sized-c","ps1-sized-d"};
 for(int i=0;i<4;i++)upgrade_ps1_ring(ps1_groups[i]);
 long ps1_bytes=0;
 for(int i=0;i<4;i++)ps1_bytes+=sized_ring(ps1_groups[i],4600000,5,5,0);
 assert(ps1_bytes==4L*HIST_RING*4600000);
 for(int i=6;i<=8;i++){
  sized_point(ps1_groups[0],HIST_SAVE,".st0",4600000);
  sized_ring(ps1_groups[0],4600000,HIST_RING-i,i,0);
 }
 sized_point(ps1_groups[0],HIST_DELETE,".st0",4600000);
 sized_ring(ps1_groups[0],4600000,2,8,0);
 sized_point(ps1_groups[0],HIST_TIMER,".sta",4600000);
 sized_ring(ps1_groups[0],4600000,2,8,0);
 puts("Sized retention: all four systems and four PlayStation games PASS");
 return 0;
}
