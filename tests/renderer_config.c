// Exercise the production config and option code through the host SDK shim.
#include <string.h>
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "settings_ui.h"
#include "core_options.h"
#include "platform_video.h"
#include "dev_switches.h"
#include "cheat_codes.h"
#include "app_input.h"
#include "presets.h"
#include "app_main.h"
#include <stdint.h>
bool bb_save_settle_timeout(uint64_t timeout) { (void)timeout; return true; }   /* gamecfg.c: its writes run at once here */
#include "bb_controls.h"
#include "bb_settings.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool g_new3ds, sw_o3ds, sw_nosputhread, sw_nogputhread, sw_noskip, sw_fs1, sw_fs3;
int g_syscore_pct;
char sw_cdra[8], sw_clock[8], sw_opt[8][48];
void log_printf(const char *fmt, ...) { (void)fmt; }
/* the settings file's writer thread: here, at once */
void bb_later(int kind, void (*fn)(void *), void *arg) { (void)kind; fn(arg); }
bool bb_later_try(int kind,void (*fn)(void *),void *arg){bb_later(kind,fn,arg);return true;}
void bb_save_settle(void) {}
static int maps[INPUT_REMAP_N], hotkeys[INPUT_HOTKEY_N];
static unsigned config_writes;
static const char *const pairs[] = {"off", "SELECT+R", "X", "Y", "SELECT+L"};

int __real_rename(const char *from, const char *to);
int __wrap_rename(const char *from, const char *to)
{
 int result = __real_rename(from,to);
 if (!result && !strcmp(from,PSX3D_CONFIG ".tmp") && !strcmp(to,PSX3D_CONFIG))
  config_writes++;
 return result;
}

const bb_system_t *bb_system_by_id(const char *id)
{
 static const bb_system_t gb = {.controls=true,.fast_forward=true,.rewind=true};
 return !strcmp(id,"gb") ? &gb : NULL;
}

void input_map_reset(void) { memset(maps, 0, sizeof(maps)); }
int input_map_raw(int i) { return maps[i]; }
int input_map_factory(int i) { (void)i; return 0; }
void input_map_set(int i,int v) { maps[i]=v; }
const char *input_map_key_name(int i) { static char key[16]; snprintf(key,sizeof(key),"test%d",i); return key; }
int input_hotkey_factory(int i) { return i ? 4 : 1; }
int input_hotkey_get(int i) { return hotkeys[i]; }
void input_hotkey_set(int i,int v) { hotkeys[i]=v; }
void input_hotkey_load(int i,const char *v)
{
 for (unsigned j=0;j<sizeof(pairs)/sizeof(*pairs);j++)
  if (!strcmp(v,pairs[j])) { hotkeys[i]=j; return; }
}
void input_hotkey_cycle(int i,int dir) { hotkeys[i]=(hotkeys[i]+5+dir)%5; }
u32 input_hotkey_mask(int i)
{
 static const u32 masks[]={0,(1u<<9)|(1u<<5),1u<<2,1u<<3,(1u<<9)|(1u<<4)};
 return masks[hotkeys[i]];
}
bool ps1_3d_available(void) { return g_new3ds; }
const char *input_hotkey_key_name(int i) { return i ? "hotkey_rewind" : "hotkey_ff"; }
const char *input_hotkey_combo_name(int i) { return pairs[i]; }
void input_touch_begin(void) {}
void input_touch_reset(void) {}
/* This fixture tests renderer persistence, not adapter binding provenance. */
void control_bindings_snapshot(void) {}
void ws_policy_override(bool on) { (void)on; }
bool ws_available(void) { return false; }
int ws_console_policy(void) { return -1; }
bool cheats_widescreen(bool on) { (void)on; return false; }
void cheats_disc_changed(void) {}
bool renderer_is_gpu(void) { return true; }
bool settings_ui_debug_capture(void) { return false; }
const char *input_control_key(int row) { (void)row;return NULL; }

static void file(const char *path, const char *text)
{
	FILE *f = fopen(path, "w");
	assert(f);
	fputs(text, f);
	fclose(f);
}

static void shared_hotkey_writes(void)
{
 bb_controls controls;
 uint32_t keys[BB_CONTROL_BUTTONS];
 for (unsigned i=0;i<BB_CONTROL_BUTTONS;i++) keys[i]=1u<<i;
 file(PSX3D_CONFIG,"hotkey_ff=SELECT+R\nhotkey_rewind=SELECT+L\n");
 file(PSX3D_DIR "/games/test.ini","hotkey_ff=off\n");
 config_load();
 config_game_begin("test");
 assert(input_hotkey_get(0)==0 && bb_settings_hotkey_get(0)==1);
 bb_controls_open(&controls,"gb","test",BB_OLD,keys,false);
 assert(bb_controls_hotkey(&controls,BB_CONTROL_PAUSE)==keys[2]);  /* X is taken, so Faster must skip to Y. */

 config_writes=0;
 assert(bb_controls_change(&controls,BB_CONTROL_FF_ROW,1));
 assert(config_writes==1 && input_hotkey_get(0)==0 && bb_settings_hotkey_get(0)==3);

 assert(bb_controls_clear(&controls,BB_CONTROL_FF_ROW));
 assert(config_writes==2 && input_hotkey_get(0)==0 && bb_settings_hotkey_get(0)==1);
 assert(bb_controls_change(&controls,BB_CONTROL_REWIND_ROW,-1));
 assert(config_writes==3 && input_hotkey_get(1)==3);
 config_game_end();
 config_load();
 assert(input_hotkey_get(0)==1 && input_hotkey_get(1)==3);
 puts("PASS: Game Boy shared key edits commit config.ini once and preserve game exceptions");
}

int main(void)
{
 defaults_init(PSX3D_DEFAULTS);   // the real defaults.ini (docs/settings.md)
 for(int model=0;model<2;model++) {
  g_new3ds=model;
  file(PSX3D_CONFIG,"renderer=sw\nstereo=2\nhalf3d=1\ncore.pcsx_rearmed_gpu_unai_fast_lighting=enabled\n");
  config_load();
  // New 3DS default 3D style is Screen depth (mode 1); stereo_style=0 picks Real 3D (mode 2).
  assert(g_cfg.stereo==(model?1:0));
  file(PSX3D_CONFIG,"stereo_style=0\n");
  config_load();
  assert(g_cfg.stereo==(model?2:0));
  struct retro_variable vars[]={
   {"psx3d_renderer","Renderer; Software|GPU"},
   {"pcsx_rearmed_gpu_unai_fast_lighting","Light; disabled|enabled"},
   {"example","Example; first|second"},{NULL,NULL}};
  options_register(vars);
  assert(options_count()==1 && !strcmp(options_key(0),"example"));
  assert(options_get("pcsx_rearmed_gpu_unai_fast_lighting")==NULL);
  // Real 3D asks the core for GTE depths on the New 3DS only.
  config_set_stereo_active(true);
  assert(!strcmp(options_get("pcsx_rearmed_psx3d_stereo"),model?"enabled":"disabled"));
  config_set_stereo_active(false);
  assert(!strcmp(options_get("pcsx_rearmed_psx3d_stereo"),"disabled"));
  file(PSX3D_DIR "/games/test.ini","renderer=sw\ncore.pcsx_rearmed_gpu_unai_lighting=disabled\n");
  config_game_begin("test");
  assert(!strcmp(options_get("example"),"first"));
  config_game_end(); config_save(); config_load();
  assert(g_cfg.stereo==(model?2:0));
  // Dithering is forced on both consoles (docs/settings.md): a saved choice is ignored.
  file(PSX3D_CONFIG,"renderer=gpu\n");
  config_load();
  struct retro_variable dither[]={{"pcsx_rearmed_dithering","Dithering; disabled|enabled|force"},{NULL,NULL}};
  options_register(dither);
  assert(!strcmp(options_get("pcsx_rearmed_dithering"),"enabled"));
  file(PSX3D_CONFIG,"renderer=gpu\ncore.pcsx_rearmed_dithering=disabled\n");
  config_load();
  assert(!strcmp(options_get("pcsx_rearmed_dithering"),"enabled"));
 }
 shared_hotkey_writes();
 puts("PASS: legacy renderer/unai configs ignored; GPU-only options; 3D follows the console (no setting); dithering forced");
}
