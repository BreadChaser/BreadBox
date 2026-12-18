/* Exercise each runner with zero numbered postcards. The cartridge callbacks
 * come from check.c, the sealed point here is the deterministic PCSX model. */
#include "backup_restore.h"
#include "restore_internal.h"
#include "bb_point_reader.h"
#include "battery_seal.h"
#include "question_text.h"
enum { CARD_BYTES=128*1024 };
static unsigned char card_ram[CARD_BYTES],old_data[CARD_BYTES],new_data[CARD_BYTES];
char Mcd1Data[CARD_BYTES],Mcd2Data[CARD_BYTES];
static int resets,questions,alerts;
static bool accept,card_question;
void *retro_get_memory_data(unsigned id){(void)id;return card_ram;}
size_t retro_get_memory_size(unsigned id){(void)id;return CARD_BYTES;}
void __real_LoadMcd(int i,char *p){(void)i;(void)p;}
void emu_osd_alert(const char *s){assert(s && *s);alerts++;}
void emu_osd(const char *s){emu_osd_alert(s);}
void bb_pause_reset(void){assert(!memcmp(ram,new_data,128));resets++;bb_save_pause_over();}
safe_format_t emu_prepare_state_load(void){autosave_wait();return emu_state_format();}
#if BB_PS1_FOLDERS
int ps1_progress_card_route(char *out,size_t cap,const char *p){(void)out;(void)cap;(void)p;return 0;}
const char *ps1_progress_active_backup_group(void){return NULL;}
const char *ps1_progress_card_backup_group(const char *p){(void)p;return NULL;}
void ps1_progress_clear(void){}
#endif
int ui_confirm_pick_n(const char *title,const char *body,const char *const *answers,int n,int lit)
{
 assert(!strcmp(title,card_question?"Put this memory card back?":Q_PUT_BACK_TITLE) && n==2 && lit==0);
 assert(!strcmp(answers[0],"Cancel") && !strcmp(answers[1],card_question?"Put it back":"Put back"));
 assert(strstr(body,card_question?"Card 1 - First of the day":Q_EARLIER));
 assert(strstr(body,"just now") && strstr(body,card_question?"are kept in the backups":Q_PUT_BACK_HOLD_BODY));
 questions++;
 return accept;
}
bb_overlay_status bb_menu_overlay_call(const char *name,uint32_t tag,const bb_overlay_imports *io,void *job,unsigned *result)
{
 assert(!strcmp(name,"restore") && tag==RESTORE_TAG);
 *result=restore_entry(io,job);
 return BB_OVERLAY_OK;
}
static bool model_probe(hist_entry_t *e,bool previous,bool verify)
{
 (void)verify;
 safe_format_t fmt=emu_state_format();
 if(previous){e->when=123;e->kind=HIST_EXIT;}
 return safe_check_state_copy(e->path,&fmt)==SAFE_LOADED;
}
static const char *const groups[]={"gba-zero","gb-zero","nes-zero","ps1-parity"};
#if BB_PROGRESS_PATHS
#define CART_SAVE "./Saves/test.sav"
#else
#define CART_SAVE "battery.sav"
#endif
static void start_again(unsigned system)
{
 if(system==3){
  cards_begin("ps1-parity.srm");
  assert(!memcmp(card_ram,new_data,CARD_BYTES));
 }else{
  const char *ids[]={"gba","gb","nes"};
  bb_system_t sys=test_system;bb_save_ops cart=ops;
  cart.state_magic=system?"BBSTATE1":"BBGBAST1";
  sys.id=ids[system];sys.save=&cart;config.system=&sys;config.key="zero";
  config.battery_path=CART_SAVE;
  begin();assert(bb_save_runnable() && !memcmp(ram,new_data,128));
 }
 _exit(0);
}

static void restore_trial(unsigned system,bool game,unsigned cut,unsigned mode)
{
 bool ps=system==3;
 const char *group=groups[system];
 hist_entry_t e={0};
 backup_request req={.group=group,.current="ps1-parity.sta",.probe=model_probe,.ps1=true,.choice=&e};
 history_set_root("history");
 position=11;
 bb_system_t sys=test_system;bb_save_ops cart=ops;
 if(ps && game){
  assert(state_save_auto_later());bb_save_settle();
  position=12;assert(state_save_auto_later());bb_save_settle();
  safe_format_t fmt={.size=CARD_BYTES};
  assert(safe_write("ps1-parity.srm",&fmt,old_data,true));
  cards_begin("ps1-parity.srm");
  assert(history_add(group,HIST_CARD_DAY,".srm",new_data,CARD_BYTES));
  assert(history_list(group,true,&e,1)==1);
  card_question=true;
 }else if(ps){
  assert(state_save_auto_later());bb_save_settle();
  position=12;assert(state_save_auto_later());bb_save_settle();
  assert(history_older(group,req.current,&e,1,model_probe)==1);
 }else{
  const char *ids[]={"gba","gb","nes"};
  cart.state_magic=system?"BBSTATE1":"BBGBAST1";
  sys.id=ids[system];sys.save=&cart;config.system=&sys;config.key="zero";config.notice=emu_osd_alert;
  config.battery_path=CART_SAVE;
  assert(!mkdir("Saves",0700));
  begin();assert(bb_save_runnable());memcpy(ram,old_data,128);
  assert(bb_save_checkpoint(true));position=12;
  assert(bb_save_pause_take());bb_save_pause_put();bb_save_settle();
  if(game){
   /* A failed pause capture must not block a battery restore. */
   lose_ram=true;assert(!bb_save_pause_take());lose_ram=false;
   assert(bb_save_pause_outcome()==BB_PAUSE_POINT_FAILED);
   assert(history_add(group,HIST_SAVE,".sav",new_data,128));
   assert(history_game_saves(group,".sav",&e,1)==1);
  }else{
   strcpy(e.path,"game.state10.bak");
   bb_point_stamp s=history_backup_stamp(e.path,bb_point_time);
   e.when=s.saved;e.kind=point_cause(s);
  }
 }
 hist_entry_t wrong=e;wrong.when--;
 if(ps)ps1_backup_context(&req);
 assert(!(ps?ps1_restore_backup(game,&wrong):bb_save_restore_backup(game,&wrong)));
 assert(alerts==1 && !questions && !resets);
 if(ps && !game && !mode){
  hist_entry_t active={.when=123};
  strcpy(active.path,req.current);
  ps1_backup_context(&req);
  assert(ps1_restore_backup(false,&active));
  /* Loading Continue itself cannot fall back to keeping the same point. */
  assert(!before_load(active.path,-99,NULL) && alerts==2);
  alerts--;
 }
 if(game){
  if(ps)ps1_backup_context(&req);
  assert(!(ps?ps1_restore_backup(true,&e):bb_save_restore_backup(true,&e)));
  assert(questions==1 && !resets && alerts==1);
  assert(!memcmp(ps?card_ram:ram,old_data,ps?CARD_BYTES:128));
 }
 assert(position==12);
 accept=true;
 if(!cut){
  if(mode==1)fail_archive=true;
  else if(game)fail_destination=ps?"ps1-parity.srm":CART_SAVE;
  else fail_keep=true;
  if(ps)ps1_backup_context(&req);
  bool ok=ps?ps1_restore_backup(game,&e):bb_save_restore_backup(game,&e);
  if(ps && !game){assert(ok);ok=before_load(e.path,-99,NULL);}
  if(ps && game && !mode)assert(ok && cards_put_back(&e)==CARD_RESTORE_WRITE_FAILED);
  else assert(!ok);
  assert(!fail_archive && !fail_destination && !fail_keep && alerts==2 && !resets);
  assert(position==12);
  if(game){
   assert(!memcmp(ps?card_ram:ram,old_data,ps?CARD_BYTES:128));
   assert(safe_verify(ps?"ps1-parity.srm":CART_SAVE,old_data,ps?CARD_BYTES:128));
  }
  _exit(0);
 }
 cut_at=cut;all_calls=true;
 if(ps){
  ps1_backup_context(&req);
  assert(ps1_restore_backup(game,&e));
  if(game){
   char fresh[PATH_LEN];save_ref_t now;
   assert(safety_take(HIST_RESET,NULL,&now,fresh,true));
   assert(cards_put_back(&e)==CARD_RESTORE_DONE);
   history_added_sparing(game_name,fresh,NULL);
   assert(!memcmp(card_ram,new_data,CARD_BYTES));
  }else{
   save_ref_t kept,target=ref_entry(&e);
   /* The production hook must pass ordinary and launch postcards,
    * Continue and unrelated undo through without consuming this pick. */
   assert(before_load(e.path,1,&e) && before_load(e.path,1,NULL));
   assert(before_load(e.path,STATE_AUTO,NULL) && before_load("undo.sta",-99,NULL));
   clip_replay_session=mode==2;
   assert(safety_copy(HIST_RESTORE,&target,&kept)==!clip_replay_session);
   assert(before_load(e.path,-99,NULL));
   assert(before_load(e.path,-99,NULL)); /* consumed, no second copy */
   assert(value(e.path)==11);
  }
 }else{
  assert(bb_save_restore_backup(game,&e));
  assert(resets==game && position==(game?12:11) && rtc[0]==10);
  assert(!memcmp(ram,game?new_data:old_data,128));
  assert(bb_save_flush());
 }
 if(ps && !game && !mode){
  for(int i=2;i<=4;i++){
   hist_entry_t list[HIST_RING];
   ps1_backup_context(&req);
   assert(ps1_restore_backup(false,&e));
   save_ref_t kept,target=ref_entry(&e);
   clip_replay_session=i==4;
   assert(safety_copy(HIST_RESTORE,&target,&kept)==!clip_replay_session);
   assert(before_load(e.path,-99,NULL));
   assert(history_list(group,false,list,HIST_RING)==i);
  }
 }
 assert(questions==2*game && alerts==1);
 _exit(0);
}

static void verify_restore(unsigned system,bool game,bool done,unsigned mode)
{
 bool ps=system==3;
 const char *group=groups[system];
 hist_entry_t list[HIST_RING];
 int n=history_list(group,game,list,HIST_RING);
 if(game){
  const char *path=ps?"ps1-parity.srm":CART_SAVE;
  size_t bytes=ps?CARD_BYTES:128;
  safe_format_t fmt={.size=bytes};
  void *data=safe_load(path,&fmt,0,NULL);
  assert(data);
#if BB_PROGRESS_PATHS
  if(!ps)assert(battery_seal_matches(path,data,bytes));
#endif
  bool changed=!memcmp(data,new_data,bytes);
  assert(changed || !memcmp(data,old_data,bytes));
  if(done)assert(changed);
  if(changed){
   /* Restart sees the newly committed save, with no current, backup or
    * staged point capable of loading the former in-game directory. */
   const char *base=ps?"ps1-parity.sta":"game.state10";
   unsigned present;
   assert(safe_candidates(base,&present)==SAFE_NAME_ABSENT);
   hist_entry_t states[HIST_RING];
   int count=history_list(group,false,states,HIST_RING);
   bool now=false,before=false;
   for(int i=0;i<count;i++){
    if(!strcmp(states[i].ext,".sav"))continue;
    assert(states[i].kind!=HIST_START);
    if(states[i].kind==HIST_RESTORE){
     assert(!strcmp(history_ring_tag(states[i].kind),"Before restore"));
     now|=value(states[i].path)==12;
    }
    before|=hist_auto(states[i].kind) && value(states[i].path)==11;
   }
   assert(now && before && !history_archive_pending(group));
   for(unsigned step=done?1:0;;step++){
    assert(step<256);
    pid_t pid=fork();assert(pid>=0);
    if(!pid){cut_at=step;all_calls=true;start_again(system);}
    int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status));
    if(!WEXITSTATUS(status)){
     if(done)printf("Restore %s start: %u cuts PASS\n",group,step-1);
     break;
    }
    assert(WEXITSTATUS(status)==77 && safe_candidates(base,&present)==SAFE_NAME_ABSENT);
    assert(safe_verify(path,new_data,bytes));
   }
  }
  bool pin=false;
  for(int i=0;i<n;i++)if(list[i].kind==HIST_CARD_PIN){
   assert(safe_verify(list[i].path,old_data,bytes));pin=true;
  }
  assert(!changed || pin);
  safe_release(data);
 }else{
  const char *current=ps?"ps1-parity.sta":"game.state10";
  assert(value(current)==12 && value(ps?"ps1-parity.sta.bak":"game.state10.bak")==11);
  unsigned char buf[sizeof(bb_state_header)+144];
  assert(safe_read_exact(current,buf,sizeof buf)==SAFE_NAME_PRESENT);
  if(done)assert(n==(ps && !mode?4:1));
  bool exact=false;
  for(int i=0;i<n;i++){
   assert(list[i].kind==HIST_RESTORE);
   if(safe_verify(list[i].path,buf,sizeof buf))exact=true;
   else{
    /* The frozen runner can also serialize the live core with the manual reason. */
    assert(ps);
    buf[9]=STATE_WHY_MANUAL;
    assert(safe_verify(list[i].path,buf,sizeof buf));
    buf[9]=STATE_WHY_EXIT;
   }
  }
  if(done)assert(exact);
 }
}

static void restore_sweep(void)
{
 memset(old_data,0x32,sizeof old_data);memset(new_data,0x73,sizeof new_data);
 for(unsigned system=0;system<4;system++){
  if(system==3){
   for(int i=0;i<2;i++){
    unsigned char *p=i?new_data:old_data;
    memset(p,0,2048);p[0]='M';p[1]='C';p[127]='M'^'C';
   }
  }
  for(int game=0;game<2;game++)for(unsigned mode=0;mode<3;mode++){
   if((mode==1 && !game) || (mode==2 && (game || system!=3)))continue;
   for(unsigned cut=mode==2;;cut++){
   assert(cut<512);
   char dir[64];snprintf(dir,sizeof dir,"restore-%u-%d-%u-%u",system,game,mode,cut);
   assert(!mkdir(dir,0700) && !chdir(dir));
   pid_t pid=fork();assert(pid>=0);
   if(!pid)restore_trial(system,game,cut,mode);
   int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status));
   int code=WEXITSTATUS(status);assert(!code || code==77);
   history_set_root("history");
   verify_restore(system,game,cut && !code,mode);
   assert(!chdir(".."));
   if(mode==1)break;
   if(cut && !code){printf("Restore %s %s: %u cuts PASS\n",groups[system],game?"game":mode?"fallback":"state",cut-1);break;}
   }
  }
 }
}
