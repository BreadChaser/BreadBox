/* The shared mapping and cheat controllers keep the same state and files. */
#define BB_FEATURES_EQ
#include "dialogs.c"
#include "bb_feature_ui.h"
#include "bb_pause.h"
#include "bb_settings.h"
#include "bb_text.h"
void music_update(void){}
bool bb_pause_scene_top(const char *tag){(void)tag;return false;}
bool bb_settings_child_top(void){return false;}
bool bb_settings_child_tag_visible(void){return false;}
#include "page_turn.h"
#include "settings_turn.h"
bool aptShouldClose(void){return !script[frame];}
#if BB_PROGRESS_PATHS
/* The folder build looks up a system's game folders by its id: this fake card has none. */
const bb_system_t *bb_system_by_id(const char *id){(void)id;return NULL;}
#endif
/* the Controls screen is an overlay: its flow is host-tested in tests/control_view */
#include "controls_screen.h"
bool bb_controls_screen_open(bb_controls_diagram_request *r,bool game){(void)r;(void)game;return false;}
#include "features-controller.inc"
#include "../../app/ui/components/features.inc"
static unsigned toggled,added;
static bool enabled[2];
static int count_codes(void){return 2;}
static const char *code_name(int i){return i?"Infinite health in the second stage":"Infinite health in the first stage";}
static const char *code_value(int i){return enabled[i]?"On":"Off";}
static const char *toggle_code(int i){enabled[i]=!enabled[i];toggled++;return NULL;}
static const char *add_code(void){added++;return "Code added";}
static uint32_t file_hash(const char *path)
{FILE *f=fopen(path,"rb");if(!f)return 0;uint32_t h=2166136261u;int c;while((c=fgetc(f))!=EOF)h=(h^(unsigned)c)*16777619u;fclose(f);return h;}
int main(int argc,char **argv)
{
 assert(argc==2&&!FT_Init_FreeType(&ft));assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 config_reset_defaults();g_cfg.theme=theme_from_saved_id(argv[1]);
 int first_row=theme_is_room()?UI_ROOM_CARD_ROWS_Y+UI_CARD_ROW/2:UI_CARD_ROWS_Y+UI_CARD_ROW/2;
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(PSX3D_DIR,0700);
 for(int model=0;model<2;model++)for(int game=0;game<2;game++) {
  g_new3ds=model;int answer;
  bb_cheat_ops ops={count_codes,code_name,code_value,toggle_code,add_code};
  setup("cheats-without-gpu","a");
  unsigned old_toggled=toggled;
  take_gpu_on_poll=true;
  assert(bb_cheats_ui(&ops,game) && !frame && host_gpu_lost && toggled==old_toggled);
  host_gpu_lost=false;
  setup("cheats","..a.d.r.l.d.a.x.u.a.b");answer=bb_cheats_ui(&ops,game);caller_frames();
  printf("%u cheats result=%d toggle=%u add=%u enabled=%d/%d\n",step++,answer,toggled,added,enabled[0],enabled[1]);
  setup("cheats-touch","..t.t.b");fake_touch=(touchPosition){100,first_row};answer=bb_cheats_ui(&ops,game);caller_frames();
  printf("%u touch-cheats result=%d toggle=%u add=%u\n",step++,answer,toggled,added);
 }
 return 0;
}
