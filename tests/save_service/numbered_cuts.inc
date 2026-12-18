#include "postcard_files.h"
#include "history_thumb.h"

static uint32_t postcard_buffer[BB_THUMB_BYTES/4];
static uint16_t displayed[256*192];
static bool take_postcard(uint16_t *pixels,unsigned *w,unsigned *h)
{
 *w=*h=8;
 for(int i=0;i<64;i++)pixels[i]=position;
 return true;
}

static void check_script(unsigned system)
{
 hist_entry_t rows[HIST_RING];
 bool ps=system==3;
 int n=history_list(groups[system],false,rows,HIST_RING);
 assert(n==3);
 const hist_kind_t kinds[]={HIST_DELETE,HIST_LOAD,HIST_SAVE};
 const char *labels[]={"Before toss","Before load","Before save"};
 const unsigned values[]={12,13,11};
 for(int i=0;i<n;i++){
  hist_entry_t *e=rows+i;
  assert(e->kind==kinds[i] && !strcmp(history_ring_tag(e->kind),labels[i]));
  assert(!strcmp(e->ext,i==1?(ps?".sta":".state10"):(ps?".st0":".state0")));
  assert(value(e->path)==(int)values[i]);
  assert(e->thumb && (ps?ps1_history_picture:history_picture)(e,displayed) && displayed[96*256+128]==values[i]);
  char why[96];history_ring_why(why,sizeof why,e);
  if(i!=1)assert(strstr(why,"Postcard 1 "));
 }
}

/* Same three actions as the cartridge runner, with the PlayStation archive
 * service and the frozen safety writer from point_ps1.inc. */
static void reference_script(void)
{
 history_fake_now=1797000100;
 postcard_script=true;
 safe_format_t fmt=emu_state_format();
 const char *path="game.st0";
 for(position=11;position<=12;position++){
  if(position==12)assert(postcard_archive_expected(path,&fmt,game_name,".st0",HIST_SAVE,NULL,false,NULL).result==POSTCARD_KEPT);
  unsigned char data[sizeof(bb_state_header)+144];
  assert(retro_serialize(data,sizeof data) && safe_write(path,&fmt,data,true));
  for(unsigned i=0;i<256*192;i++)displayed[i]=position;
  state_thumb_save_file("game.st0.thm",displayed);
 }
 save_ref_t copy;
 assert(safety_copy(HIST_LOAD,NULL,&copy));
 assert(postcard_archive_expected(path,&fmt,game_name,".st0",HIST_DELETE,NULL,true,NULL).result==POSTCARD_KEPT);
 check_script(3);
 _exit(0);
}

static void numbered_trial(unsigned system,unsigned cut,bool queued)
{
 history_set_root("history");
 if(system==3)reference_script();
 const char *ids[]={"gba","gb","nes"};
 bb_system_t sys=test_system;bb_save_ops cart=ops;
 cart.state_magic=system?"BBSTATE1":"BBGBAST1";
 sys.id=ids[system];sys.save=&cart;config.system=&sys;config.key="zero";
 config.picture=take_postcard;config.picture_buffer=postcard_buffer;
 begin();assert(bb_save_runnable());
 position=11;assert(bb_save_state(0,true));
 bb_slot_info shown;
 assert(bb_save_slot_info(0,&shown,NULL) && shown.used);
 position=12;
 if(!cut){FILE *f=fopen("blocked","wb");assert(f && !fclose(f));history_set_root("blocked");}
 cut_at=cut;all_calls=true;
 bool stale=false;
 if(queued){
  bb_numbered_save save;
  assert(bb_save_numbered_start_expected(&save,0,NULL,&shown.token,&stale));
  bb_save_settle();assert(bb_later_done(&save.task) && save.saved);
 }else assert(bb_save_state_expected(0,true,&shown.token,&stale,NULL));
 assert(!stale && value("game.state0")==12);
 if(!cut){assert(value("game.state0.bak")==11);_exit(0);}
 assert(bb_save_slot_info(0,&shown,NULL) && shown.used);
 position=13;bool undo=false;
 assert(bb_save_state_expected(0,false,&shown.token,&stale,&undo) && undo && position==12);
 cut_at=0;all_calls=false;
 if(queued){
  bb_numbered_delete del;
  assert(bb_save_delete_start_expected(&del,0,&shown.token,&stale));
  bb_save_settle();assert(bb_later_done(&del.task) && del.deleted);
 }else assert(bb_save_delete_expected(0,&shown.token,&stale));
 check_script(system);
 /* The overwritten state is an actual Backups target with no postcard left. */
 hist_entry_t rows[3];
 assert(history_list(groups[system],false,rows,3)==3);
 position=14;assert(bb_save_checkpoint(true));
 /* A stale Continue must not stand in for the unsaved live game. */
 position=15;lose_ram=true;
 assert(!bb_save_pause_take());lose_ram=false;
 assert(bb_save_pause_outcome()==BB_PAUSE_POINT_FAILED);
 assert(!bb_save_restore_backup(false,rows+2) && position==15);
 assert(value("game.state10")==14);check_script(system);
 assert(bb_save_pause_take());
 assert(bb_save_restore_backup(false,rows+2) && position==11);
 _exit(0);
}

static int checked_postcard(const char *path)
{
 unsigned char bytes[sizeof(bb_state_header)+144];bb_state_header h;
 assert(safe_read_exact(path,bytes,sizeof bytes)==SAFE_NAME_PRESENT);
 memcpy(&h,bytes,sizeof h);
 assert(h.bytes==144 && h.crc==crc32(0,bytes+sizeof h,h.bytes));
 return bytes[sizeof h];
}

static void numbered_sweep(void)
{
 for(unsigned system=0;system<4;system++)for(int queued=0;queued<=(system!=3);queued++){
  for(unsigned cut=0;;cut++){
   assert(cut<256);
   char dir[64];snprintf(dir,sizeof dir,"numbered-%u-%d-%u",system,queued,cut);
   assert(!mkdir(dir,0700) && !chdir(dir));
   pid_t pid=fork();assert(pid>=0);
   if(!pid)numbered_trial(system,cut,queued);
   int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status));
   int code=WEXITSTATUS(status);assert(!code || code==77);
   if(code){
    history_set_root("history");
    hist_entry_t rows[HIST_RING];
    int n=history_list(groups[system],false,rows,HIST_RING);
    const char *where=!access("game.state0.bak",F_OK)?"game.state0.bak":"game.state0";
    for(int i=0;i<n;i++){
     if(rows[i].kind==HIST_SAVE)where=rows[i].path;
     if(rows[i].kind==HIST_LOAD)assert(checked_postcard(rows[i].path)==13);
    }
    assert(checked_postcard(where)==11);
    if(!access("game.state0",F_OK)){
     int v=checked_postcard("game.state0");
     assert(v==11 || v==12);
    }
   }
   assert(!chdir(".."));
   if(system==3 || (cut && !code)){
    printf("Numbered %s %s: %u cuts PASS\n",groups[system],queued?"queued":"sync",cut?cut-1:0);
    break;
   }
  }
 }
}
