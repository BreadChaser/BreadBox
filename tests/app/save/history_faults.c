#include "history.h"
#include "safefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int group_scan, reads, cut_scan;
static bool cut_root, fail_picture;
static bool read_group,read_root;
static bool permit(void *unused){(void)unused;return true;}
static void observe(const char *op, const char *path, bool called)
{
 if (!called) return;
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
void log_printf(const char *format,...){(void)format;}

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
 assert(entry.seq==HIST_RING+10 && entry.thumb);
 expect_byte(entry.path,99);
 char thumbnail[sizeof(entry.path)+8];
 snprintf(thumbnail,sizeof(thumbnail),"%s.thm",entry.path);
 expect_byte(thumbnail,98);
 assert(history_list("Game",false,entries,HIST_RING+1)==HIST_RING+1);
 puts("Backups retain the source after a partial listing or sidecar error, and retain the verified archive when trim is uncertain PASS");
}
