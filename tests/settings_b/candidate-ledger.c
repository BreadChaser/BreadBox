#include "../common/controls_screen_stub.h"
#define APP_BREADBOX
#define SETTINGS_NAV_TEST
#define SETTINGS_B_MODEL_TEST
#define main harness_main
#include "../app/host/check.c"
#undef main
bool aptShouldClose(void){return false;}
bool cheats_widescreen(bool on){(void)on;return ws_available();}
bool ws_load(const char *p,const char *s,uint32_t h,int c){(void)p;(void)s;(void)h;(void)c;return false;}
bool rewind_active(void){return false;}bool rewind_start(void){return false;}void rewind_stop(void){}
int cheats_count(void){return 0;}const char *cheats_desc(int i){(void)i;return "";}
bool cheats_on(int i){(void)i;return false;}bool cheats_forced(int i){(void)i;return false;}
void cheats_toggle(int i){(void)i;}const char *cheats_add_dialog(void){return NULL;}
void music_play(bool b){(void)b;}void music_update(void){}
bool audio_capture_start(void){return false;}bool audio_test_tone_toggle(void){return false;}
void breadbox_import_start(bool b){(void)b;}
void sfx_play(int n){(void)n;}
void sfx_now(int n){(void)n;}void sfx_default(int n){(void)n;}void sfx_cancel(void){}void sfx_flush(void){}void sfx_new_frame(void){}void sfx_page_turn(void){}void sfx_card_closes(void){}bool sfx_close_said(void){return false;}
void bb_credits_run(void){}
bool room_show_hands;
bool ps1_3d_available(void){return g_new3ds;}
bool bb_session_active(void){return false;}
bool bb_settings_child_top(void){return false;}
bool bb_settings_child_tag_visible(void){return true;}
bool settings_ui_active(void){return false;}bool settings_ui_debug_capture(void){return false;}
void ps1_settings_cheats_begin(const char *key){(void)key;}void ps1_settings_cheats_end(void){}
bool ps1_settings_identity(const char *path,const char *base,char *name,size_t cap,char serial[10]){
 (void)path;snprintf(name,cap,"%s",base);strcpy(serial,"SLUS99901");return true;
}
#include "bb_system.h"
const bb_cheat_ops bb_legacy_cheats={0};
bool bb_cheats_ui(const bb_cheat_ops *o,bool b){(void)o;(void)b;return false;}
#include "../../app/ui/theme_picker.c"
#include "../../systems/ps1/ps1_settings_ui.c"
#define HAVE_NO_LANGEXTRA
#define GPU_PICA
#define _3DS
#define USE_ASYNC_CDROM
#include "../../core/frontend/libretro_core_options.h"
static int too_long;
/* Changing a row's value changes its text: step through the values; each shows a text that fits, and two values that have
   their own lines never show the same one. A row without value lines keeps its general text (the table test checks keys). */
static int follow_rows;
static void value_follow(unsigned index,const bb_settings_row *first)
{
 char seen_value[16][64],seen_text[16][320];int seen=0;
 for(int step=0;step<16;step++){
  bb_settings_row r;assert(bb_ps1_settings.read(index,&r) && r.id==first->id);
  const char *t=bb_text_value(r.desc_key,r.value);if(!t)t=bb_text(r.desc_key);
  assert(t && ui_desc_fits(t));
  bool again=false;for(int k=0;k<seen;k++)again|=!strcmp(seen_value[k],r.value);
  if(again)break;
  for(int k=0;k<seen;k++)if(bb_text_value(r.desc_key,seen_value[k]) && bb_text_value(r.desc_key,r.value)){
   if(!strcmp(seen_text[k],t)){fprintf(stderr,"same text for two values: %s / %s '%s'\n",seen_value[k],r.value,first->label);assert(0);}}
  snprintf(seen_value[seen],sizeof(seen_value[0]),"%s",r.value);snprintf(seen_text[seen],sizeof(seen_text[0]),"%s",t);seen++;
  bb_ps1_settings.change(first->id,1);
 }
 assert(seen>=2);follow_rows++;
}
int main(void){
 assert(bb_text_open());
 assert(!FT_Init_FreeType(&ft));assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 assert(!FT_Set_Pixel_Sizes(title_face,0,30));assert(!FT_Set_Pixel_Sizes(body_face,0,30));
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(PSX3D_DIR,0700);
 game_presets_init(PSX3D_TEST_PRESETS,PSX3D_DIR "/presets");defaults_init(PSX3D_DEFAULTS);
 static struct retro_core_option_definition defs[MAX_OPTIONS];
 for(int i=0;option_defs_us[i].key&&i<MAX_OPTIONS-1;i++){
  defs[i].key=option_defs_us[i].key;defs[i].desc=option_defs_us[i].desc;defs[i].info=option_defs_us[i].info;defs[i].default_value=option_defs_us[i].default_value;
  memcpy(defs[i].values,option_defs_us[i].values,sizeof(defs[i].values));
 }options_register_v1(defs);
 for(int newer=0;newer<2;newer++)for(int scope=0;scope<3;scope++)for(int debug=0;debug<2;debug++) {
  g_new3ds=newer;config_reset_defaults();g_cfg.debug=debug;
  if(scope){config_game_begin("Golden");if(scope==2)game_presets_disc_log("CD-ROM ID: SLUS99901\n");else game_presets_reset();}
  bb_settings_context context={.game=scope!=0,.running=scope!=0,.title="Golden"};assert(bb_ps1_settings.open(&context));
  for(unsigned i=0;i<model_count;i++) {
   bb_settings_row row;assert(bb_ps1_settings.read(i,&row));assert(row.desc_key && bb_text(row.desc_key) && strchr(bb_text(row.desc_key),'.'));if(!ui_desc_fits(bb_text(row.desc_key))){fprintf(stderr,"too long for the tag: %s\n",row.desc_key);too_long++;}
   if(row.id==CATEGORY_ROW+CAT_CHEATS)continue;
   printf("%d\t%d\t%d\tmodel\t%s\n",newer,scope,debug,row.label);
   if(row.kind==BB_ROW_VALUE && bb_text_value(row.desc_key,row.value) && row.id!=F_REWIND)value_follow(i,&row);
  }
  settings_ui_t bindings={.game=scope!=0};build_page(&bindings,CAT_BINDINGS);
  for(int i=0;i<bindings.count;i++) {
   /* Explicit rename: shortcut rows "FF keys" / "Rewind keys" (distinct from the touch slots);
      the frozen inventory keeps the old names */
   const char *l=input_control_label(bindings.items[i]-CONTROL_ROW,NULL);
   if(!strcmp(l,"FF keys"))l="Fast forward";else if(!strcmp(l,"Rewind keys"))l="Rewind";
   printf("%d\t%d\t%d\tbinding\t%s\n",newer,scope,debug,l);
  }
  model_close();
  if(scope)config_game_end();game_presets_reset();
 }
 assert(!too_long);assert(follow_rows>20);fprintf(stderr,"description follows the value: %d rows checked\n",follow_rows);
}
