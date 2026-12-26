#define _GNU_SOURCE
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
#include "gba_settings.h"
#include "gba_saveid.h"
#include "gba_touch.h"
#include "../common/test_tmpdir.h"
extern bool gba_touch_overridden(unsigned);
bool gba_saveid_open(const char *path,char id[GBA_ID_LEN]) {
 const char *name=strrchr(path,'/');
 snprintf(id,GBA_ID_LEN,"%.20s",name?name+1:path);
 return true;
}
int main(void) {
 char dir[4096];assert(test_mkdtemp(dir, sizeof(dir), "bb-gba-settings"));assert(!chdir(dir));
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir("sdmc:/3ds/BreadBox",0700);
 gba_settings_load();assert(gba_settings.screen_size==1 && gba_settings.stereo && gba_settings.rewind);
 gba_settings_set(0,-1);assert(gba_settings.screen_size==0);
 gba_settings_set(1,1);assert(gba_settings.smoothing==1);
 gba_settings_for_game("roms/one.gba");assert(gba_settings.screen_size==0 && gba_settings.smoothing==1);
 assert(strstr(gba_settings_source(0),"defaults"));
 gba_settings_set(0,-1);assert(gba_settings.screen_size==2);
 assert(strstr(gba_settings_source(0),"This game"));
 gba_settings_for_game("roms/two.gba");assert(gba_settings.screen_size==0);
 gba_settings_set(2,1);assert(gba_settings.color_correction==1);
 gba_settings_for_game("roms/one.gba");assert(gba_settings.screen_size==2 && !gba_settings.color_correction);
 gba_settings_clear(0);assert(gba_settings.screen_size==0);assert(strstr(gba_settings_source(0),"defaults"));
 gba_settings_for_game("roms/one.gba");assert(gba_settings.screen_size==0);
 gba_settings_load();assert(gba_settings.screen_size==0 && gba_settings.smoothing==1 && !gba_settings.color_correction);
 /* Rewind: on by default, per system and per game like the other rows */
 gba_settings_set(GBA_SET_REWIND,1);assert(!gba_settings.rewind);
 gba_settings_for_game("roms/rewind.gba");assert(!gba_settings.rewind);
 gba_settings_set(GBA_SET_REWIND,1);assert(gba_settings.rewind);
 assert(strstr(gba_settings_source(GBA_SET_REWIND),"This game"));
 gba_settings_for_game("roms/other.gba");assert(!gba_settings.rewind);
 gba_settings_for_game("roms/rewind.gba");assert(gba_settings.rewind);
 gba_settings_clear(GBA_SET_REWIND);assert(!gba_settings.rewind);
 gba_settings_for_game("roms/rewind.gba");assert(!gba_settings.rewind);
 /* No 3D setting: stereo is never written, a legacy stereo=0 is ignored at launch */
 FILE *f=fopen("sdmc:/3ds/BreadBox/config/gba.ini","r");assert(f);char text[512];size_t n=fread(text,1,sizeof(text)-1,f);text[n]=0;fclose(f);
 assert(!strstr(text,"stereo") && strstr(text,"rewind=0"));
 gba_settings_load();gba_touch_setting_set(5,2);
 gba_settings_load();assert(gba_touch_settings.fps==2);
 gba_settings_for_game("roms/touch.gba");gba_touch_setting_set(5,1);
 gba_settings_for_game("roms/touch.gba");assert(gba_touch_settings.fps==1);
 gba_touch_setting_clear(5);assert(gba_touch_settings.fps==2);
 gba_settings_load();gba_touch_setting_clear(5);
 gba_settings_load();gba_settings_clear(GBA_SET_SCREEN);assert(gba_settings.screen_size==GBA_SETTINGS_DEFAULT.screen_size);
 gba_settings_load();assert(gba_settings.screen_size==GBA_SETTINGS_DEFAULT.screen_size);
 gba_settings_clear(GBA_SET_SMOOTH);assert(gba_settings.smoothing==GBA_SETTINGS_DEFAULT.smoothing);
 puts("GBA touch storage: old-file defaults, system/game scope, validated values, mirror/FPS persistence, inherit: PASS");
 puts("GBA system defaults, two independent game overrides, persisted source, rewind and clear-to-inherited: PASS");
 return 0;
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* No game folders on this fake card: settings are read at the 0.9.5 layout's places. */
const char *gba_saveid_progress_folder(const char *key){(void)key;return NULL;}
#endif
