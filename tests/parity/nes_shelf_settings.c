/* Exercise the settings shell's descriptor path without its rendering loop. */
#include <3ds.h>
#include "cold_code.h"

bool aptShouldClose(void) { return false; }
bool gspHasGpuRight(void) { return true; }
u64 svcGetSystemTick(void);
#define SYSCLOCK_ARM11 268111856ULL

#include "room.h"
/* The Theme picker asks whether a room is open: the host harness has none. */
const room_file *room_scene_file(void) { return NULL; }

/* Keep each uncalled renderer in a discardable host section. */
#undef BB_MENU_CODE
#define BB_MENU_CODE
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "../../app/settings/settings_ui.c"
#pragma GCC diagnostic pop

bb_controls bb_active_controls;
static unsigned mappings,cheats;
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders)
{
 assert(!strcmp(sys,"nes") && key && !strncmp(key,"NES-",4) && !shoulders);
 *c=(bb_controls){0};
}
#if BB_PROGRESS_PATHS
void bb_controls_device_open_game(bb_controls *c,const bbp_game *g,bool shoulders)
{bb_controls_device_open(c,g->system,g->key,shoulders);}
#endif
bool bb_controls_ui(bb_controls *c,bool running)
{assert(!running && c!=&bb_active_controls);mappings++;return false;}
void bb_cheats_open_attached(bb_cheats *file,const bbp_game *g,void (*clear)(void),
 void (*set)(unsigned,bool,const char *),const char *path,const uint8_t key[16],unsigned limit,bool (*valid)(const char *))
{
 assert(!clear && !set && !strcmp(g->system,"nes") && !strncmp(g->key,"NES-",4));
 assert(!strcmp(path,"romfs:/cheats/nes.bbc") && key && limit==20 && valid("SXIOPO"));
 file->valid=valid;
}
void bb_menu_cheats_ui(bb_cheats *file){assert(file->valid);cheats++;}
void bb_cheats_close(bb_cheats *file){assert(file->valid);}
void nes_shelf_settings(const bb_system_t *system, const bb_settings_context *context,
                        const char *before, const char *after)
{
 settings_cached_row rows[SETTINGS_ROWS];
 settings_state s = {.rows=rows,.context=*context};
 assert(system_open(&s,system));
 descriptor_rows(&s,system);
 state_ptr=&s;
 mappings=cheats=0;
 for(int i=0;i<s.count;i++){
  const bb_settings_row *row=&rows[i].row;
  assert(!row->label || strcmp(row->label,"Audio"));
  if(row->kind==BB_ROW_ACTION && context->game)system->setting_change(row->id,1);
 }
 assert(mappings==context->game && cheats==context->game);
 for(int i=0;i<s.count;++i) {
  const bb_settings_row *row=&rows[i].row;
  if(strcmp(row->label,"Region"))continue;
  assert(context->game && before && !strcmp(row->value,before));
  if(after) {
   system->setting_change(row->id,-1);
   s.count=0;
   descriptor_rows(&s,system);
   assert(!strcmp(rows[i].row.value,after));
  }
  state_ptr=NULL;
  return;
 }
 state_ptr=NULL;
 assert(!before && !after);
}
