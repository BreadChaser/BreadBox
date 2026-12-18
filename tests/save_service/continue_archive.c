/* Confirm Start over through the real save service and filesystem history. */
#define main save_service_main
#include "check.c"
#undef main

#include <errno.h>
#include <sys/wait.h>
#include "retro_ctr.h"

bool bb_pause_active(void){return false;}

enum { OVER_BUDGET, THIRD_FULL, FIRST_CUT, SOLE_CUT, VERIFY_FAIL, LOST_RECORD, TORN_RECORD, GONE_DESTINATION };
static int fault;
static bool cut_thumbnail;
static unsigned moves;
static const char *const paths[] = {"game.state10.bak", "game.state10.tmp", "game.state10"};
static const char group[] = "test-test-unique";
static const char record[] = "history/test-test-unique/.start-over";

static char unreadable[320];

int __real_stat(const char *, struct stat *);
int __wrap_stat(const char *path, struct stat *st)
{
 if(unreadable[0] && !strcmp(path,unreadable)){
  unreadable[0] = 0;
  errno = EIO;
  return -1;
 }
 return __real_stat(path,st);
}

int __real_rename(const char *, const char *);
int __wrap_rename(const char *from,const char *to)
{
 bool archiving = !strncmp(to, "history/", 8) && !strncmp(from, "game.state10", 12) && !strstr(from,".thm");
 if(archiving && ++moves == 3 && fault == THIRD_FULL){errno = ENOSPC;return -1;}
 int result = __real_rename(from, to);
 if(!result && cut_thumbnail && !strcmp(from,"game.state10.thm"))_exit(77);
 if(!result && archiving && moves == 1){
  if(fault == FIRST_CUT || fault == SOLE_CUT || fault >= LOST_RECORD)_exit(77);
  if(fault == VERIFY_FAIL)snprintf(unreadable,sizeof(unreadable),"%s",to);
 }
 return result;
}

static void put_copy(int copy)
{
 FILE *file = fopen(paths[copy], "wb");
 assert(file && fputc('a' + copy,file) == 'a' + copy && fputc('A' + copy,file) == 'A' + copy && !fclose(file));
}

static bool has_copy(const char *path,int copy)
{
 FILE *file = fopen(path, "rb");
 if(!file)return false;
 bool ok = fgetc(file) == 'a' + copy && fgetc(file) == 'A' + copy && fgetc(file) == EOF;
 assert(!fclose(file));
 return ok;
}

static void prepare(int scenario)
{
 fault = scenario;
 moves = 0;
 history_set_root("history");
 if(scenario != SOLE_CUT && scenario != LOST_RECORD)put_copy(0);
 put_copy(2);
 if(scenario == THIRD_FULL || scenario == FIRST_CUT || scenario == VERIFY_FAIL || scenario >= TORN_RECORD)put_copy(1);
}

static void copies_survive(int scenario, int expected)
{
 hist_entry_t archived[3];
 int count = history_list(group, false, archived, 3);
 assert(count == expected);
 for(int copy = 0; copy < 3; copy++){
  if((copy == 1 && scenario == OVER_BUDGET) || (copy != 2 && (scenario == SOLE_CUT || scenario == LOST_RECORD)))continue;
  unsigned seen = has_copy(paths[copy],copy);
  for(int i = 0; i < count; i++)seen += has_copy(archived[i].path,copy);
  assert(seen == (scenario != GONE_DESTINATION || copy != 0));
 }
}

static void protected_begin(void)
{
 static bb_save_ops protected;
 static bb_system_t adapter;
 protected = bb_retro_ctr_save_ops;
 assert(protected.protect_continue);
 protected.state_size = size;
 protected.state_save = save;
 protected.state_load = load;
 adapter = test_system;
 adapter.save = &protected;
 bb_save_config launch = config;
 launch.system = &adapter;
 char error[256];
 assert(bb_save_begin(&launch,error,sizeof(error)));
}

static void cut_first_move(void)
{
 pid_t child = fork();
 assert(child >= 0);
 if(!child){protected_begin();(void)bb_save_continue_aside();_exit(0);}
 int code;
 assert(waitpid(child,&code,0) == child && WIFEXITED(code) && WEXITSTATUS(code) == 77);
}

static void damage_record(int scenario)
{
 if(scenario == LOST_RECORD)assert(!unlink(record));
 if(scenario == TORN_RECORD){
  FILE *f=fopen(record,"r+b");assert(f && !fseek(f,-1,SEEK_END));
  int byte=fgetc(f);assert(byte!=EOF && !fseek(f,-1,SEEK_END) && fputc(byte^1,f)!=EOF && !fclose(f));
 }
 if(scenario == GONE_DESTINATION){hist_entry_t moved;assert(history_list(group,false,&moved,1)==1 && !unlink(moved.path));}
}

static void pending_point_has_its_own_retention(const char *dir, const char *payload, size_t size)
{
 assert(!mkdir(dir,0700) && !chdir(dir));
 prepare(LOST_RECORD);
 FILE *copy = fopen(paths[2],"wb");
 assert(copy && fwrite(payload,1,size,copy)==size && !fclose(copy));
 cut_first_move();
 hist_entry_t staged;
 assert(history_list(group,false,&staged,1)==1);
 damage_record(LOST_RECORD);
 assert(history_add("other",HIST_EXIT,".sta","zz",2));
 for(int i=0;i<25;i++)assert(history_add(group,HIST_LOAD,".sta","",0));
 hist_entry_t entries[32];
 int count=history_list(group,false,entries,32);
 assert(count==HIST_RING+1);
 char data[5];
 copy = fopen(staged.path,"rb");
 assert(copy && fread(data,1,sizeof(data),copy)==size && !memcmp(data,payload,size) && !fclose(copy));
 assert(history_list("other",false,entries,32)==1);
 assert(!chdir(".."));
}

static void pending_point_counts_when_it_fits(void)
{
 assert(!mkdir("pending-budget",0700) && !chdir("pending-budget"));
 prepare(LOST_RECORD);
 cut_first_move();
 history_fake_now=1700000000;
 assert(history_add("other",HIST_EXIT,".sta","x",1));
 history_fake_now++;
 assert(history_add(group,HIST_LOAD,".sta","y",1));
 history_fake_now++;
 assert(history_add(group,HIST_LOAD,".sta","z",1));
 history_fake_now=0;
 hist_entry_t entries[3];
 assert(history_list("other",false,entries,3)==1);
 assert(history_list(group,false,entries,3)==2 && has_copy(entries[1].path,2));
 assert(!chdir(".."));
}

static void long_backup_name_survives_record_loss(void)
{
 assert(!mkdir("long-backup",0700) && !chdir("long-backup"));
 const char *root = "history/12345678901234567890123456789";
 assert(!mkdir("history",0700) && !mkdir(root,0700));
 history_set_root(root);
 char key[252];
 memset(key,'g',sizeof(key)-1);
 key[sizeof(key)-1]=0;
 hist_copy copies[] = {{paths[0],NULL,HIST_EXIT,1700000000},
                       {paths[1],NULL,HIST_EXIT,1700000000},
                       {paths[2],NULL,HIST_START,1700000000}};
 put_copy(0);
 put_copy(2);
 fault=FIRST_CUT;
 moves=0;
 pid_t child=fork();
 assert(child>=0);
 if(!child){(void)history_adopt_copies(key,".sta",copies,3,NULL);_exit(0);}
 int code;
 assert(waitpid(child,&code,0)==child && WIFEXITED(code) && WEXITSTATUS(code)==77);
 fault=OVER_BUDGET;
 char marker[600];
 snprintf(marker,sizeof(marker),"%s/%s/.start-over",root,key);
 assert(!unlink(marker));
 assert(history_adopt_copies(key,".sta",copies,3,NULL));
 hist_entry_t entries[2];
 assert(history_list(key,false,entries,2)==2);
 assert(has_copy(entries[0].path,2) && has_copy(entries[1].path,0));
 assert(!chdir(".."));
}

static void backup_picture_stays_with_its_state(void)
{
 assert(!mkdir("backup-picture",0700) && !chdir("backup-picture"));
 history_set_root("history");
 hist_copy copies[] = {{paths[0],NULL,HIST_EXIT,1700000000},
                       {paths[1],NULL,HIST_EXIT,1700000000},
                       {paths[2],"game.state10.thm",HIST_START,1700000000}};
 put_copy(2);
 FILE *picture=fopen(copies[2].thumbnail,"wb");
 assert(picture && fputc('P',picture)=='P' && !fclose(picture));
 fault=FIRST_CUT;
 moves=0;
 pid_t child=fork();
 assert(child>=0);
 if(!child){(void)history_adopt_copies(group,".sta",copies,3,NULL);_exit(0);}
 int code;
 assert(waitpid(child,&code,0)==child && WIFEXITED(code) && WEXITSTATUS(code)==77);
 fault=OVER_BUDGET;
 const char *occupied="history/test-test-unique/00000001-start-1700000000.sta";
 put_copy(0);
 assert(!rename(paths[0],occupied));
 assert(history_adopt_copies(group,".sta",copies,3,NULL));
 hist_entry_t entries[2];
 assert(history_list(group,false,entries,2)==2);
 for(int i=0;i<2;i++){
  assert(entries[i].thumb==has_copy(entries[i].path,2));
  if (entries[i].thumb) {
   char path[sizeof(entries[i].path)+sizeof(".thm")];
   snprintf(path,sizeof(path),"%s.thm",entries[i].path);
   picture=fopen(path,"rb");
   assert(picture && fgetc(picture)=='P' && fgetc(picture)==EOF && !fclose(picture));
  }
 }
 assert(has_copy(occupied,0) && !chdir(".."));
}

static void orphan_picture_keeps_its_name(void)
{
 assert(!mkdir("orphan-picture",0700) && !chdir("orphan-picture"));
 history_set_root("history");
 hist_copy copies[] = {{paths[0],NULL,HIST_EXIT,1700000000},
                       {paths[1],NULL,HIST_EXIT,1700000000},
                       {paths[2],"game.state10.thm",HIST_START,1700000000}};
 put_copy(2);
 FILE *picture=fopen(copies[2].thumbnail,"wb");
 assert(picture && fputc('P',picture)=='P' && !fclose(picture));
 pid_t child=fork();
 assert(child>=0);
 if(!child){cut_thumbnail=true;(void)history_adopt_copies(group,".sta",copies,3,NULL);_exit(0);}
 int code;
 assert(waitpid(child,&code,0)==child && WIFEXITED(code) && WEXITSTATUS(code)==77);
 assert(!unlink(record));
 assert(history_adopt_copies(group,".sta",copies,3,NULL));
 hist_entry_t kept;
 assert(history_list(group,false,&kept,1)==1 && !kept.thumb && has_copy(kept.path,2));
 picture=fopen("history/test-test-unique/A0000001-start-1700000000.sta.thm","rb");
 assert(picture && fgetc(picture)=='P' && fgetc(picture)==EOF && !fclose(picture));
 assert(!chdir(".."));
}

int main(int argc,char **argv)
{
 const char *const cases[] = {"budget","enospc","interrupted","sole-interrupted","verify-error",
  "lost-record","torn-record","gone-destination"};
 assert(argc == 2 && !chdir(argv[1]));
 const char *only=getenv("ARCHIVE_ONLY");
 if(!only || !strcmp(only,"pending-retention")){
  pending_point_has_its_own_retention("pending-retention","cC",2);
  pending_point_has_its_own_retention("oversized-held-copy","cC!!",4);
 }
 if(!only || !strcmp(only,"pending-budget"))pending_point_counts_when_it_fits();
 if(!only || !strcmp(only,"long-backup"))long_backup_name_survives_record_loss();
 if(!only || !strcmp(only,"backup-picture"))backup_picture_stays_with_its_state();
 if(!only || !strcmp(only,"orphan-picture"))orphan_picture_keeps_its_name();
 for(int scenario = OVER_BUDGET; scenario <= GONE_DESTINATION; scenario++){
  if(only && strcmp(only,cases[scenario]))continue;
  assert(!mkdir(cases[scenario],0700) && !chdir(cases[scenario]));
  prepare(scenario);
  if(scenario == FIRST_CUT || scenario == SOLE_CUT || scenario >= LOST_RECORD)cut_first_move();
  else {
   protected_begin();
   assert(bb_save_continue_aside() == (scenario == OVER_BUDGET));
   assert(bb_save_end(false));
  }
  if(scenario == OVER_BUDGET)copies_survive(scenario,2);
  else{
   damage_record(scenario);
   int moved = scenario == THIRD_FULL ? 2 : scenario == GONE_DESTINATION ? 0 : 1;
   /* Another game's append enforces the tiny budget before the original
    * game reopens. The incomplete archive's entries must still exist. */
   assert(history_add("other",HIST_EXIT,".state10","zz",2));
   copies_survive(scenario,moved);
   protected_begin();
   assert(bb_save_continue_present(BB_SLOT_CONTINUE));
   assert(!bb_save_state(BB_SLOT_CONTINUE,true));
   fault = OVER_BUDGET;
   assert(bb_save_continue_aside());
   copies_survive(scenario,scenario == SOLE_CUT || scenario == LOST_RECORD ? 1 : scenario == GONE_DESTINATION ? 2 : 3);
   assert(bb_save_state(BB_SLOT_CONTINUE,true));
   assert(bb_save_end(false));
  }
  assert(!chdir(".."));
 }
 puts("Start over keeps archived copies through retention, interruption, ENOSPC, and missing, torn or stale records");
}
