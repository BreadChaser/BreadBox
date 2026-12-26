/* Shelf and Pause share the real settings shell and disk store. Only the
 * final diagram gesture is replaced by a deterministic profile choice. */
#include <3ds.h>
#include "cold_code.h"
#include <sys/stat.h>
#include <unistd.h>
bool aptShouldClose(void){return false;}
bool gspHasGpuRight(void){return true;}
u64 svcGetSystemTick(void);
#define SYSCLOCK_ARM11 268111856ULL
#include "room.h"
const room_file *room_scene_file(void){return NULL;}
#undef BB_MENU_CODE
#define BB_MENU_CODE
#include "../../app/settings/settings_ui.c"
bool g_new3ds=true;
bb_controls bb_active_controls;
const bb_system_t *bb_system_by_id(const char *id){(void)id;return NULL;}
static bb_profile picture;
static bool select_profile(bb_profile *held,bool system){return bb_profile_select(&picture,held,system);}
#include "gb_retro.h"
#define settings gb_settings
#define sizes gb_sizes
#include "gb_schema.inc"
#undef settings
#undef sizes
#define settings nes_settings
#include "nes_schema.inc"
#undef settings
enum { PALETTE=2 };
static int value(unsigned i){return picture.value[i];}
static int choice;
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders)
{
 uint32_t keys[BB_CONTROL_BUTTONS]={0};
 assert(key && !strcmp(key,"Atlas"));
 bb_controls_open(c,sys,key,BB_NEW,keys,shoulders);
}
bool bb_controls_ui(bb_controls *c,bool running)
{
 assert(running==(c==&bb_active_controls));
 assert(!!c->profile.game_path[0]==(choice!=2));
 assert(bb_profile_set(&c->profile,0,choice));
 return true;
}
static void check(const char *id,int system,int game,int palette)
{
 bb_controls c;
 bb_controls_device_open(&c,id,"Atlas",false);
 assert(c.profile.inherited[0]==system && c.profile.value[0]==game);
 assert(!!(c.profile.overrides&1)==(system!=game));
 bb_profile p;
 bb_profile_open(&p,id,"settings","Atlas",picture.schema,picture.count,BB_NEW);
 if(strcmp(id,"gb"))return;
 assert(p.value[PALETTE]==palette && p.inherited[PALETTE]==1);
 assert(!!(p.overrides&(1u<<PALETTE))==(palette==2));
}
static void page(settings_state *s,bool mappings)
{
 s->count=0;
 descriptor_rows(s,s->ops_system);
 int found=0;
 for(int i=0;i<s->count;i++)found+=!strcmp(s->rows[i].row.label,"Button mappings");
 assert(found==mappings);
}
static void exercise(const char *id)
{
 bool gb=!strcmp(id,"gb");
 const bb_setting_desc *schema=gb?gb_settings:nes_settings;
 unsigned count=gb?sizeof gb_settings/sizeof *gb_settings:sizeof nes_settings/sizeof *nes_settings;
 assert(!strcmp(schema[count-1].key,"auto_dim_bottom"));
 if(gb)assert(!strcmp(schema[PALETTE].key,"palette"));
 bb_system_t sys={.id=id,.settings=schema,.nsettings=count-1,.settings_profile=select_profile,.setting_value=value};
 settings_state s={.ops_system=&sys,.from_game=true,.context={.game=true},.depth=1};
 s.rows=calloc(SETTINGS_ROWS,sizeof *s.rows);assert(s.rows);
 state_ptr=&s;
 bb_profile_open(&picture,id,"settings","Atlas",schema,count,BB_NEW);
 assert(scope_bind(&s,true));page(&s,true);
 choice=2;bb_options_action(&picture,id,"Atlas",NULL,false);
 if(gb)assert(bb_profile_set(&picture,PALETTE,1));
 check(id,2,2,gb);
 assert(scope_bind(&s,false));page(&s,true);
 choice=5;bb_options_action(&picture,id,"Atlas",NULL,false);
 if(gb)assert(bb_profile_set(&picture,PALETTE,2));
 check(id,2,5,gb?2:0);
 s.context.running=true;
 bb_controls_device_open(&bb_active_controls,id,"Atlas",false);
 assert(scope_bind(&s,true));page(&s,false);
 assert(scope_bind(&s,false));page(&s,false);
 choice=6;bb_controls_ui(&bb_active_controls,true);
 check(id,2,6,gb?2:0);
 free(s.rows);state_ptr=NULL;
}
int main(void)
{
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir("sdmc:/3ds/BreadBox",0700);
 exercise("gb");exercise("nes");
 puts("GB/NES shelf mappings, palette, Pause controls and persisted scopes PASS");
}
