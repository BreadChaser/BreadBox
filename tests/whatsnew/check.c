#include <assert.h>
#include <stdlib.h>
#include <stdint.h>
#include "app_policy.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "app_paths.h"
#include "whatsnew.h"
#include "whatsnew_text.h"
#include "ui_text_pages.h"

#include <dirent.h>
static bool saved=true;
static unsigned opendirs;
DIR *__real_opendir(const char *path);
DIR *__wrap_opendir(const char *path){opendirs++;return __real_opendir(path);}   /* a start reads no folder to decide this */
char config_seen_version[BB_SEEN_VERSION_CAP];
static int writes;
void config_save(void){writes++;}
bool config_last_save_ok(void){return saved;}
bool config_save_sync(void){config_save();return config_last_save_ok();}
bool bb_save_settle_timeout(uint64_t timeout){(void)timeout;return true;}   /* the seen value's write has ended */

int main(int argc,char **argv)
{
 if(argc==3 && !strcmp(argv[1],"boot")) {
  /* One app start on an SD card whose seen value is argv[2] (check.py chains them): print the new seen
   * value and whether the card shows. BB_TEST_TITLE_VERSION says which build this start is. */
  snprintf(config_seen_version,sizeof(config_seen_version),"%s",argv[2]);
  bool fresh=!strcmp(argv[2],"<fresh>");
  if(fresh)config_seen_version[0]=0;
  bb_whatsnew_boot(!fresh);bool due=bb_whatsnew_take();
  printf("%s\n%d\n%d\n",config_seen_version,due,writes);
  return 0;
 }
 assert(bb_whatsnew_changed(false,"","0.9.3",true));
 assert(bb_whatsnew_changed(true,"","0.9.3",true));
 assert(bb_whatsnew_changed(false,"0.9.2","0.9.3",true));
 assert(!bb_whatsnew_changed(true,"0.9.3","0.9.3",true));
 assert(bb_whatsnew_changed(true,"0.9.30","0.9.3",true));
 assert(bb_whatsnew_changed(true,"0.9.3","0.9.30",true));
 assert(bb_whatsnew_changed(true,"0.9.3-beta","0.9.3",true));
 assert(!bb_whatsnew_changed(true,"0.9.2","0.9.3",false));
 assert(!bb_whatsnew_changed(true,"0.9.2","",true));
 opendirs=0;bb_whatsnew_boot(false);assert(!opendirs && bb_whatsnew_take() && writes==1);
 assert(!strcmp(config_seen_version,BB_CHANGELOG_VERSION));
 bb_whatsnew_boot(true);assert(!bb_whatsnew_take() && writes==1);
 config_seen_version[0]=0;bb_whatsnew_boot(true);
 assert(bb_whatsnew_due() && bb_whatsnew_due() && !config_seen_version[0] && writes==1);
 assert(bb_whatsnew_take() && !bb_whatsnew_take());
 bb_whatsnew_boot(true);assert(!bb_whatsnew_take());
 strcpy(config_seen_version,"earlier");saved=false;bb_whatsnew_boot(true);
 assert(bb_whatsnew_take() && !bb_whatsnew_due() && !strcmp(config_seen_version,"earlier"));
 saved=true;config_seen_version[0]=0;
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(APP_SD_ROOT,0700);mkdir(PSX3D_SAVE_DIR,0700);
 bb_whatsnew_boot(false);assert(bb_whatsnew_take());
 FILE *f=fopen(PSX3D_SAVE_DIR "/game.sav","w");assert(f);fputs("save",f);fclose(f);
 config_seen_version[0]=0;bb_whatsnew_boot(false);assert(bb_whatsnew_take());
 /* the automatic card cancelled for this run (the input gate ran out of patience): not due now, nothing marked seen, so the
  * next start (another process: check.py boot) shows it. Last: the flag lives until the process ends. */
 saved=true;config_seen_version[0]=0;bb_whatsnew_boot(true);writes=0;
 assert(bb_whatsnew_due());bb_whatsnew_defer();
 assert(!bb_whatsnew_due() && !config_seen_version[0] && writes==0);
 assert(ui_text_page_count(6,6,0)==1 && ui_text_page_count(7,6,0)==2);
 assert(ui_text_page_count(9,9,1)==1 && ui_text_page_count(10,9,1)==2 && ui_text_page_count(17,9,1)==3);
 puts("What's new startup decisions and shared text helpers: PASS");
}
