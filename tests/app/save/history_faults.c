#include "history.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int group_scan, reads, cut_scan, other_opens;
static bool cut_root, fail_picture;
static const char *drop_fails;
static unsigned drop_attempts, dropped_log, failed_log;
static bool read_group,read_root;
static bool permit(void *unused){(void)unused;return true;}
static void observe(const char *op, const char *path, bool called)
{
 if (!called) return;
 if (!strcmp(op,"history:opendir") && strcmp(path,"backups/Game")) other_opens++;
 if (!strcmp(op,"history:opendir") && !strcmp(path,"backups/Game")) {
  group_scan++;
  reads=0;
 }
 if (!strcmp(op,"history:readdir")) {
  read_group=!strcmp(path,"backups/Game");
  read_root=!strcmp(path,"backups");
 }
}

struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *d)
{
 if ((read_group && group_scan==cut_scan && ++reads==3) || (cut_root && read_root)) {
  errno=EIO;
  return NULL;
 }
 return __real_readdir(d);
}

int __real_rename(const char *,const char *);
int __wrap_rename(const char *from,const char *to)
{
 if (fail_picture && !strcmp(from,"slot.thm")) {
  errno=EIO;
  return -1;
 }
 return __real_rename(from,to);
}
int __real_remove(const char *);
int __wrap_remove(const char *path)
{
 if (drop_fails && !strcmp(path, drop_fails)) {
  drop_attempts++;
  errno=EIO;
  return -1;
 }
 return __real_remove(path);
}
void log_printf(const char *format,...)
{
 dropped_log += !strcmp(format, "backups: dropped %s\n");
 failed_log += !strcmp(format, "backups: could not drop %s\n");
}

static void write_byte(const char *path, int value)
{
 FILE *f=fopen(path,"wb");
 assert(f && fputc(value,f)==value && !fclose(f));
}
static void expect_byte(const char *path,int value)
{
 FILE *f=fopen(path,"rb");
 assert(f && fgetc(f)==value && fgetc(f)==EOF && !fclose(f));
}

int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]) && !mkdir("backups",0700) && !mkdir("backups/Game",0700));
 history_set_root("backups");
 safe_set_checkpoint(permit,NULL);
 safe_set_io_observer(observe);
 /* The pre-write list is complete, but the post-publication list fails.
  * The old session must stay until a later complete inventory. */
 assert(!mkdir("backups/Other",0700));
 write_byte("backups/Game/00000001-session-100.mcd",42);
 cut_scan=2;
 assert(history_add("Game",HIST_CARD_SESSION,".mcd","a",1));
 expect_byte("backups/Game/00000001-session-100.mcd",42);
 assert(group_scan==2 && !other_opens);
 cut_scan=0;
 assert(history_add("Game",HIST_CARD_DAY,".mcd","b",1));
 assert(history_add("Game",HIST_CARD_PIN,".mcd","c",1));
 assert(!other_opens);
 assert(access("backups/Game/00000001-session-100.mcd",F_OK) && errno==ENOENT);
 group_scan=0;
 for (int i=0;i<HIST_RING;i++) {
  char name[96];
  snprintf(name,sizeof(name),"backups/Game/%08d-save-100.st1",i+10);
  write_byte(name,i);
 }
 write_byte("slot",99);
 write_byte("slot.thm",98);
 cut_scan=1;
 assert(!history_adopt("Game",HIST_DELETE,".st1","slot","slot.thm",100,NULL));
 expect_byte("slot",99);
 expect_byte("slot.thm",98);
 group_scan=0;
 hist_entry_t entries[HIST_RING+1],entry;
 assert(history_list("Game",false,entries,HIST_RING+1)==-1);

 cut_scan=0;
 fail_picture=true;
 assert(!history_adopt("Game",HIST_DELETE,".st1","slot","slot.thm",100,NULL));
 expect_byte("slot",99);
 expect_byte("slot.thm",98);
 assert(history_list("Game",false,entries,HIST_RING+1)==HIST_RING);

 group_scan=0;
 cut_scan=2;
 cut_root=true;
 fail_picture=false;
 assert(history_adopt("Game",HIST_DELETE,".st1","slot","slot.thm",100,&entry));
 assert(entry.seq==HIST_RING+10 && entry.thumb && other_opens>0);
 expect_byte(entry.path,99);
 char thumbnail[sizeof(entry.path)+8];
 snprintf(thumbnail,sizeof(thumbnail),"%s.thm",entry.path);
 expect_byte(thumbnail,98);
 assert(history_list("Game",false,entries,HIST_RING+1)==HIST_RING+1);

 /* Only the global budget can reach these groups (all are under their own ring limits).
  * If the oldest payload fails to drop, the pass skips it and counts its bytes toward the budget. */
 cut_root=false;
 cut_scan=0;
 assert(!mkdir("cleanup",0700) && !mkdir("cleanup/Old",0700) && !mkdir("cleanup/Recent",0700));
 history_set_root("cleanup");
 const char *old = "cleanup/Old/00000001-timer-100.sta";
 const char *thm = "cleanup/Old/00000001-timer-100.sta.thm";
 const char *stamp = "cleanup/Old/00000001-timer-100.sta.time";
 const char *other = "cleanup/Old/00000002-timer-101.sta";
 write_byte(old,1);
 write_byte(thm,2);
 write_byte(stamp,3);
 write_byte(other,4);
 const char *survivor = "cleanup/Old/00000003-timer-102.sta";
 write_byte(survivor,5);
 dropped_log=failed_log=0;
 drop_fails=old;
 assert(history_add("Recent",HIST_TIMER,".sta","123",3));
 assert(drop_attempts==1 && dropped_log==1 && failed_log==1);
 expect_byte(old,1);
 expect_byte(thm,2);
 expect_byte(stamp,3);
 assert(access(other,F_OK) && errno==ENOENT);
 expect_byte(survivor,5);
 drop_fails=NULL;
 assert(history_add("Recent",HIST_TIMER,".sta","6",1));
 assert(access(old,F_OK) && access(thm,F_OK) && access(stamp,F_OK));
 expect_byte(survivor,5);
 puts("Backups retain the source after a partial listing or sidecar error, and retain the verified archive when trim is uncertain PASS");
}
