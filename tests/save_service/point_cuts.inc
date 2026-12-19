/* Lose the process after each SD mutation, with no ordinary error return
 * or teardown. The parent has no running service or inherited worker. */
#include <sys/wait.h>
#include <errno.h>
static unsigned cut_at,mutations;
static bool all_calls;
static void changed(void)
{
 if(cut_at && ++mutations==cut_at)_exit(77);
}
FILE *__real_fopen(const char *,const char *);
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
int __real_fclose(FILE *);
int __real_rename(const char *,const char *);
int __real_remove(const char *);
int __real_mkdir(const char *,mode_t);
static FILE *output;
FILE *__wrap_fopen(const char *path,const char *mode)
{
 FILE *f=__real_fopen(path,mode);
 if(all_calls)changed();
 else if(cut_at && f && mode[0]=='w'){output=f;changed();}
 return f;
}
size_t __wrap_fwrite(const void *p,size_t z,size_t n,FILE *f)
{
 size_t wrote=__real_fwrite(p,z,n,f);
 if(all_calls || (wrote && f==output))changed();
 return wrote;
}
int __wrap_fclose(FILE *f)
{
 bool writing=output==f;
 int result=__real_fclose(f);
 if(all_calls || writing){output=NULL;changed();}
 return result;
}
static const char *fail_destination;
static bool fail_keep,fail_archive;
int __wrap_rename(const char *a,const char *b)
{
 if(fail_archive && (strstr(a,".state10.bak") || strstr(a,".sta.bak"))){fail_archive=false;errno=EIO;return -1;}
 if((fail_destination && !strcmp(b,fail_destination)) || (fail_keep && strstr(a,"/.keep"))){
  fail_destination=NULL;fail_keep=false;errno=EIO;return -1;
 }
 int r=__real_rename(a,b);
 if(all_calls || !r)changed();
 return r;
}
int __wrap_remove(const char *a){int r=__real_remove(a);if(all_calls || !r)changed();return r;}
int __wrap_mkdir(const char *a,mode_t mode){int r=__real_mkdir(a,mode);if(all_calls || !r)changed();return r;}

static int pick_previous(const hist_entry_t *p,int n,hist_preview picture){assert(picture && n==1 && value(p->path)==11);return 0;}
static void trial(unsigned mode,unsigned cut)
{
 bool ps1=mode&1;
 history_set_root("history");
 if(mode==6 || mode==7){
  config.system=&test_system;config.key="test-unique";
  begin();memset(ram,0x6b,128);assert(bb_save_end(false));bb_save_settle();
  cut_at=cut;
  begin();memset(ram,mode==6?0:255,128);assert(bb_save_flush());
  _exit(0);
 }
 if(ps1){
  for(position=11;position<=12;position++){assert(state_save_auto_later());bb_save_settle();assert(!bb_final_failed());}
 }else{
  config.system=&test_system;config.key="test-unique";
  begin();position=11;assert(bb_save_checkpoint(true));position=12;assert(bb_save_checkpoint(true));
  assert(bb_save_end(false));bb_save_settle();begin();
 }
 position=13;
 if(mode>=8){
  FILE *block=fopen("blocked","wb");assert(block && !fclose(block));history_set_root("blocked");
 }
 if(mode==0){assert(bb_save_runnable());assert(!bb_save_timer_tick(0,true));assert(bb_save_flush());}
 if(mode==2)bb_save_continue_hold(true);
 cut_at=cut;
 switch(mode){
 case 0:assert(bb_save_timer_tick(300000,false));bb_save_settle();assert(!bb_save_final_failed());break;
 case 8:assert(bb_save_checkpoint(true));break;
 case 9:case 1:assert(state_save_auto_later());bb_save_settle();assert(!bb_save_final_failed());break;
 case 2:assert(bb_save_older(pick_previous) && position==11);break;
 case 3:assert(history_keep_current(game_name,"ps1-parity.sta",".sta",time(NULL),NULL,HIST_RESTORE));break;
 case 4:assert(bb_save_continue_aside());break;
 case 5:assert(continue_declined());break;
 }
 _exit(0);
}
static int verified_value(const char *path,bool ps1)
{
 unsigned char buf[sizeof(bb_state_header)+144];
 FILE *f=fopen(path,"rb");if(!f)return -1;
 assert(fread(buf,1,sizeof buf,f)==sizeof buf && fgetc(f)==EOF && !fclose(f));
 bb_state_header h;memcpy(&h,buf,sizeof h);
 if(ps1){assert(valid(buf));for(size_t i=11;i<sizeof buf;i++)assert(buf[i]==buf[32]);}
 else{
  assert(bb_state_header_layout_ok(&h,sizeof buf,"BBGBAST1",1));
  assert(h.crc==crc32(0,buf+sizeof h,144));
  assert(h.identity==123 && h.content_bytes==512);
 }
 return buf[32];
}
static void check_erase(unsigned mode,bool finished)
{
 unsigned char original[128],blank[128];
 memset(original,0x6b,sizeof original);memset(blank,mode==6?0:255,sizeof blank);
 bool prior=safe_verify("battery.sav",original,sizeof original);
 bool erased=safe_verify("battery.sav",blank,sizeof blank);
 assert(prior || erased || (access("battery.sav",F_OK) && safe_verify("battery.sav.bak",original,sizeof original)));
 hist_entry_t entries[4];
 int n=history_game_saves("test-test-unique",".sav",entries,4);
 bool pin=false,session=false,day=false;
 for(int i=0;i<n;i++){
  assert(safe_verify(entries[i].path,original,sizeof original));
  pin|=entries[i].kind==HIST_CARD_PIN;
  session|=entries[i].kind==HIST_CARD_SESSION;
  day|=entries[i].kind==HIST_CARD_DAY;
 }
 if(!prior)assert(pin && session && day);
 if(finished)assert(erased && n==4);
}
static void sweep(void)
{
 for(unsigned mode=0;mode<10;mode++){
  for(unsigned cut=1;;cut++){
   assert(cut<128);
   char dir[64];snprintf(dir,sizeof dir,"cut-%u-%u",mode,cut);
   assert(!mkdir(dir,0700) && !chdir(dir));
   pid_t pid=fork();assert(pid>=0);
   if(pid==0)trial(mode,cut);
   int status;assert(waitpid(pid,&status,0)==pid && WIFEXITED(status));
   int code=WEXITSTATUS(status);assert(!code || code==77);
   bool ps1=mode&1;
   const char *group=ps1?game_name:"test-test-unique";
   history_set_root("history");
   if(mode==6 || mode==7){
    check_erase(mode,!code);assert(!chdir(".."));
    if(!code){printf("Battery power cuts: mode %u, %u mutations PASS\n",mode,cut-1);break;}
    continue;
   }
   int current=verified_value(ps1?"ps1-parity.sta":"game.state10",ps1);
   int backup=verified_value(ps1?"ps1-parity.sta.bak":"game.state10.bak",ps1);
   if(mode>=8){
    const char *path=ps1?"ps1-parity.sta":"game.state10";
    safe_format_t fmt=ps1?emu_state_format():(safe_format_t){.size=retro_serialize_size()};
    safe_info_t info;unsigned char *p=safe_load(path,&fmt,0,&info);
    assert(backup==11 && p && p[32]==(current<0?13:current) && (p[32]==12 || p[32]==13));
    if(!code)assert(current==13);
    if(current<0){
     assert(info.from==SAFE_TEMP);
     assert(safe_write(path,&fmt,p,true));
     assert(verified_value(path,ps1)==13 && access(ps1?"ps1-parity.sta.tmp":"game.state10.tmp",F_OK));
    }
    safe_release(p);assert(!chdir(".."));
    if(!code){printf("Continue power cuts: mode %u, %u mutations PASS\n",mode,cut-1);break;}
    continue;
   }
   bool older=backup==11,newer=current==12 || backup==12;
   hist_entry_t entries[HIST_RING];int n=history_list(group,false,entries,HIST_RING);
   for(int i=0;i<n;i++){
    int v=verified_value(entries[i].path,ps1);
    older|=v==11;newer|=v==12;
   }
   assert(older && newer);
   if(mode<4)assert(current==12 || current==13 || (current<0 && backup==12));
   if(mode==2 || mode==3)assert(current==12 && backup==11);
   assert(!chdir(".."));
   if(!code){printf("Continue power cuts: mode %u, %u mutations PASS\n",mode,cut-1);break;}
  }
 }
}
