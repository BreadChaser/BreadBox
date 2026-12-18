/* Launch supplies the released save name on PlayStation and a generated
 * cartridge identity on the other runners. Exercise real profile I/O. */
#include <assert.h>
#include <stdio.h>
#include <sys/stat.h>
#include "bb_paths.h"
#define osGetTime() 0
#include "../../systems/ps1/ps1_button_actions.c"

bool g_new3ds;
bb_controls bb_active_controls;
void bb_controls_device_open(bb_controls *c,const char *system,const char *key,bool shoulders)
{
 uint32_t keys[BB_CONTROL_BUTTONS]={0};
 memcpy(keys,binding_keys,sizeof binding_keys);
 bb_controls_open(c,system,key,BB_OLD,keys,shoulders);
}

typedef struct { const char *system,*name,*id; } game;
static void open_profile(const game *g)
{
 if(!strcmp(g->system,"ps1"))input_buttons_open_hotkeys(g->name);
 else {
#if BB_PROGRESS_PATHS
  char folder[256];
  snprintf(folder,sizeof folder,"%s/%s [%s]",BB_PROGRESS_ROOT,g->name,g->id);
  mkdir(BB_PROGRESS_ROOT,0700);mkdir(folder,0700);
  bbp_game cart={.system=g->system,.key=g->id,.progress_dir=folder};
  uint32_t keys[BB_CONTROL_BUTTONS]={0};
  memcpy(keys,binding_keys,sizeof binding_keys);
  bb_controls_open_game(&bb_active_controls,&cart,BB_OLD,keys,!strcmp(g->system,"gba"));
#else
  bb_controls_device_open(&bb_active_controls,g->system,g->id,!strcmp(g->system,"gba"));
#endif
 }
}

int main(void)
{
 static const game games[]={
  {"ps1","CTR - Crash Team Racing (USA)","PS1-4D1AE8AF"},
  {"ps1","Atlas [Disc 1] - Test","PS1-40C9CBEB"},
  {"ps1","Atlas","Atlas"},
  {"gba","Probe - Test (USA) [Rev 1]","BBPS-AVKJJW8X"},
  {"gb","Battery - Test (USA) [Rev 1]","GB-12345678"},
  {"nes","Pad - Test (USA) [Rev 1]","NES-12345678"}
 };
 mkdir("sdmc:",0700);mkdir(BBP_PARENT_DIR,0700);mkdir(BBP_ROOT,0700);
 bb_profile *p=&bb_active_controls.profile;
 for(unsigned i=0;i<sizeof games/sizeof *games;i++){
  const game *g=&games[i];
  open_profile(g);
  assert(!p->value[BB_CONTROL_SAVE]);
  assert(bb_controls_change(&bb_active_controls,BB_CONTROL_SAVE,1));
  assert(strstr(p->game_path,g->id));
  int saved=p->value[BB_CONTROL_SAVE];
  assert(saved && bb_controls_change(&bb_active_controls,BB_CONTROL_LOAD,1));
  int loaded=p->value[BB_CONTROL_LOAD];
  assert(loaded && bb_controls_change(&bb_active_controls,BB_CONTROL_PAUSE,1));
  int pause=p->value[BB_CONTROL_PAUSE];
  memset(&bb_active_controls,0,sizeof bb_active_controls);
  open_profile(g);
  assert(p->game_read==BB_SCOPE_READ && p->value[BB_CONTROL_SAVE]==saved);
  assert(p->value[BB_CONTROL_LOAD]==loaded && p->value[BB_CONTROL_PAUSE]==pause);
  printf("%s %s hotkeys persisted (folders %d)\n",g->system,g->name,BB_PROGRESS_PATHS);
 }
 input_buttons_open_hotkeys(NULL);
 assert(!*p->game_path && !p->value[BB_CONTROL_SAVE]);
 return 0;
}
