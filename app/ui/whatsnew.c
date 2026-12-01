#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "app_config.h"
#include "app_paths.h"
#include "cold_code.h"
#include "whatsnew.h"

static PSX3D_COLD bool earlier_data(void)
{
 static const char *const dirs[]={APP_SD_ROOT "/saves",APP_SD_ROOT "/states",APP_SD_ROOT "/games",
  APP_SD_ROOT "/config",APP_SD_ROOT "/updates"};
 for(unsigned i=0;i<sizeof(dirs)/sizeof(*dirs);i++) {
  DIR *d=opendir(dirs[i]);if(!d)continue;
  struct dirent *entry;bool found=false;
  while((entry=readdir(d)))if(strcmp(entry->d_name,".") && strcmp(entry->d_name,"..") &&
   strcmp(entry->d_name,"touch-side-migrated-v1")){found=true;break;}
  closedir(d);if(found)return true;
 }
 return false;
}

/* The decision itself lives in whatsnew_seen.c: this object sits in a fixed linker hole. */
PSX3D_COLD void bb_whatsnew_boot(bool had_config){bb_whatsnew_seen_boot(had_config || earlier_data());}
BB_MENU_CODE bool bb_whatsnew_due(void){return bb_whatsnew_seen_take(false);}
PSX3D_COLD bool bb_whatsnew_take(void){return bb_whatsnew_seen_take(true);}
