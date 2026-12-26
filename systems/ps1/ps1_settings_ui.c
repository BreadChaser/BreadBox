/* PlayStation Settings B model and its binding-card child. No app navigator. */
#include "cold_code.h"
#include <stdio.h>
#include "ui_format.h"
#include "bb_text.h"
#include <string.h>
#include "app_paths.h"
#include "app_config.h"
#include "settings_ui.h"
#include "settings_turn.h"
#include "core_options.h"
#include "platform_video.h"
#include "rewind.h"
#include "gamecfg.h"
#include "ui_words.h"
#include "audio.h"
#include "app_input.h"
#include "presets.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui.h"
#ifdef __3DS__
#include "r15_screens.h"
#endif
#include "uisound.h"
#include "app_main.h"
#include "devtools.h"
#include "control_model.h"
#include "controls_screen.h"
#include "bb_settings.h"
#include "bb_feature_ui.h"
#include "page_turn.h"
#include "ps1_settings.h"
#include "ps1_bios.h"
#include "bb_bios.h"
#if BB_PS1_FOLDERS
#include "ps1_move.h"
#include "ps1_progress_paths.h"
#endif
#include "statsview.h"
#include "widescreen.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
static bool resume_requested,prelaunch_settings;
static void rewind_follow(void);
enum {CAT_HOME,CAT_DISPLAY,CAT_CONTROLS,CAT_SAVES,CAT_ADVANCED,CAT_RESET,CAT_CHEATS,CAT_BINDINGS,CAT_DEBUG,CAT_COUNT};
enum {F_SCREEN,F_SMOOTH,F_FPS,F_CONTROLLER,F_SIDE /* in Settings > Customize */,F_REWIND,F_RECOMMENDED=7,F_RECORD,F_TONE,F_STEREO=12,F_COUNT,F_BIOS=F_COUNT};
static const char *const categories[]={"","Picture","Controls","Saves","Speed","","Cheats","Button mappings","Troubleshooting"};
static const char *const labels[]={
 [F_SCREEN]="Screen",[F_SMOOTH]="Smoothing",[F_FPS]="FPS counter",[F_CONTROLLER]="Controller",
 [F_REWIND]="Rewind",[F_RECOMMENDED]="Reset to recommended",
 [F_RECORD]="Record audio",[F_TONE]="Test tone",[F_STEREO]="3D"};
static const char note_tested[] BB_MENU_CONST="Tested game: changes may break it.";
static const char note_library[] BB_MENU_CONST="Tested games keep their own values.";
// The technical core options of the Advanced page, in menu order.
static const char *const advanced_keys[] = {
	"pcsx_rearmed_frameskip_type", "pcsx_rearmed_psxclock", NULL, // NULL: the Compatibility heading
	"pcsx_rearmed_alt_flip", "pcsx_rearmed_gpu_slow_llists", "pcsx_rearmed_cd_turbo",
	"pcsx_rearmed_nostalls", "pcsx_rearmed_nolddelay", "pcsx_rearmed_gteregsunneeded",
	"pcsx_rearmed_nogteflags", "pcsx_rearmed_nosmccheck", "pcsx_rearmed_icache_emulation",
	"pcsx_rearmed_exception_emulation", "pcsx_rearmed_nocompathacks",
};
#define ADVANCED_KEYS (int)(sizeof(advanced_keys) / sizeof(advanced_keys[0]))
#define CORE_ROW 1000
#define CONTROL_ROW 2000
#define CHEAT_ROW 3000
#define CATEGORY_ROW 4000
#define MAX_ROWS 256
typedef struct {bool game;int page,selected[CAT_COUNT],items[MAX_ROWS],count;flist_t list;} settings_ui_t;
static bool frontend_visible(settings_ui_t *s,int i)
{
 if(i==F_STEREO && !ps1_3d_available())return false;
 if(i==F_REWIND && (!s->game || !g_new3ds))return false;
 if(i==F_RECOMMENDED && (!s->game || !game_preset_tested()))return false;
 if((i==F_RECORD || i==F_TONE) && (!s->game || prelaunch_settings || !(g_cfg.debug || settings_ui_debug_capture())))return false;
 return true;
}
static BB_MENU_CODE void add(settings_ui_t *s, int item)
{
	if (s->count < MAX_ROWS)
		s->items[s->count++] = item;
}
static void add_frontend(settings_ui_t *s, int item)
{
	if (frontend_visible(s, item))
		add(s, item);
}
static void add_core(settings_ui_t *s, const char *key)
{
	int i = options_index(key);
	if (i >= 0)
		add(s, CORE_ROW + i);
}
static int shared_hotkey_row(int item)
{
 if(item<CONTROL_ROW || item>=CHEAT_ROW)return -1;
 const char *key=input_control_key(item-CONTROL_ROW);
 for(int h=0;h<INPUT_HOTKEY_N;h++)if(key && !strcmp(key,input_hotkey_key_name(h)))return h;
 return -1;
}
static void build_page(settings_ui_t *s,int page)
{
 s->count=0;options_count();
 switch(page) {
 case CAT_DISPLAY:
  add_frontend(s,F_SCREEN);add_frontend(s,F_SMOOTH);add_frontend(s,F_FPS);add_frontend(s,F_STEREO);break;
 case CAT_CONTROLS:
  add(s,CATEGORY_ROW+CAT_BINDINGS);add_frontend(s,F_CONTROLLER);
  add_core(s,"pcsx_rearmed_analog_combo");add_core(s,"pcsx_rearmed_analog_axis_modifier");break;
 case CAT_SAVES:
  add_core(s,"pcsx_rearmed_memcard1");add_core(s,"pcsx_rearmed_memcard2");add_frontend(s,F_REWIND);break;
 case CAT_ADVANCED:
  for(int i=0;i<ADVANCED_KEYS;i++){if(advanced_keys[i])add_core(s,advanced_keys[i]);else add(s,F_BIOS);}   /* the BIOS leads Compatibility */
  add_frontend(s,F_RECOMMENDED);break;
 case CAT_DEBUG:
  add_frontend(s,F_RECORD);add_frontend(s,F_TONE);add_core(s,"pcsx_rearmed_display_info");break;
 case CAT_BINDINGS:
  for(int i=0;i<input_controls_count();i++) {   /* the shared FF / Rewind keys live in Settings > Customize */
   int slot=input_control_slot(i);if((!g_new3ds && (slot==6 || slot==7)) || shared_hotkey_row(CONTROL_ROW+i)>=0)continue;
   add(s,CONTROL_ROW+i);
  }break;
 }
}
static const char *override_key(int item)
{
	static const char *const keys[] __attribute__((section(".bb_menu.rodata.ps1_override_keys"))) = {
	 [F_SCREEN]="screen", [F_SMOOTH]="smooth", [F_FPS]="show_fps",
	 [F_CONTROLLER]="controller", [F_REWIND]="rewind",
	 [F_STEREO]="stereo_style"};
	if (item >= CORE_ROW && item < CONTROL_ROW)
		return options_game_key(options_key(item - CORE_ROW));
	return (unsigned)item < sizeof(keys) / sizeof(keys[0]) ? keys[item] : NULL;
}
static bool overridden(settings_ui_t *s, int item)
{
	if (!s->game)
		return false;
	const char *key = override_key(item);
	return key && config_game_differs(key);
}
static const char *preset_key(int item)
{
	if (item >= CORE_ROW && item < CONTROL_ROW) {
		const char *key = options_key(item - CORE_ROW);
		if (!strcmp(key, "pcsx_rearmed_frameskip_type")) return "frameskip";
	#ifdef PSX3D_PS1_OVERCLOCK_PRESETS
		if (!strcmp(key, "pcsx_rearmed_psxclock")) return "psxclock";
#endif
		// Technical options keep the preset key name (core key minus prefix).
		return game_preset_core_value(key) ? key + 13 : "";
	}
	if (item == F_CONTROLLER) return "controller";
	if (item >= CONTROL_ROW && item < CHEAT_ROW) {
		const char *key = input_control_key(item - CONTROL_ROW);
		int slot = input_control_slot(item - CONTROL_ROW) - INPUT_PHYSICAL_N;
		bool stick = key && !strcmp(key, "touch_stick");
		bool touch_mode = game_preset_sets("touch_controls");
		if ((stick || (slot >= 0 && slot < 6)) && touch_mode &&
		    game_capabilities().touch_controls != TOUCH_CONTROLS_AUTO)
			return "touch_controls";
		if (stick) return game_preset_sets("stick") ? "stick" : touch_mode ? "touch_controls" : "stick";
		static const char *const keys[] = {"touch_l2", "touch_r2", "touch_l3", "touch_r3", "touch_x1", "touch_x2"};
		if (slot >= 0 && slot < 6) {
			if (game_preset_sets(keys[slot])) return keys[slot];
			const char *need = slot < 2 ? "l2r2" : slot < 4 ? "l3r3" : slot == 4 ? "fast_forward" : "rewind";
			return game_preset_sets(need) ? need : touch_mode ? "touch_controls" : need;
		}
	}
	return "";
}
static bool preset_row(settings_ui_t *s, int item)
{
	const char *key = preset_key(item);
	if (!s->game || !game_preset_sets(key)) return false;
	// Derived touch defaults follow the effective capability too. A user's
	// capability override is not evidence that the preset supplied the binding.
	if (!strcmp(key, "rewind") && config_rewind_on()) return false;
	if (overridden(s, item)) return false;
	if (item >= CONTROL_ROW && item < CHEAT_ROW) {
		int slot = input_control_slot(item - CONTROL_ROW);
		if (slot >= 0 && input_map_raw(slot) != INPUT_BIND_PRESET) return false;
		const char *key = input_control_key(item - CONTROL_ROW);
		if (key && !strcmp(key, "touch_stick") && g_cfg.touch_stick >= 0) return false;
	}
	return true;
}
/* One short line for the tag: what this game's widescreen is like (NULL: nothing to add) */
static const char *screen_note(void)
{
	int policy = ws_console_policy();
	if (config_ws_fix())
		return policy == WS_TOO_SLOW ? "Widescreen slows this game a lot." : policy != WS_COSTLY ? NULL : "Widescreen can slow this game.";
	return "This game has no widescreen fix.";
}
static __attribute__((noinline,section(".bb_menu.text.ps1_sync_picture")))
void sync_picture(void){if(bb_settings_visible())config_ws_sync();}
static const char *row_value(int item)
{
 if(item>=CATEGORY_ROW)return ">";
 if(item>=CORE_ROW)return options_value(item-CORE_ROW);
 switch(item) {
 case F_CONTROLLER:return config_controller()?"Analog":"Digital";
 case F_SCREEN:return (const char *const[]){"Original","Stretch","Widescreen"}[config_screen_mode()];
 case F_SMOOTH:return g_cfg.smooth?"On":"Off";
 case F_FPS:return (const char *const[]){"Off","FPS","Detailed"}[g_cfg.show_fps];
 case F_STEREO:return g_cfg.stereo_screen?"Screen depth":"Real 3D (experimental)";
 case F_REWIND:return config_rewind_on()?(prelaunch_settings || rewind_active()?"On":"Unavailable"):"Off";
 default:return ">";
 }
}
static __attribute__((noinline, section(".bb_menu.text.start_debug_recording")))
void start_debug_recording(void)
{
 mkdir(BBP_DEV_DIR,0777);
 audio_capture_start();
}

static __attribute__((noinline,section(".bb_menu.text.ps1_reset_recommended")))
void reset_recommended(bool running)
{
 if(!ui_confirm_destructive_action("Reset to recommended?",
    "Remove this game's changes to the Advanced options. Its tested settings apply again; Display, Controls and Saves are kept.",
    "A  Reset to recommended",running) || !bb_settings_visible())return;
 const char *keys[ADVANCED_KEYS];int n=0;
 for(int i=0;i<ADVANCED_KEYS;i++)if(advanced_keys[i]){
  const char *key=options_game_key(advanced_keys[i]);
  keys[n++]=key?strdup(key):NULL;
 }
 config_game_reset_advanced(keys,n);
 for(int i=0;i<n;i++)free((void *)keys[i]);
}

__attribute__((optimize("Os"))) static void change(settings_ui_t *s,int item,int dir)
{
 if(item>=CORE_ROW){options_cycle(item-CORE_ROW,dir);return;}
 if(!s->game && override_key(item))config_user_changed(override_key(item));
 switch(item) {
 case F_CONTROLLER:
  if(s->game)gamecfg_set_int("controller",!config_controller());else g_cfg.controller^=1;
  if(!prelaunch_settings)input_controller_apply(true);
  break;
 case F_RECOMMENDED:reset_recommended(s->game && !prelaunch_settings);break;
 case F_SCREEN:
  if(s->game){int n=config_ws_fix()?3:2;config_game_set_screen((config_screen_mode()+dir+n)%n);sync_picture();}
  else {config_user_changed("stretch");config_user_changed("core.pcsx_rearmed_psx3d_widescreen");config_set_screen_mode((config_screen_mode()+dir+3)%3);}break;
 case F_SMOOTH:g_cfg.smooth^=1;if(s->game)gamecfg_set_int("smooth",g_cfg.smooth);break;
 case F_FPS:
  if(s->game && !prelaunch_settings){statsview_cycle();if(dir<0)statsview_cycle();}
  else g_cfg.show_fps=(g_cfg.show_fps+dir+3)%3;
  if(s->game)gamecfg_set_int("show_fps",g_cfg.show_fps);
  break;
 case F_STEREO:g_cfg.stereo_screen^=1;if(s->game)gamecfg_set_int("stereo_style",g_cfg.stereo_screen);config_sync_stereo();break;
 case F_REWIND:
  gamecfg_set_int("rewind",!config_rewind_on());options_mark_updated();rewind_follow();break;
 case F_RECORD:if(!prelaunch_settings){start_debug_recording();resume_requested=true;}break;
 case F_TONE:if(!prelaunch_settings){audio_test_tone_toggle();resume_requested=true;}break;
 }
}
static bb_settings_context model_context;
/* Button mappings: the shared Controls screen, with the PlayStation's own input and config functions. */
__attribute__((noinline,used)) static void run_bindings(bool game)
{
 static const cd_services services BB_MENU_DATA={
#if defined(__3DS__) || defined(TEST_BUTTON_WRAPPERS)
  .hidden_singles=config_hidden_singles,.open_hotkeys=config_open_control_hotkeys,.map_commit=config_commit_maps,.profile_set=bb_profile_set,.profile_clear=bb_profile_clear,.speed_change=bb_controls_speed_change,.controls_warning=bb_controls_warning,
#endif
  .hotkey_get=bb_settings_hotkey_get,.hotkey_name=input_hotkey_combo_name,
  .map_get=input_map_get,
  .stick_binding=input_stick_binding,.in_game=config_in_game};
 game_preset_options_t c=game_capabilities();
 bb_controls_diagram_request request={.backend=CD_BACKEND_PS1,.new_model=g_new3ds,.services=&services,
  .caps=(c.fast_forward?CD_CAP_FAST_FORWARD:0)|(c.rewind?CD_CAP_REWIND:0)};
#if defined(__3DS__) || defined(TEST_BUTTON_WRAPPERS)
 request.game_key=config_game_key();
 request.controls=&bb_active_controls;
#endif
 bb_controls_screen_open(&request,model_context.running || (game && !prelaunch_settings));
}
#ifdef __3DS__
/* Export the existing child without changing how GCC lays out Settings. */
__asm__(".global ps1_pause_controls\n.set ps1_pause_controls, run_bindings");
#endif
static bool ps1_setting_changed(const char *key)
{
 if(key && !strcmp(key,"screen"))return config_setting_changed("stretch") || config_setting_changed("core.pcsx_rearmed_psx3d_widescreen");
 return config_setting_changed(key);
}
static void ps1_setting_default(const char *key)
{
 if(!key || config_in_game())return;
 if(!strncmp(key,"core.",5))config_core_default(key+5);
 else if(!strcmp(key,"screen")) {
  config_set_screen_mode(config_factory_value("screen"));
  config_user_forget("stretch");config_user_forget("core.pcsx_rearmed_psx3d_widescreen");
 } else if(!strcmp(key,"smooth"))g_cfg.smooth=config_factory_value(key);
 else if(!strcmp(key,"show_fps"))g_cfg.show_fps=config_factory_value(key);
 else if(!strcmp(key,"controller"))g_cfg.controller=config_factory_value(key);
 else if(!strcmp(key,"stereo_style")){g_cfg.stereo_screen=config_factory_value(key);config_sync_stereo();}
 config_user_forget(key);config_save();
}
typedef struct {
 settings_ui_t model;
 int model_items[MAX_ROWS];
 int model_pages[MAX_ROWS];
} ps1_model_buf;
static ps1_model_buf *model_buf;
#define model (model_buf->model)
#define model_items (model_buf->model_items)
#define model_pages (model_buf->model_pages)
/* A running game's rewind follows its setting, as at launch (after a change, Inherit or Reset). Reset used to
   stop it until the next launch: the game ran without rewind's captures, so it looked faster (issue 13). */
static void rewind_follow(void)
{
 if(!model_buf || !model.game || !model_context.running)return;
 if(!config_rewind_on())rewind_stop();
 else if(!rewind_active())rewind_start();
}
static unsigned model_count;
static const char *model_sections[]={"","Picture","Controls","Saves","Speed","", "Cheats","Controls","Troubleshooting"};
static __attribute__((optimize("Os"))) void model_build(void)
{
 model_count=0;
 if(!model_buf)return;
 static const int pages[]={CAT_DISPLAY,CAT_CONTROLS,CAT_SAVES,CAT_ADVANCED,CAT_DEBUG};
 for(unsigned p=0;p<sizeof(pages)/sizeof(*pages);p++) {
  if(pages[p]==CAT_DEBUG && !(g_cfg.debug || settings_ui_debug_capture()))continue;
  build_page(&model,pages[p]);
  for(int i=0;i<model.count && model_count<MAX_ROWS;i++) {
   int item=model.items[i];
   model_items[model_count]=item;model_pages[model_count++]=pages[p];
  }
 }
 /* a running game's Cheats are on its pause card; the shelf's game Settings keep them */
 if(model.game && !model_context.running && model_count<MAX_ROWS){model_items[model_count]=CATEGORY_ROW+CAT_CHEATS;model_pages[model_count++]=CAT_CHEATS;}
}
static bool model_touched;   /* the player changed, cleared or reset something since this page opened */
static BB_MENU_CODE bool ps1_switch_scope(bool system)
{
 extern bool config_edit_system(bool);
 if(!config_edit_system(system))return false;
 model.game=!system;
#if defined(__3DS__) || defined(TEST_BUTTON_WRAPPERS)
 config_open_control_hotkeys(config_game_key());
#endif
 prelaunch_settings=model.game && !model_context.running;
 model_build();
 options_mark_updated();
 sync_picture();
 return true;
}
static __attribute__((noinline)) bool model_open(const bb_settings_context *context)
{
 if(context->scope_switch)*context->scope_switch=ps1_switch_scope;
 if(!model_buf){model_buf=calloc(1,sizeof(*model_buf));if(!model_buf)return false;}
 else memset(model_buf,0,sizeof(*model_buf));
 model_touched=false;resume_requested=false;model_context=*context;model=(settings_ui_t){.game=context->game};prelaunch_settings=context->game && !context->running;
 if(context->game && !context->running) {
  char name[PATH_LEN];
  char serial[10];extern bool ps1_settings_identity(const char *,const char *,char *,size_t,char [10]);
  if(!ps1_settings_identity(context->path,context->key,name,sizeof(name),serial)){free(model_buf);model_buf=NULL;return false;}
  extern void ps1_settings_cheats_begin(const char *);
#if BB_PS1_FOLDERS
  char folder[PATH_LEN];
  bbp_route_result route=ps1_route_for_save(context->path,name,folder,sizeof folder);
  if(route==BBP_ROUTE_BLOCKED){free(model_buf);model_buf=NULL;return false;}
  if(!ps1_settings_bind(name,route==BBP_ROUTE_NEW?folder:NULL)){free(model_buf);model_buf=NULL;return false;}   /* settings and cheats of a moved game */
#endif
  config_game_edit_begin(name);ps1_settings_cheats_begin(name);
  if(serial[0]) {char line[64];snprintf(line,sizeof(line),"CD-ROM ID: %s\n",serial);game_presets_disc_log(line);}
  /* Only serial-wide bundles can be resolved without executing the disc. */
  if(serial[0])ws_load("romfs:/widescreen",serial,0,game_capabilities().widescreen);
  config_ws_sync();
 }
 model_build();
 return true;
}
static BB_MENU_CODE bool model_open_with_bios(const bb_settings_context *context)
{
 /* The shelf key is namespaced for favorites and play history. Saves use the native key. */
 bb_settings_context native=*context;
 if(native.key && !strncmp(native.key,"ps1:",4))native.key+=4;
 if(native.key && !native.key[0])native.key=NULL;
 if(!model_open(&native))return false;
 bb_bios_settings_begin();
 return true;
}
static unsigned model_rows(void){model_build();return model_count;}
/* A row's text is found in the description table by key (bb_text.h): a core option by its own name, the rest by ps1.<name>. */
static const char *model_description(int item)
{
 if(item==CATEGORY_ROW+CAT_BINDINGS)return "ps1.bindings";
 if(item==CATEGORY_ROW+CAT_CHEATS)return "ps1.cheats";
 if(item>=CORE_ROW && item<CONTROL_ROW)return options_key(item-CORE_ROW);
 static const char *const keys[]={
 [F_SCREEN]="ps1.screen",[F_SMOOTH]="ps1.smoothing",[F_FPS]="ps1.fps",[F_CONTROLLER]="ps1.controller",
 [F_REWIND]="ps1.rewind",[F_RECOMMENDED]="ps1.recommended",[F_RECORD]="ps1.record",[F_TONE]="ps1.tone",[F_STEREO]="ps1.stereo"
 };
 return item>=0 && item<F_COUNT?keys[item]:NULL;
}
static __attribute__((noinline)) bool model_read(unsigned index,bb_settings_row *out)
{
 if(index>=model_count)return false;
 int item=model_items[index],page=model_pages[index];
 model.page=page;
 const char *section=model_sections[page];
 if(page==CAT_ADVANCED && item>=CORE_ROW && item<CONTROL_ROW) {
  const char *key=options_key(item-CORE_ROW);
  section=(!strcmp(key,advanced_keys[0]) || !strcmp(key,advanced_keys[1]))?"Speed":"Compatibility";
 }
 if(item==F_RECOMMENDED)section="Compatibility";
 bool action=item>=CATEGORY_ROW || item==F_RECOMMENDED || item==F_RECORD || item==F_TONE;
 const char *key=override_key(item);char corekey[96];
 if(item>=CORE_ROW && item<CONTROL_ROW){snprintf(corekey,sizeof(corekey),"core.%s",options_key(item-CORE_ROW));key=corekey;}
 bool changed=overridden(&model,item);
 /* what applies to a row alone goes on the tag's line: the Advanced page's tested-game notice, a game's widescreen fact */
 const char *note=page==CAT_ADVANCED && item!=F_RECOMMENDED?(!model.game?note_library:game_preset_tested()?note_tested:NULL):item==F_SCREEN && model.game?screen_note():NULL;
 *out=(bb_settings_row){.id=item,.section=section,.label=item>=CATEGORY_ROW?categories[item-CATEGORY_ROW]:item>=CORE_ROW?options_desc(item-CORE_ROW):labels[item],
  .value=item==F_REWIND && !model_context.running?(config_rewind_on()?"On":"Off"):row_value(item),.desc_key=model_description(item),.tag_note=note,.kind=action?BB_ROW_ACTION:BB_ROW_VALUE,
  .source=action?BB_SOURCE_NONE:changed?BB_SOURCE_CHANGED:preset_row(&model,item)?BB_SOURCE_RECOMMENDED:BB_SOURCE_SYSTEM,
  .system_changed=ps1_setting_changed(key),.can_clear=!action && !gamecfg_read_failed(),.advanced=page==CAT_ADVANCED || page==CAT_DEBUG,
  .notice=model.game && gamecfg_read_failed()?UI_SETTINGS_UNAVAILABLE:NULL};
 if(item>=CORE_ROW && item<CONTROL_ROW && options_value_count(item-CORE_ROW)>=4)out->option_count=(uint8_t)(options_value_count(item-CORE_ROW)>UINT8_MAX?UINT8_MAX:options_value_count(item-CORE_ROW));   /* four or more values: A opens the shared picker */
 return true;
}
static const char bios_system_key[] BB_MENU_CONST="core.pcsx_rearmed_bios";
static const char bios_game_key[] BB_MENU_CONST="o.bios";
static BB_MENU_CODE void apply_bios(int value)
{
 if(model.game && gamecfg_read_failed())return;
 model_touched=true;
 gamecfg_batch_begin();
 ps1_bios_store(model.game,value);options_mark_updated();
 config_game_store();
 gamecfg_batch_end();
 model_build();
}
static BB_MENU_CODE void bios_choices(bb_setting_list *list)
{
 bb_bios_choices(BB_BIOS_PS1,ps1_bios_choice(model.game),list);
 list->apply=apply_bios;
}
static BB_MENU_CODE bool model_read_with_bios(unsigned index,bb_settings_row *out)
{
 if(index>=model_count || model_items[index]!=F_BIOS)return model_read(index,out);
 static const char section[] BB_MENU_CONST="Compatibility";
 static const char label[] BB_MENU_CONST="BIOS";
 static const char desc[] BB_MENU_CONST="ps1.bios";
 const char *value=ps1_bios_row_value(model.game);
 bool writable=!gamecfg_read_failed();
 model.page=model_pages[index];
 *out=(bb_settings_row){.id=F_BIOS,.choices=bios_choices,.section=section,.label=label,.value=value,.tag_note=value,.desc_key=desc,
  .kind=BB_ROW_VALUE,.source=model.game && ps1_bios_overridden()?BB_SOURCE_CHANGED:BB_SOURCE_SYSTEM,
  .system_changed=config_setting_changed(bios_system_key),.can_clear=writable,.advanced=true,.describe_long_value=true,
  .notice=model.game && !writable?UI_SETTINGS_UNAVAILABLE:NULL};
 return true;
}
static __attribute__((noinline,section(".bb_menu.text.ps1_refresh_independent"))) bool refresh_independent_row(int id, bb_settings_row *out)
{
 /* Screen, controller and the actions may affect other rows or notices. */
 if(id!=F_SMOOTH && id!=F_FPS && id!=F_STEREO && id!=F_REWIND &&
    (id<CORE_ROW || id>=CONTROL_ROW))return false;
 for(unsigned i=0;i<model_count;i++)if(model_items[i]==id)return model_read(i,out);
 return false;
}
static __attribute__((noinline,section(".bb_menu.text.ps1_model_refresh"))) bool model_refresh_row(int id,bb_settings_row *out)
{
 return refresh_independent_row(id,out);
}
/* A game's choice equal to the value it would have without it is dropped (no Changed mark; a later system change reaches it). */
BB_MENU_CODE static void drop_inherited(int id)
{
 if(id>=CORE_ROW && id<CONTROL_ROW) {
  const char *key=options_key(id-CORE_ROW),*game=options_game_key(key),*stored=game?gamecfg_get(game):NULL;
  if(!stored)return;
  char kept[64];snprintf(kept,sizeof(kept),"%s",stored);
  gamecfg_unset(game);
  const char *without=options_get(key);
  if(!without || strcmp(without,kept))gamecfg_set(game,kept);
  else options_mark_updated();
 } else config_game_drop_inherited(override_key(id));
}
static __attribute__((noinline,section(".bb_menu.text.ps1_store_changed_row")))
void store_changed_row(int id)
{
 if(!bb_settings_visible())return;
 config_game_store();
 if(model.game)drop_inherited(id);
}

static void model_change(int id,int dir)
{
 model_touched=true;
 if(model.game && gamecfg_read_failed() && id!=CATEGORY_ROW+CAT_CHEATS && id!=F_RECORD && id!=F_TONE)return;
 if(id==CATEGORY_ROW+CAT_BINDINGS)run_bindings(model.game);
 else if(id==CATEGORY_ROW+CAT_CHEATS) {extern const bb_cheat_ops bb_legacy_cheats;bb_cheats_ui(&bb_legacy_cheats,model_context.running);}
 else {
  gamecfg_batch_begin();
  if(id==F_CONTROLLER && model.game && !model_context.running){gamecfg_set_int("controller",!config_controller());options_mark_updated();}
  else if(id==F_REWIND && !model_context.running){gamecfg_set_int("rewind",!config_rewind_on());options_mark_updated();}
  else change(&model,id,dir);
  store_changed_row(id);
  gamecfg_batch_end();   /* the press's changes (the value, the fields, an inherited choice dropped) are one write of games/<game>.ini */
 }
}
static __attribute__((noinline)) void model_clear(int id)
{
 model_touched=true;
 if(model.game && gamecfg_read_failed())return;
 if(model.game) {if(override_key(id))config_game_clear(override_key(id));rewind_follow();}
 else {
  char key[96];const char *k=override_key(id);
  if(id>=CORE_ROW && id<CONTROL_ROW){snprintf(key,sizeof(key),"core.%s",options_key(id-CORE_ROW));k=key;}
  ps1_setting_default(k);
 }
 sync_picture();
}
static BB_MENU_CODE void model_change_with_bios(int id,int dir)
{
 if(id!=F_BIOS){model_change(id,dir);return;}
 apply_bios(bb_bios_step(BB_BIOS_PS1,ps1_bios_choice(model.game),dir));
}
static BB_MENU_CODE void model_clear_with_bios(int id)
{
 if(id!=F_BIOS){model_clear(id);return;}
 model_touched=true;
 if(model.game){
  if(gamecfg_read_failed())return;
  config_game_clear(bios_game_key);
 } else if(!config_in_game()){
  config_core_default(bios_system_key+5);
  config_user_forget(bios_system_key);
  config_save();
 }
 sync_picture();model_build();
}
void ps1_settings_controls_reset(void)
{
 int hotkeys[INPUT_HOTKEY_N];bool intent[INPUT_HOTKEY_N];char *exceptions[INPUT_HOTKEY_N];
 for(int i=0;i<INPUT_HOTKEY_N;i++) {
  hotkeys[i]=input_hotkey_get(i);intent[i]=config_setting_changed(input_hotkey_key_name(i));
  const char *v=config_in_game()?gamecfg_get(input_hotkey_key_name(i)):NULL;
  exceptions[i]=v?strdup(v):NULL;
 }
 config_controls_defaults();
 for(int i=0;i<INPUT_HOTKEY_N;i++) {
  input_hotkey_set(i,hotkeys[i]);
  if(intent[i])config_user_changed(input_hotkey_key_name(i));
 }
 input_touch_reset();config_controls_save();
 /* Saving mappings must not migrate/delete legacy shortcut exceptions. */
 for(int i=0;i<INPUT_HOTKEY_N;i++)if(exceptions[i]) {
  gamecfg_set(input_hotkey_key_name(i),exceptions[i]);free(exceptions[i]);
 }
 config_save();
}
static void model_reset(bb_settings_reset scope)
{
 if(!model_buf)return;
 model_touched=true;
 if(model.game && gamecfg_read_failed() && scope!=BB_RESET_SCOPE)return;
 if(scope==BB_RESET_CONTROLS)ps1_settings_controls_reset();
 else if(scope==BB_RESET_RECOMMENDED)change(&model,F_RECOMMENDED,1);
 else if(model.game){if(config_game_reset())rewind_follow();}
 else config_reset_defaults();
}
static bb_settings_reset_mode model_reset_mode(void)
{
 if(!model_buf || !model.game || !gamecfg_read_failed())return BB_RESET_NORMAL;
 return gamecfg_can_start_over()?BB_RESET_RECOVER:BB_RESET_BLOCKED;
}
static bool model_resume_requested(void){return resume_requested;}
static void model_close(void)
{
 if(model_touched)config_game_store();   /* opening a page and leaving it writes nothing */
 if(model_context.game && !model_context.running){extern void ps1_settings_cheats_end(void);ps1_settings_cheats_end();config_game_end();game_presets_reset();}
 config_save();prelaunch_settings=false;
 free(model_buf);model_buf=NULL;model_count=0;
}
static BB_MENU_CODE const char *model_option_name(int id,unsigned index){return id>=CORE_ROW && id<CONTROL_ROW?options_choice(id-CORE_ROW,(int)index):NULL;}
#ifdef BB_HOME_IMAGE_BUILD
bool ps1_settings_ui_open(const bb_settings_context *context){return model_open_with_bios(context);}
unsigned ps1_settings_ui_rows(void){return model_rows();}
bool ps1_settings_ui_read(unsigned index,bb_settings_row *out){return model_buf && model_read_with_bios(index,out);}
void ps1_settings_ui_change(int id,int dir){if(model_buf)model_change_with_bios(id,dir);}
void ps1_settings_ui_clear(int id){if(model_buf)model_clear_with_bios(id);}
void ps1_settings_ui_reset(bb_settings_reset scope){model_reset(scope);}
void ps1_settings_ui_close(void){model_close();}
bool ps1_settings_ui_resume_requested(void){return model_resume_requested();}
bb_settings_reset_mode ps1_settings_ui_reset_mode(void){return model_reset_mode();}
bool ps1_settings_ui_refresh_row(int id,bb_settings_row *out){return model_buf && model_refresh_row(id,out);}
const char *ps1_settings_ui_option_name(int id,unsigned index){return model_option_name(id,index);}
#else
const bb_settings_ops bb_ps1_settings={model_open_with_bios,model_rows,model_read_with_bios,model_change_with_bios,model_clear_with_bios,model_reset,model_close,model_resume_requested,model_reset_mode,model_refresh_row,.option_name=model_option_name};
#endif
