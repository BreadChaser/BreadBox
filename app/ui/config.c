#include "bb_writers.h"
#include "bb_save.h"
#include "app_policy.h"
// Settings file: sdmc:/3ds/BreadBox/config.ini
//   lines "name=value" set frontend settings,
//   lines "core.<option>=value" override PCSX-ReARMed core options.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <stddef.h>
#include <stdint.h>
#include "safefile.h"
#include "theme.h"
#include "bb_settings.h"
#include "bb_system.h"
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "config_write.h"
#include "config_customize.h"
#include "bb_smallheap.h"
#include "whatsnew.h"
#include "cold_code.h"
#include "core_options.h"
#include "dev_switches.h"
#include "gamecfg.h"
#include "cheat_codes.h"
#include "app_input.h"
#include "presets.h"
#include "hand_styles.h"
#include "games_dir.h"
#include "app_main.h"
#include "control_model.h"
#include "control_record.h"
#include "touch_buttons.h"
#include "widescreen.h"
#include "audio_resample.h"
#include "system_3d.h"

#define MAX_OVERRIDES 128
static const char seen_key[] __attribute__((section(".gnu.linkonce.r.bb_seen_key"))) = "seen_version";
static const char seen_format[] __attribute__((section(".gnu.linkonce.r.bb_seen_format"))) = "seen_version=%s\n";

psx3d_config g_cfg;
char config_seen_version[BB_SEEN_VERSION_CAP];

/* Player overrides for the bottom-screen action rail (-1 = follow theme pack default). */
static int rail_side_pref BB_MENU_DATA = -1;
static int rail_labels_pref BB_MENU_DATA = -1;
static int button_style_pref BB_MENU_DATA = -1;
static int paper_style_pref BB_MENU_DATA = -1;   /* Customize > Paper: -1 Theme, 0 Notebook, 1 Blue grid, 2 Black sketchbook, 3 Green ledger */
static const char *const paper_style_names[] = { "notebook", "blue-grid", "black-sketchbook", "green-ledger" };
static int system_dim BB_MENU_DATA = 0;
static int auto_dim_pref BB_MENU_DATA = -1;
static int audio_boost_pref BB_MENU_DATA = 0;

static struct { char *key, *value; } ovr[MAX_OVERRIDES];
static int novr;

// Presence is intent. Legacy dense files cannot distinguish a deliberate default
// from an automatic write: preserve every loaded key, including default values.
// New files record only settings changed by the player (or changed from factory).
static char user_keys[256][64];
static int nuser;
static bool user_has(const char *key)
{
	for (int i = 0; i < nuser; i++) if (!strcmp(user_keys[i], key)) return true;
	return false;
}
void config_user_changed(const char *key)
{
	if (key && !user_has(key) && nuser < 256) snprintf(user_keys[nuser++], 64, "%s", key);
}
static void user_forget(const char *key)
{
	for (int i = 0; i < nuser; i++) if (!strcmp(user_keys[i], key)) {
		memmove(user_keys[i], user_keys[i+1], (--nuser-i) * sizeof(user_keys[0])); return;
	}
}
void config_set_user_core_override(const char *key, const char *value)
{
	char name[64]; snprintf(name, sizeof(name), "core.%s", key);
	config_user_changed(name);
	config_set_core_override(key, value);
}

// While a game runs its own screen mode is in effect; config.ini keeps the
// default for games that don't have one (see config_game_begin).
static unsigned map_singles BB_LATE_BSS;
static const int *pending_maps BB_LATE_BSS;
static unsigned pending_restore BB_LATE_BSS;
static bool in_game;
bool config_in_game(void) { return in_game; }
static int default_screen;
static int default_maps[INPUT_REMAP_N], default_touch_stick;
static int default_hotkeys[INPUT_HOTKEY_N];
static int default_controller;   // the all-games Controller choice
#define WS_KEY "pcsx_rearmed_psx3d_widescreen"
#define WS_Q16 "52429"   // 0.8 in 16.16 fixed point (config_set_widescreen)

// Frontend settings a game keeps for itself when changed in its menu
// (games/<game>.ini retains explicit choices, including values equal to defaults).
static int *const game_fields[] = { &g_cfg.smooth, &g_cfg.show_fps, &g_cfg.stereo_screen };
static const char *const game_field_keys[] = { "smooth", "show_fps", "stereo_style" };
#define GAME_FIELDS 3
static int default_fields[GAME_FIELDS];
BB_MENU_CODE static void game_fields_store(void)
{
	for (int i = 0; i < GAME_FIELDS; i++) {
		if (*game_fields[i] == default_fields[i]) gamecfg_unset(game_field_keys[i]);   /* the system's value again: no exception kept */
		else gamecfg_set_int(game_field_keys[i], *game_fields[i]);
	}
}
void config_game_store(void)
{
	if (in_game)
		game_fields_store();
}
static void game_fields_restore(void)
{
	for (int i = 0; i < GAME_FIELDS; i++) *game_fields[i] = default_fields[i];
	config_sync_stereo();
	input_touch_reset();
}

// Starting values per console come from defaults.ini (docs/settings.md).
static int factory(const char *key)
{
	static const char *const words[][2] = {
		{ "smooth", "off|on" }, { "show_fps", "off|fps|detailed" }, { "stereo", "off|screen|real" }, { "stereo_style", "real|screen" },
		{ "sounds", "off|on" }, { "music", "off|on" },
		{ "screen", "original|stretch|widescreen" }, { "controller", "digital|analog" }, { "rewind", "off|on" },
	};
	for (size_t i = 0; i < sizeof(words) / sizeof(words[0]); i++)
		if (!strcmp(words[i][0], key))
			return defaults_word(key, words[i][1], 0);
	return 0;
}
// Retired settings: their saved values are ignored and never written again.
static bool retired(const char *k)
{
	return !strcmp(k, "show_all_settings") || !strcmp(k, "audio_stretch") || !strcmp(k, "fast_forward") || !strcmp(k, "theme_room") ||
	       !strcmp(k, "last_title") || !strcmp(k, "library_view") ||   // the 2D library's selection and Sort view
	       !strcmp(k, "stereo") || !strcmp(k, "sounds") || !strcmp(k, "music") ||
	       !strcmp(k, "core.pcsx_rearmed_psx3d_stereo") || !strcmp(k, "core.preset_fast_forward") || !strcmp(k, "core.psx3d_auto_floor");
}
// A core option fixed in defaults.ini: no player value is kept for it.
static bool forced_core(const char *key)
{
	bool forced;
	defaults_core(key, &forced);
	return forced;
}

static void clear_overrides(void)
{
	for (int i = 0; i < novr; i++) {
		free(ovr[i].key);
		free(ovr[i].value);
	}
	novr = 0;
}

// BreadBox starts in the Day room.
#define THEME_FACTORY() theme_default()

bool bb_games_dir_gone;
char bb_unreadable_dir[PATH_LEN];
bool bb_games_dir_session;

const char *const hand_skin_id[HAND_SKINS] = { "light", "medium", "dark", "deep" };
const char *const hand_skin_name[HAND_SKINS] = { "Light", "Medium", "Dark", "Deep" };
const char *const hand_glove_id[HAND_GLOVES] = { "none", "knit", "leather", "fingerless", "work", "mittens" };
const char *const hand_glove_name[HAND_GLOVES] = { "No gloves", "Knit", "Leather", "Fingerless", "Work gloves", "Mittens" };

static void hands_defaults(void)
{
 g_cfg.hand_skin=1;g_cfg.hand_glove=0;
}
static void set_defaults(void)
{
	memset(&g_cfg, 0, sizeof(g_cfg));
	strcpy(g_cfg.last_dir, "sdmc:/");
	g_cfg.smooth = factory("smooth");
	theme_select(THEME_FACTORY());
	hands_defaults();
	rail_side_pref = -1;
	rail_labels_pref = -1;
	button_style_pref = -1;
	config_customize_clear();
	paper_style_pref = -1;
	system_dim = 0;
	auto_dim_pref = -1;
	audio_boost_pref = 0;
	g_cfg.show_fps = factory("show_fps");
	g_cfg.stereo = factory("stereo");
	g_cfg.stereo_screen = factory("stereo_style");
	g_cfg.sounds = factory("sounds");
	g_cfg.music = factory("music");
	g_cfg.stretch = factory("screen") == 1;
	g_cfg.controller = factory("controller");
	g_cfg.bottom_off = 0;
	// Forced on (defaults.ini): only used when sound runs low.
	g_cfg.audio_stretch = defaults_word("audio_stretch", "off|on", 1) ? AUDIO_STRETCH_MAX : 0;
	g_cfg.touch_stick = -1;
	input_map_reset();
	if (factory("screen") == 2)
		config_set_core_override(WS_KEY, WS_Q16);
}

static char *trim(char *s)
{
	while (*s == ' ' || *s == '\t')
		s++;
	char *e = s + strlen(s);
	while (e > s && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '\t'))
		*--e = 0;
	return s;
}

static void config_forget_written(void);
static void config_remember_loaded(void);
static void config_set_override(const char *key,const char *value,bool *stored);
int config_welcome = -1;
/* Keep player settings reads bounded; the one-time legacy import has a tighter limit. */
#define CONFIG_FILE_MAX (1024 * 1024)
#define CONFIG_IMPORT_MAX (64 * 1024)
#define CONFIG_LINES_MAX 8192
static BB_MENU_CODE uint64_t config_hash(uint64_t h, const char *p, size_t n)
{
	for (size_t i = 0; i < n; i++) h = (h ^ (unsigned char)p[i]) * 0x100000001b3ull;   /* FNV-1a, 64 bits */
	return h;
}
#define CONFIG_HASH_SEED 0xcbf29ce484222325ull
/* config_parse's running hash of the bytes it read; false when a line was cut (an overlong line): not the same text then */
static uint64_t config_read_hash BB_LATE_BSS;
static size_t config_read_length BB_LATE_BSS;
static bool config_read_whole BB_LATE_BSS;

/* Native settings and the legacy import share this parser; the import also has a tighter byte limit.
 * A PSX3D core option comes over only when it is one of the core's options with one of its values
 * (options_core_list, loaded by config_import_psx3d), or the widescreen switch BreadBox keeps
 * there. Every other line is read as BreadBox reads its own. */
static bool importable(const char *k, const char *v)
{
	if (strncmp(k, "core.", 5))
		return true;
	k += 5;
	if (!strcmp(k, WS_KEY))
		return !strcmp(v, "0") || !strcmp(v, WS_Q16);
	return options_supported(k, v);
}

/* Stage complete key/value records before applying anything to live settings. */
typedef struct config_entry {
 struct config_entry *next;
 size_t value;
 char text[];
} config_entry;
static bool config_apply_entry(const char *k,const char *v,bool import)
{
	if (!strcmp(k, seen_key)) {
		if (!import && strlen(v) < sizeof(config_seen_version)) snprintf(config_seen_version, sizeof(config_seen_version), "%s", v);
		return true;
	}
	if (!strcmp(k, "welcome")) {   // the first-launch welcome's flag (welcome.c): not a setting
		if (!import) config_welcome = atoi(v) ? 1 : 0;
		return true;
	}
	if (!strcmp(k,"settings_format"))return true;
	if (!strcmp(k,"map_singles")) { map_singles=atoi(v); return true; }
	if (strcmp(k, "touch_slots")) config_user_changed(k);

	if (strncmp(k, "core.", 5) == 0) {
		bool stored;
		config_set_override(k + 5,v,&stored);
		return stored;
	}
	else if (strncmp(k, "map_", 4) == 0) {
		for (int i = 0; i < INPUT_REMAP_N; i++)
			if (!strcmp(k + 4, input_map_key_name(i))) {
				// Dense legacy files do not record intent. Preserve every
				// represented binding, even an old factory-valued choice.
				input_map_set(i, atoi(v));
			}
	} else if (strcmp(k, "hotkey_ff") == 0)
		input_hotkey_load(0, v);
	else if (strcmp(k, "hotkey_rewind") == 0)
		input_hotkey_load(1, v);
	else if (strcmp(k, "touch_stick") == 0)
		g_cfg.touch_stick = atoi(v);
	else if (strcmp(k, "last_dir") == 0)
		snprintf(g_cfg.last_dir, sizeof(g_cfg.last_dir), "%s", v);
	else if (strcmp(k, "games_dir") == 0)
		snprintf(g_cfg.games_dir, sizeof(g_cfg.games_dir), "%s", v);
	else if (strcmp(k, "last_game") == 0)
		snprintf(g_cfg.last_game, sizeof(g_cfg.last_game), "%s", v);
	else if (strcmp(k, "last_game_save") == 0)
		snprintf(g_cfg.last_game_save, sizeof(g_cfg.last_game_save), "%s", v);
	else if (strcmp(k, "last_game_state") == 0)
		snprintf(g_cfg.last_game_state, sizeof(g_cfg.last_game_state), "%s", v);
	else if (strcmp(k, "last_game_path") == 0)
		snprintf(g_cfg.last_game_path, sizeof(g_cfg.last_game_path), "%s", v);
	else if (strcmp(k, "stretch") == 0)
		g_cfg.stretch = atoi(v) != 0;
	else if (strcmp(k, "controller") == 0)
		g_cfg.controller = atoi(v) == 1;
	else if (strcmp(k, "debug") == 0)
		g_cfg.debug = atoi(v) != 0;
	else if (strcmp(k, "smooth") == 0)
		g_cfg.smooth = atoi(v) != 0;
	else if (strcmp(k, "stereo_style") == 0)
		g_cfg.stereo_screen = atoi(v) == 1;
	else if (strcmp(k, "show_fps") == 0)
		g_cfg.show_fps = atoi(v) >= 0 && atoi(v) <= 2 ? atoi(v) : 0;
	else if (!strcmp(k, "hand_skin") || !strcmp(k, "hand_gloves")) {
		bool skin = k[5] == 's';
		for (int i = 0; i < (skin ? HAND_SKINS : HAND_GLOVES); i++)
			if (!strcmp(v, skin ? hand_skin_id[i] : hand_glove_id[i])) *(skin ? &g_cfg.hand_skin : &g_cfg.hand_glove) = i;
	}
	else if (strcmp(k, "theme") == 0) {
		g_cfg.theme = theme_from_saved_id(v);   // a room style; retired themes (rustic-room, dark, ...) are Day
	}
	else if (strcmp(k, "action_rail_side") == 0) {
		if (!strcmp(v, "left") || !strcmp(v, "0")) rail_side_pref = 0;
		else if (!strcmp(v, "right") || !strcmp(v, "1")) rail_side_pref = 1;
		else rail_side_pref = -1;
	}
	else if (strcmp(k, "action_rail_labels") == 0) {
		if (!strcmp(v, "0") || !strcmp(v, "off") || !strcmp(v, "false")) rail_labels_pref = 0;
		else if (!strcmp(v, "1") || !strcmp(v, "on") || !strcmp(v, "true")) rail_labels_pref = 1;
		else rail_labels_pref = -1;
	}
	else if (strcmp(k, "action_rail_style") == 0) {
		if (!strcmp(v, "hand") || !strcmp(v, "sketch") || !strcmp(v, "0")) button_style_pref = 0;
		else if (!strcmp(v, "clean") || !strcmp(v, "1")) button_style_pref = 1;
		else button_style_pref = -1;
	}
	else if (config_customize_parse(k, v)) { /* Customize > Font / Icons (config_customize.c) */ }
	else if (strcmp(k, "paper_style") == 0) {
		paper_style_pref = -1;
		for (int i = 0; i < 4; i++)
			if (!strcmp(v, paper_style_names[i]) || (v[0] == '0' + i && !v[1])) paper_style_pref = i;
	}
	else if (!strcmp(k,"system_auto_dim_bottom")) system_dim=atoi(v)==1?1:atoi(v)==2?2:0;
	else if (strcmp(k, "auto_dim_bottom") == 0) {
		if (!strcmp(v, "0") || !strcmp(v, "off") || !strcmp(v, "false")) auto_dim_pref = 0;
		else if (!strcmp(v, "1") || !strcmp(v, "on") || !strcmp(v, "true")) auto_dim_pref = 1;
		else auto_dim_pref = -1;
	}
	else if (strcmp(k, "audio_boost") == 0) {
		if (!strcmp(v, "1") || !strcmp(v, "3db") || !strcmp(v, "+3dB")) audio_boost_pref = 1;
		else if (!strcmp(v, "2") || !strcmp(v, "6db") || !strcmp(v, "+6dB")) audio_boost_pref = 2;
		else if (!strcmp(v, "3") || !strcmp(v, "9db") || !strcmp(v, "+9dB")) audio_boost_pref = 3;
		else if (!strcmp(v, "4") || !strcmp(v, "12db") || !strcmp(v, "+12dB")) audio_boost_pref = 4;
		else audio_boost_pref = 0;
	}
	return true;
}

static bool config_entries_finish(config_entry *entry,bool apply,bool import)
{
 bool ok=true;
 while(entry){
  config_entry *next=entry->next;
  if(apply && ok)ok=config_apply_entry(entry->text,entry->text+entry->value,import);
  free(entry);
  entry=next;
 }
 return ok;
}

/* A read, close or allocation failure publishes none of the parsed records.
 * Only the legacy import has a file-wide limit. */
static config_result config_parse(FILE *f, bool import, config_entry **entries)
{
 char line[PATH_LEN + 64];
 unsigned lines=0, skipped=0;
 size_t bytes=0;
 config_entry **tail=entries;
 bool complete=true;
 if(!import){config_read_hash=CONFIG_HASH_SEED;config_read_length=0;config_read_whole=true;}
 while(complete && fgets(line,sizeof(line),f)){
  size_t len=strlen(line);
  if(!import){   /* what config_save compares an unchanged exit against, made here: no second read of the card */
   if(!len || (len==sizeof(line)-1 && line[len-1]!='\n'))config_read_whole=false;
   config_read_hash=config_hash(config_read_hash,line,len);config_read_length+=len;
  }
  if(++lines>CONFIG_LINES_MAX || (import && (bytes+=len)>CONFIG_IMPORT_MAX)){complete=false;break;}
  if(len==sizeof(line)-1 && line[len-1]!='\n'){
   int c=fgetc(f);
   if(import && c!=EOF && ++bytes>CONFIG_IMPORT_MAX){complete=false;break;}
   if(c!=EOF && c!='\n'){
    skipped++;
    while((c=fgetc(f))!=EOF){
     if(import && ++bytes>CONFIG_IMPORT_MAX){complete=false;break;}
     if(c=='\n')break;
    }
    continue;
   }
  }
  if(!import && !strncmp(line,"map_",4) && (!len || line[len-1]!='\n')){complete=false;break;}
  char *k=trim(line),*eq=strchr(k,'=');
  if(*k=='#' || *k==';' || !eq)continue;
  *eq=0;
  char *v=trim(eq+1);
  k=trim(k);
  if(!import && !control_record_valid(k,v)){complete=false;break;}
  if(retired(k) || (!strncmp(k,"core.",5) && forced_core(k+5)) || (import && !importable(k,v)))continue;
  size_t key_size=strlen(k)+1,value_size=strlen(v)+1;
  config_entry *entry=malloc(sizeof(*entry)+key_size+value_size);
  if(!entry){complete=false;break;}
  entry->next=NULL;entry->value=key_size;
  memcpy(entry->text,k,key_size);
  memcpy(entry->text+key_size,v,value_size);
  *tail=entry;tail=&entry->next;
 }
 complete=complete && feof(f) && !ferror(f);
 if(fclose(f))complete=false;
 if(skipped)log_printf("config: skipped %u overlong settings line(s)\n",skipped);
 return complete?CONFIG_READ:CONFIG_PARTIAL;
}

/* The menu choice already has the right meaning. Retire the old play-only
 * override without turning an inherited theme default into an explicit choice. */
static void migrate_touch_side(void)
{
 if(bbp_family_blocked(true))return;
 const char *marker=bbp_touch_side_marker();
 FILE *f=fopen(marker,"r");if(f){fclose(f);return;}
 if(user_has("touch_click_left") && !config_save_sync())return;
 mkdir(bbp_settings_dir(),0777);f=safe_begin(marker);
 if(f){fputs("1\n",f);safe_finish(f,marker,true);}
}

static config_result config_status = CONFIG_UNREADABLE;

static void config_defaults_for_load(void)
{
 clear_overrides();
 nuser=0;map_singles=0;
 set_defaults();
 config_welcome=-1;
 config_seen_version[0]=0;
}

#if BB_PROGRESS_PATHS
static BB_MENU_CODE config_result config_read_at(const char *path, config_entry **entries)
{
 char bak[SAFE_PATH_CAP], tmp[SAFE_PATH_CAP];
 if(snprintf(bak,sizeof bak,"%s.bak",path)>=(int)sizeof bak || snprintf(tmp,sizeof tmp,"%s.tmp",path)>=(int)sizeof tmp)
  return CONFIG_UNREADABLE;
 safe_text_result_t checked=safe_text_recover_prepare(path,CONFIG_FILE_MAX);
 FILE *f=checked==SAFE_TEXT_READY?fopen(path,"r"):NULL;
 if(f)return config_parse(f,false,entries);
 if(checked!=SAFE_TEXT_MISSING && checked!=SAFE_TEXT_PARKED)return CONFIG_UNREADABLE;

 checked=safe_text_recover_prepare(bak,CONFIG_FILE_MAX);
 f=checked==SAFE_TEXT_READY?fopen(bak,"r"):NULL;
 if(!f){
  if(checked!=SAFE_TEXT_MISSING && checked!=SAFE_TEXT_PARKED)return CONFIG_UNREADABLE;
  safe_name_t temp=safe_name(tmp,NULL);
  return temp==SAFE_NAME_ABSENT?CONFIG_MISSING:temp==SAFE_NAME_PRESENT?CONFIG_PARTIAL:CONFIG_UNREADABLE;
 }
 config_result result=config_parse(f,false,entries);
 /* Text .tmp may be incomplete. Restore only the fully read backup, and
  * leave its original name on any failure. */
 if(result==CONFIG_READ &&
    (safe_name(path,NULL)!=SAFE_NAME_ABSENT || rename(bak,path)))
  result=CONFIG_UNREADABLE;
 return result;
}
static BB_MENU_CODE bool config_any_at(const char *path, bool require_stat)
{
 static const char *const suffix[] = {"", ".bak", ".tmp"};
 char name[SAFE_PATH_CAP];
 for(unsigned i=0;i<3;i++){
  if(snprintf(name,sizeof name,"%s%s",path,suffix[i])>=(int)sizeof name)return true;
  if(require_stat){struct stat st; if(!stat(name,&st))return true;}
  else if(safe_name(name,NULL)!=SAFE_NAME_ABSENT)return true;
 }
 return false;
}
#endif

/* A settings file is small text. Do not open a directory or walk an
 * unbounded file at boot; preserve such entries under the first .bad name. */
static BB_MENU_CODE config_result config_read(config_entry **entries)
{
#if BB_PROGRESS_PATHS
	return config_read_at(bbp_config_file(), entries);
#else
	safe_text_result_t checked=safe_text_recover_prepare(BBP_CONFIG_FILE,CONFIG_FILE_MAX);
	FILE *f=checked==SAFE_TEXT_READY?fopen(BBP_CONFIG_FILE,"r"):NULL;
 if(f)return config_parse(f,false,entries);
	if(checked!=SAFE_TEXT_MISSING && checked!=SAFE_TEXT_PARKED)return CONFIG_UNREADABLE;

	checked=safe_text_recover_prepare(BBP_CONFIG_FILE ".bak",CONFIG_FILE_MAX);
	f=checked==SAFE_TEXT_READY?fopen(BBP_CONFIG_FILE ".bak","r"):NULL;
 if(!f){
	  if(checked!=SAFE_TEXT_MISSING && checked!=SAFE_TEXT_PARKED)return CONFIG_UNREADABLE;
  safe_name_t tmp=safe_name(BBP_CONFIG_FILE ".tmp",NULL);
  return tmp==SAFE_NAME_ABSENT?CONFIG_MISSING:tmp==SAFE_NAME_PRESENT?CONFIG_PARTIAL:CONFIG_UNREADABLE;
 }
 config_result result=config_parse(f,false,entries);
 /* Text .tmp may be incomplete. Restore only the fully read backup, and
  * leave its original name on any failure. */
 if(result==CONFIG_READ &&
    (safe_name(BBP_CONFIG_FILE,NULL)!=SAFE_NAME_ABSENT || rename(BBP_CONFIG_FILE ".bak",BBP_CONFIG_FILE)))
  result=CONFIG_UNREADABLE;
 return result;
#endif
}

BB_MENU_CODE config_result config_load(void)
{
 config_entry *entries=NULL;
 config_status=config_read(&entries);
 config_defaults_for_load();
 if(!config_entries_finish(entries,config_status==CONFIG_READ,false)){
  config_status=CONFIG_PARTIAL;
  config_defaults_for_load();
 }
 if(g_cfg.touch_stick < -1 || g_cfg.touch_stick > 1)g_cfg.touch_stick=-1;
 theme_menu_refresh();
 g_cfg.bottom_off = 0;
 config_sync_stereo();
 if(config_status==CONFIG_UNREADABLE || config_status==CONFIG_PARTIAL)
  log_printf("config: %s; writes disabled\n",config_status==CONFIG_PARTIAL?"incomplete read":"unreadable");
 config_remember_loaded();
 return config_status;
}

bool config_recover_defaults(void)
{
 if(config_status!=CONFIG_UNREADABLE && config_status!=CONFIG_PARTIAL)return false;
 if(sw_o3ds || !bb_writer_begin())return false;
 bool parked=safe_set_aside(bbp_config_file());
 bb_writer_end();
 if(!parked)return false;
 config_status=CONFIG_MISSING;
 config_forget_written();
 return true;
}

void config_migrate_touch_side(void)
{
 if(config_status==CONFIG_READ || config_status==CONFIG_MISSING)migrate_touch_side();
}

/* a PSX3D player's app-wide settings come over on BreadBox's very first start: PSX3D's
 * config.ini is only read, never changed. It is read like BreadBox's own (config_parse), minus its
 * Continue lines (the save import brings Continue), and BreadBox writes its own file from what it
 * understood (config_save): unknown keys and values stay behind. Never when BreadBox has settings
 * of its own; a file over CONFIG_IMPORT_MAX is left alone. */
PSX3D_COLD bool config_present(void)
{
#if BB_PROGRESS_PATHS
	return config_any_at(bbp_config_file(), true);
#else
	static const char *const mine[] = { BBP_CONFIG_FILE, BBP_CONFIG_FILE ".bak", BBP_CONFIG_FILE ".tmp" };
	struct stat st;
	for (unsigned i = 0; i < 3; i++)
		if (!stat(mine[i], &st))
			return true;
	return false;
#endif
}

bool config_import_psx3d(void)
{
	struct stat st;
#if BB_PROGRESS_PATHS
	if (config_present() || config_any_at(bbp_config_file(), false))
		return false;
#else
	if (config_present() || safe_name(BBP_CONFIG_FILE,NULL)!=SAFE_NAME_ABSENT ||
	    safe_name(BBP_CONFIG_FILE ".bak",NULL)!=SAFE_NAME_ABSENT ||
	    safe_name(BBP_CONFIG_FILE ".tmp",NULL)!=SAFE_NAME_ABSENT)
		return false;
#endif
	FILE *in = fopen(BBP_LEGACY_CONFIG_FILE, "r");
	if (!in)
		in = fopen(BBP_LEGACY_CONFIG_FILE ".bak", "r");
	if (!in)
		return false;
	if (!fstat(fileno(in), &st) && st.st_size > CONFIG_IMPORT_MAX) {
		fclose(in);
		log_printf("config: PSX3D app settings NOT copied (%ld bytes)\n", (long)st.st_size);
		return false;
	}
 config_entry *entries=NULL;
 options_core_list();
 if(config_parse(in,true,&entries)!=CONFIG_READ){
  config_entries_finish(entries,false,true);
  log_printf("config: PSX3D app settings NOT copied (incomplete read)\n");
  return false;
 }
 config_defaults_for_load();
 if(!config_entries_finish(entries,true,true)){
  config_defaults_for_load();
  return false;
 }
 if(g_cfg.touch_stick < -1 || g_cfg.touch_stick > 1)g_cfg.touch_stick=-1;
 config_status=CONFIG_MISSING;
	/* PSX3D's Continue never comes over here (the save import brings it, validated): the four
	 * Continue fields, last_game through last_game_path (app_config.h), are cleared at once */
	_Static_assert(offsetof(psx3d_config, last_game_path) - offsetof(psx3d_config, last_game) == 3 * sizeof(g_cfg.last_game),
		"Continue fields are contiguous");
	memset(g_cfg.last_game, 0, offsetof(psx3d_config, last_game_path) + sizeof(g_cfg.last_game_path) - offsetof(psx3d_config, last_game));
 config_forget_written();
 bool copied=config_save_sync();
 log_printf("config: PSX3D app settings %s\n",copied?"copied":"NOT copied");
 return copied;
}

/* The settings file's text, made on the menu thread from the live values (NULL: nothing to write). */
static BB_MENU_CODE char *config_text(void)
{
	if (sw_o3ds) return NULL;   // test mode: leave the real settings alone
	// In a game these belong to the game; config.ini keeps the all-games values.
	int game_values[GAME_FIELDS] = {0};
	if (in_game) {
		game_fields_store();
		for (int i = 0; i < GAME_FIELDS; i++) {
			game_values[i] = *game_fields[i];
			*game_fields[i] = default_fields[i];
		}
	}
	char *text = NULL;
	size_t used = 0;
	FILE *f = open_memstream(&text, &used);
	if (f) {
		fprintf(f, "# " APP_NAME " settings\nsettings_format=3\ntouch_slots=1\n");
		fprintf(f, "last_dir=%s\n", g_cfg.last_dir);
		if (g_cfg.games_dir[0])
			fprintf(f, "games_dir=%s\n", bb_games_dir_session && bb_unreadable_dir[0] ? bb_unreadable_dir : g_cfg.games_dir);   // a session fallback never replaces the saved folder
		if (g_cfg.last_game_state[0])
			fprintf(f, "last_game=%s\nlast_game_save=%s\nlast_game_state=%s\nlast_game_path=%s\n",
				g_cfg.last_game, g_cfg.last_game_save, g_cfg.last_game_state, g_cfg.last_game_path);
		int screen = in_game ? default_screen : config_screen_mode();
	#define SAVE_INT(key, value, factory) do { int v_ = (value); if (user_has(key) || v_ != (factory)) fprintf(f, key "=%d\n", v_); } while (0)
		SAVE_INT("smooth", g_cfg.smooth, factory("smooth"));
		SAVE_INT("show_fps", g_cfg.show_fps, factory("show_fps"));
		SAVE_INT("stereo_style", g_cfg.stereo_screen, factory("stereo_style"));
		int saved_theme = theme_saved_index();
		if (saved_theme != THEME_FACTORY())
			fprintf(f, "theme=%s\n", theme_get(saved_theme)->id);
		if (g_cfg.hand_skin != 1 && (unsigned)g_cfg.hand_skin < HAND_SKINS) fprintf(f, "hand_skin=%s\n", hand_skin_id[g_cfg.hand_skin]);
		if (g_cfg.hand_glove > 0 && g_cfg.hand_glove < HAND_GLOVES) fprintf(f, "hand_gloves=%s\n", hand_glove_id[g_cfg.hand_glove]);
		if (rail_side_pref == 0 || rail_side_pref == 1)
			fprintf(f, "action_rail_side=%s\n", rail_side_pref ? "right" : "left");
		if (rail_labels_pref == 0 || rail_labels_pref == 1)
			fprintf(f, "action_rail_labels=%d\n", rail_labels_pref ? 1 : 0);
		if (button_style_pref == 0 || button_style_pref == 1)
			fprintf(f, "action_rail_style=%s\n", button_style_pref ? "clean" : "hand");
		config_customize_write(f);
		if (paper_style_pref >= 0 && paper_style_pref < 4)
			fprintf(f, "paper_style=%s\n", paper_style_names[paper_style_pref]);
		if (system_dim) fprintf(f,"system_auto_dim_bottom=%d\n",system_dim);
		if (auto_dim_pref == 0 || auto_dim_pref == 1)
			fprintf(f, "auto_dim_bottom=%d\n", auto_dim_pref);
		if (user_has("audio_boost") || audio_boost_pref != 0)
			fprintf(f, "audio_boost=%d\n", audio_boost_pref);
		SAVE_INT("stretch", screen == 1, factory("screen") == 1);
		SAVE_INT("touch_stick", in_game ? default_touch_stick : pending_maps ? pending_maps[CONTROL_STICK] : g_cfg.touch_stick, -1);
		SAVE_INT("controller", in_game ? default_controller : g_cfg.controller, factory("controller"));
		for (int i = 0; i < INPUT_HOTKEY_N; i++) {
			int v = in_game ? default_hotkeys[i] : input_hotkey_get(i);
			if (user_has(input_hotkey_key_name(i)) || v != input_hotkey_factory(i))
				fprintf(f, "%s=%s\n", input_hotkey_key_name(i), input_hotkey_combo_name(v));
		}
		for (int i = 0; i < INPUT_REMAP_N; i++) {
			char key[64]; snprintf(key, sizeof(key), "map_%s", input_map_key_name(i));
			int v = in_game ? default_maps[i] : pending_maps ? pending_maps[i] : input_map_raw(i);
			int factory = i >= INPUT_PHYSICAL_N ? INPUT_BIND_PRESET : input_map_factory(i);
			if ((user_has(key) && !(pending_restore&(1u<<i))) || v != factory) fprintf(f, "%s=%d\n", key, v);
		}
  unsigned singles=pending_maps?(unsigned)pending_maps[CONTROL_SINGLES]:map_singles;
  if(singles)fprintf(f,"map_singles=%u\n",singles);
	#undef SAVE_INT
		if (g_cfg.debug)
			fprintf(f, "debug=1\n");
		if (config_seen_version[0]) fprintf(f, seen_format, config_seen_version);
		if (config_welcome >= 0)   // kept by every reset: it is not a setting
			fprintf(f, "welcome=%d\n", config_welcome);
		for (int i = 0; i < novr; i++) {
			char key[64]; snprintf(key, sizeof(key), "core.%s", ovr[i].key);
			if (retired(key) || !user_has(key) || forced_core(ovr[i].key)) continue; // internal synchronization is never user intent
			if (strcmp(ovr[i].key, WS_KEY) == 0)
				fprintf(f, "core.%s=%s\n", ovr[i].key, screen == 2 ? WS_Q16 : "0");
			else fprintf(f, "core.%s=%s\n", ovr[i].key, ovr[i].value);
		}
		bool failed = ferror(f) != 0;   /* a memory stream that could not grow: the text is cut, never written */
		if (fclose(f) || failed) {free(text); text = NULL;}
	}
	if (in_game)
		for (int i = 0; i < GAME_FIELDS; i++) *game_fields[i] = game_values[i];
	return text;
}

/* Written by the later thread (the SD card is slow: one write took 0.4-1.8 s on the owner's console, on the menu thread, at every
 * Settings exit). The same atomic steps as every file (tmp, rename, .bak: a power cut leaves the whole old or the whole new file).
 *
 * Hand-over: one word, changed only by atomic exchange / compare-exchange (no store-then-load pair between two variables, so no
 * ARM store-load reordering can strand a text). Bit 0 = a writer job is queued or running; the rest = the newest text not yet
 * taken (a config_job, or NULL). The menu swaps its text in (latest wins, an older untaken text is freed); the writer takes
 * the text out, or, finding none, ends its job with 1 -> 0. Nothing is locked while the card is written.
 *
 * Results go one way, writer -> menu: the sequence number of the newest text written whole (written_seq) and of the newest text
 * that failed (failed_seq). The menu alone owns what it asked for last (asked_*). The texts only live on the heap from the
 * hand-over to the end of their write: nothing of the settings file stays allocated across a game (the comparison keeps a hash). */
typedef struct {unsigned seq; size_t length; char text[];} config_job;
enum {CONFIG_WRITE_TRIES = 3, CONFIG_JOB = 1};
static uintptr_t config_word BB_LATE_BSS;
static unsigned config_written_seq BB_LATE_BSS, config_failed_seq BB_LATE_BSS;   /* writer -> menu */
static bool config_notice_due BB_LATE_BSS;   /* a write failed every try: the overlay says so once (config_save_notice_take) */
static unsigned config_asked_seq BB_LATE_BSS;   /* written by the menu thread only (atomic: the update worker reads it): the newest text handed over */
static uint64_t config_asked_hash BB_LATE_BSS;
static size_t config_asked_length BB_LATE_BSS;
static bool config_asked_known BB_LATE_BSS;   /* written by the menu thread only (atomic, as above). false: what the card holds is not known */

static const char config_unwritten_log[] BB_MENU_CONST = "config: settings NOT written (%d tries): kept to write again\n";
static BB_MENU_CODE void config_write_run(void *unused)
{
	(void)unused;
	for (;;) {
		uintptr_t word = __atomic_load_n(&config_word, __ATOMIC_ACQUIRE);
		if (word == CONFIG_JOB) {   /* nothing new: the job ends (a text swapped in meanwhile fails the exchange) */
			if (__atomic_compare_exchange_n(&config_word, &word, 0, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) break;
			continue;
		}
		if (!__atomic_compare_exchange_n(&config_word, &word, CONFIG_JOB, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) continue;
		config_job *job = (config_job *)(word & ~(uintptr_t)CONFIG_JOB);
		bool ok = false;
		for (int i = 0; i < CONFIG_WRITE_TRIES && !ok; i++) {
#ifdef __3DS__
			if (i) svcSleepThread(100000000LL);   /* a busy or briefly failing card: try again shortly */
#endif
			ok = config_write(job->text, job->length);
		}
		if (ok) __atomic_store_n(&config_written_seq, job->seq, __ATOMIC_RELEASE);
		else {
			__atomic_store_n(&config_failed_seq, job->seq, __ATOMIC_RELEASE);
			__atomic_store_n(&config_notice_due, true, __ATOMIC_RELEASE);
			log_printf(config_unwritten_log, CONFIG_WRITE_TRIES);
		}
		free(job);
	}
	bb_writer_end();   /* the reservation the menu took for this job (config_save) */
}
/* A load or a recovery that moved the file: what is on the SD card is no longer known */
static BB_MENU_CODE void config_known(bool known) {__atomic_store_n(&config_asked_known, known, __ATOMIC_RELEASE);}
static BB_MENU_CODE void config_forget_written(void) {config_known(false);}
/* After a load: the file read whole is what the next unchanged save compares against (no second read of the card) */
static BB_MENU_CODE void config_remember_loaded(void)
{
	bool known = config_status == CONFIG_READ && config_read_whole;
	config_known(known);
	if (!known) return;
	config_asked_hash = config_read_hash;
	config_asked_length = config_read_length;
	unsigned seq = config_asked_seq + 1;
	__atomic_store_n(&config_written_seq, seq, __ATOMIC_RELEASE);
	__atomic_store_n(&config_asked_seq, seq, __ATOMIC_RELEASE);
}
static BB_MENU_CODE bool config_writable(void) {return (config_status == CONFIG_READ || config_status == CONFIG_MISSING) && !sw_o3ds;}

static BB_MENU_CODE void config_queue_save(bool closing)
{
	if (!config_writable()) return;
	char *text = config_text();
	if (!text) {config_forget_written(); return;}
	size_t length = strlen(text);
	uint64_t hash = config_hash(CONFIG_HASH_SEED, text, length);
	bool failed = __atomic_load_n(&config_failed_seq, __ATOMIC_ACQUIRE) == config_asked_seq;
	if (config_asked_known && !failed && hash == config_asked_hash && length == config_asked_length) {   /* nothing changed: no SD operation */
		free(text);
		return;
	}
	/* one block, text after its header; reserved before it is queued (an update that holds the card: written at the next save) */
	bool reserved = bb_writer_begin();
	config_job *job = reserved ? malloc(sizeof(*job) + length + 1) : NULL;
	if (job) memcpy(job->text, text, length + 1);
	free(text);
	if (!job) {
		if (reserved) bb_writer_end();
		config_forget_written();
		return;
	}
	job->seq = config_asked_seq + 1;
	job->length = length;
	config_asked_hash = hash;
	config_asked_length = length;
	__atomic_store_n(&config_asked_seq, job->seq, __ATOMIC_RELEASE);
	config_known(true);
	uintptr_t old = __atomic_exchange_n(&config_word, (uintptr_t)job | CONFIG_JOB, __ATOMIC_ACQ_REL);
	if (old & ~(uintptr_t)CONFIG_JOB) free((void *)(old & ~(uintptr_t)CONFIG_JOB));   /* not taken yet: replaced by the newer text */
	if (old) bb_writer_end();   /* the running job writes it; it already holds a reservation */
	else if (!closing) bb_later(BB_JOB_SETTINGS, config_write_run, NULL);
	else if (!bb_later_try(BB_JOB_SETTINGS, config_write_run, NULL)) {
		__atomic_store_n(&config_word, 0, __ATOMIC_RELEASE);
		config_forget_written();
		free(job);
		bb_writer_end();
	}
}
BB_MENU_CODE void config_save(void) { config_queue_save(false); }
BB_MENU_CODE void config_save_on_exit(void) { config_queue_save(true); }
/* True when the newest settings asked for are on the card whole. After bb_save_settle (the writer has ended) it is final. */
BB_MENU_CODE bool config_last_save_ok(void)
{
	unsigned asked = __atomic_load_n(&config_asked_seq, __ATOMIC_ACQUIRE);
	return config_writable() && __atomic_load_n(&config_asked_known, __ATOMIC_ACQUIRE) &&
		__atomic_load_n(&config_written_seq, __ATOMIC_ACQUIRE) == asked;
}
/* The result is needed now on the menu thread (a seen-version that rolls back, the PSX3D copy): this write, done.
 * Only the menu thread calls config_save / config_save_sync; other threads read config_last_save_ok. */
BB_MENU_CODE bool config_save_sync(void)
{
	config_save();
	bb_save_settle();
	return config_last_save_ok();
}
/* A write failed every try since the last call: the menu shows the save-failed notice */
BB_MENU_CODE void config_save_failed(void){__atomic_store_n(&config_notice_due,true,__ATOMIC_RELEASE);}
BB_MENU_CODE bool config_save_notice_take(void) {return __atomic_exchange_n(&config_notice_due, false, __ATOMIC_ACQ_REL);}

const char *config_core_override(const char *key)
{
	for (int i = 0; i < novr; i++)
		if (strcmp(ovr[i].key, key) == 0)
			return ovr[i].value;
	return NULL;
}

static void config_set_override(const char *key,const char *value,bool *stored)
{
 *stored=true;
	// Retired settings never influence Auto or get written back to config.ini.
	if (!strcmp(key, "pcsx_rearmed_frameskip_threshold") ||
	    !strcmp(key, "pcsx_rearmed_frameskip_interval")) return;
	if (!strcmp(key, "pcsx_rearmed_frameskip_type") &&
	    (!strcmp(value, "auto_threshold") || !strcmp(value, "fixed_interval"))) value = "auto";
	for (int i = 0; i < novr; i++) {
		if (strcmp(ovr[i].key, key) == 0) {
			char *next = bb_smallheap_dup(value);
			if (!next) { *stored=false; return; }
			free(ovr[i].value);
			ovr[i].value = next;
			return;
		}
	}
	if (novr < MAX_OVERRIDES) {
		char *next_key = bb_smallheap_dup(key), *next_value = next_key ? bb_smallheap_dup(value) : NULL;
		if (!next_value) { free(next_key); *stored=false; return; }
		ovr[novr].key = next_key;
		ovr[novr].value = next_value;
		novr++;
		return;
	}
	*stored=false;
}

void config_set_core_override(const char *key,const char *value)
{
 bool stored;
 config_set_override(key,value,&stored);
}

// Reset settings while keeping the library location and selection. Core option
// lookup supplies the console-specific defaults in options.c once overrides go.
void config_reset_defaults(void)
{
	if (in_game) return; // global reset is offered in the library
	psx3d_config old = g_cfg;
	int old_rail_side = rail_side_pref;
	int old_rail_labels = rail_labels_pref;
	int old_button_style = button_style_pref;
	char old_font[BB_CUSTOMIZE_ID_MAX], old_icons[BB_CUSTOMIZE_ID_MAX];
	config_customize_keep(old_font, old_icons);
	int old_paper_style = paper_style_pref;
	int old_auto_dim = auto_dim_pref;
	int old_audio_boost = audio_boost_pref;
	char app_intent[24][64];int nintent=0;
 for(int i=0;i<nuser && nintent<24;i++) {
  const char *k=user_keys[i];bool keep=!strcmp(k,"theme") || !strcmp(k,"hand_skin") || !strcmp(k,"hand_glove") || !strcmp(k,"sounds") || !strcmp(k,"music") || !strcmp(k,"debug") || !strcmp(k,"action_rail_side") || !strcmp(k,"action_rail_labels") || !strcmp(k,"action_rail_style") || config_customize_key(k) || !strcmp(k,"paper_style") || !strcmp(k,"auto_dim_bottom") || !strcmp(k,"audio_boost");
  for(int h=0;h<INPUT_HOTKEY_N;h++)if(!strcmp(k,input_hotkey_key_name(h)))keep=true;
  if(keep)snprintf(app_intent[nintent++],64,"%s",k);
 }
 int hotkeys[INPUT_HOTKEY_N];
	for (int i = 0; i < INPUT_HOTKEY_N; i++)
		hotkeys[i] = input_hotkey_get(i);
	int saved_theme = theme_saved_index();
	clear_overrides();
	nuser = 0;map_singles=0;
	set_defaults();
	strcpy(g_cfg.last_dir, old.last_dir);
	strcpy(g_cfg.games_dir, old.games_dir);
	strcpy(g_cfg.last_game, old.last_game);
	strcpy(g_cfg.last_game_save, old.last_game_save);
	strcpy(g_cfg.last_game_state, old.last_game_state);
	strcpy(g_cfg.last_game_path, old.last_game_path);
	// This is the PlayStation reset: the app's own values (look, hands, interface sound and music, developer tools)
	// and the fast-forward / rewind hotkeys every system shares are not PlayStation settings and stay.
	for(int i=0;i<nintent;i++)config_user_changed(app_intent[i]);
	theme_select(saved_theme);
	if (old.theme != saved_theme) theme_show(old.theme);
	g_cfg.hand_skin = old.hand_skin;
	g_cfg.hand_glove = old.hand_glove;
	g_cfg.sounds = old.sounds;
	g_cfg.music = old.music;
	g_cfg.debug = old.debug;
 g_cfg.touch_click_left=old.touch_click_left;
	rail_side_pref = old_rail_side;
	rail_labels_pref = old_rail_labels;
	button_style_pref = old_button_style;
	config_customize_restore(old_font, old_icons);
	paper_style_pref = old_paper_style;
	auto_dim_pref = old_auto_dim;
	audio_boost_pref = old_audio_boost;
	for (int i = 0; i < INPUT_HOTKEY_N; i++)
		input_hotkey_set(i, hotkeys[i]);
	theme_menu_refresh();
	config_set_screen_mode(0);
	config_sync_stereo();
	options_mark_updated();
	config_save();
}

// Widescreen hack: the GTE squeezes 3D geometry horizontally by 4:3 / 5:3 =
// 0.8, so games draw a wider view that fills the 400x240 top screen.

bool config_widescreen(void)
{
	const char *v = config_core_override(WS_KEY);
	return v && strcmp(v, "0") != 0;
}

void config_set_widescreen(bool on)
{
	config_set_core_override(WS_KEY, on ? WS_Q16 : "0");
	options_mark_updated();
}

// Real 3D needs the core to record vertex depths, which costs a few ms per
// frame, so it's only on while the 3D slider is up (emu.c follows the slider).
static bool stereo_active;

void config_sync_stereo(void)
{
	// Enforce the console limit for defaults, legacy files, resets and debug.
	// video.c consumes this same field, so Old 3DS never draws a second eye.
	// No 3D setting: the slider alone turns Real 3D on (New 3DS, defaults.ini).
	g_cfg.stereo = factory("stereo");
	if (!ps1_3d_available()) g_cfg.stereo = 0;
	// The 3D setting: Screen depth puts the whole picture behind the screen
	// (v0.5.0's 3D) instead of Real 3D; the slider still sets the strength.
	if (g_cfg.stereo == 2 && g_cfg.stereo_screen) g_cfg.stereo = 1;
	config_set_core_override("pcsx_rearmed_psx3d_stereo",
		stereo_active ? "enabled" : "disabled");
	options_mark_updated();
}

void config_set_stereo_active(bool on)
{
	if (on == stereo_active)
		return;
	stereo_active = on;
	config_sync_stereo();
}

// Screen: 0 = 4:3, 1 = stretched to 400x240, 2 = widescreen (the game draws
// a wider view, shown full width). Widescreen comes only from the game's own
// widescreen fix: config_ws_fix() is the one test (today its cheat code; the
// curated bundles replace cheats_widescreen() there). Games without a fix show
// 4:3, and the GTE squeeze is never sent to the core (options.c).
static bool ws_fix, ws_selected;
static int legacy_mode = -1;   // games.ini (0.1.1) screen mode of this game
bool config_ws_fix(void) { return ws_fix; }

// After the game's cheats load and whenever its screen mode changes.
void config_ws_sync(void)
{
	// The preset rules widescreen out (hidden: 2D games) or marks its cost.
	// "off" (WS_TOO_SLOW, a large speed cost) still offers the fix, but only
	// an explicit per-game choice turns it on: the all-games choice does not.
	int policy = ws_console_policy();   // the loaded bundle carries the preset's value
	if (policy < 0) policy = game_capabilities().widescreen;
	ws_policy_override(policy == WS_TOO_SLOW);
	bool chosen = in_game && (gamecfg_int("screen", legacy_mode) == 2 || gamecfg_int("preset_widescreen", 0));
	ws_selected = policy == WS_OFFERED || policy == WS_COSTLY || chosen;
	bool ok = in_game && ws_available() && policy != WS_HIDDEN;
	ws_fix = cheats_widescreen(ok && ws_selected && config_widescreen()) && ok;
}

int config_screen_mode(void)
{
	int mode = config_widescreen() ? 2 : (g_cfg.stretch ? 1 : 0);
	return mode == 2 && in_game && (!ws_fix || !ws_selected) ? 0 : mode;
}

void config_set_screen_mode(int mode)
{
	g_cfg.stretch = mode == 1;
	config_set_widescreen(mode == 2);
}

// ---------------------------------------------------------------- per game
// sdmc:/3ds/PSX3D/games.ini: "<game>=<screen mode>". Widescreen only suits
// some games (others cull what they think is off-screen and the edges come
// up empty), so the screen mode is remembered for each game.
#define GAMES_INI BBP_GAMES_INI_FILE
#define GAMES_INI_MAX (1024 * 1024)   /* a bigger file is not read (and not rewritten) */

static int game_screen_get(const char *game)
{
	char line[PATH_LEN + 16];
	int mode = -1;
	FILE *f = safe_text_open(GAMES_INI, GAMES_INI_MAX);   // read where it is (the backup when the file is gone): reading renames nothing
	if (!f && errno == ENOENT)
		f = safe_text_open(GAMES_INI ".bak", GAMES_INI_MAX);
	if (!f)
		return -1;
	while (fgets(line, sizeof(line), f)) {
		char *eq = strrchr(line, '=');
		if (!eq)
			continue;
		*eq = 0;
		if (strcmp(trim(line), game) == 0)
			mode = atoi(eq + 1) % 3;
	}
	fclose(f);
	return mode;
}

static char cur_game[PATH_LEN];
BB_MENU_CODE const char *config_game_key(void){return in_game?cur_game:NULL;}
static bool legacy_screen_override;

/* Remember the global settings before reading a game’s overrides. */
static __attribute__((noinline, section(".bb_menu.text.game_scope_snapshot"))) void game_scope_snapshot(const char *game)
{
	if(game!=cur_game)snprintf(cur_game, sizeof(cur_game), "%s", game);
	default_screen = config_screen_mode();
	for (int i = 0; i < INPUT_REMAP_N; i++) default_maps[i] = input_map_raw(i);
 control_bindings_snapshot();
	default_touch_stick = g_cfg.touch_stick;
	default_controller = g_cfg.controller;
	for (int i = 0; i < INPUT_HOTKEY_N; i++) default_hotkeys[i] = input_hotkey_get(i);
	for (int i = 0; i < GAME_FIELDS; i++) default_fields[i] = *game_fields[i];
	in_game = true;
}

static __attribute__((noinline, section(".bb_menu.text.game_scope_apply"))) void game_scope_apply(const char *game)
{
	for (int i = 0; i < GAME_FIELDS; i++) *game_fields[i] = gamecfg_int(game_field_keys[i], default_fields[i]);
	config_sync_stereo();
	for (int i = 0; i < INPUT_HOTKEY_N; i++) {
		const char *name = gamecfg_get(input_hotkey_key_name(i));
		if (name) input_hotkey_load(i, name);
	}
	for (int i = 0; i < INPUT_REMAP_N; i++) {
		char key[32];
		snprintf(key, sizeof(key), "map_%s", input_map_key_name(i));
		input_map_set(i, gamecfg_int(key, default_maps[i]));
	}
	g_cfg.touch_stick = gamecfg_int("touch_stick", default_touch_stick);
	if(g_cfg.touch_stick < -1 || g_cfg.touch_stick > 1) g_cfg.touch_stick = -1;
	input_touch_begin();
	int mode = gamecfg_int("screen", -1);
	legacy_screen_override = false;
	legacy_mode = -1;
	if (mode < 0) {
		mode = legacy_mode = game_screen_get(game);   // 0.1.1 kept it in games.ini
		legacy_screen_override = mode >= 0;
	}
	if (mode >= 0 && mode != default_screen)
		config_set_screen_mode(mode);
	log_printf("screen: %d (%s)\n", config_screen_mode(), mode >= 0 ? "this game" : "default");
}

/* Launch already drained pending Settings writes. */
void config_game_begin(const char *game)
{
 game_scope_snapshot(game);
 gamecfg_load(game);
 game_scope_apply(game);
 /* Editing another game must never replace the running hotkey profile. */
#if defined(__3DS__) || defined(TEST_BUTTON_WRAPPERS)
 config_open_control_hotkeys(game);
#endif
}

__attribute__((noinline,section(".bb_menu.text.config_game_edit_begin"))) void config_game_edit_begin(const char *game)
{
	game_scope_snapshot(game);
	gamecfg_open(game);
	game_scope_apply(game);
}

// the screen mode changed in the menu: remember it for this game
void config_game_set_screen(int mode)
{
	config_set_screen_mode(mode);
	if (in_game) {
		gamecfg_set_int("screen", mode);
		gamecfg_unset("preset_widescreen");   // written by the old Show all settings
	}
}

/* Keep the game file, preset and disc identity attached while editing defaults. */
static void restore_system_controls(void) {
 game_fields_restore();
 for(int i=0;i<INPUT_REMAP_N;i++)input_map_set(i,default_maps[i]);
 for(int i=0;i<INPUT_HOTKEY_N;i++)input_hotkey_set(i,default_hotkeys[i]);
 g_cfg.touch_stick=default_touch_stick;
 g_cfg.controller=default_controller;
}
BB_MENU_CODE bool config_edit_system(bool system) {
 if(system){
  if(!in_game || gamecfg_read_failed())return false;
  in_game=false;
  restore_system_controls();
  config_set_screen_mode(default_screen);
 }else{
  game_scope_snapshot(cur_game);
  game_scope_apply(cur_game);
  config_ws_sync();
 }
 return true;
}

// back to the library: the default screen mode again
void config_game_end(void)
{
	if (!in_game)
		return;
	config_set_stereo_active(false);
	in_game = false;
	gamecfg_end();
	input_touch_begin();
	restore_system_controls();
	input_touch_reset();
	ws_fix = false;
	if (config_screen_mode() != default_screen)
		config_set_screen_mode(default_screen);
}

#include "config_controls.inc"

// Remove the pre-0.2 screen entry too, otherwise it would reappear next launch.
static __attribute__((noinline, noclone, optimize("Os"))) bool forget_legacy_screen(void)
{
	safe_recover(GAMES_INI);
	FILE *in = safe_text_open(GAMES_INI, GAMES_INI_MAX);
	if (!in) return errno == ENOENT;
	FILE *out = safe_begin(GAMES_INI);
	if (!out) { fclose(in); return false; }
	char line[PATH_LEN + 16];
	bool ok = true, found = false;
	while (fgets(line, sizeof(line), in)) {
		char copy[sizeof(line)];
		strcpy(copy, line);
		char *eq = strrchr(copy, '=');
		if (eq) *eq = 0;
		if (eq && !strcmp(trim(copy), cur_game)) found = true;
		else if (fputs(line, out) < 0) ok = false;
	}
	if (ferror(in)) ok = false;
	fclose(in);
	// leave games.ini alone without an entry
	return safe_finish(out, GAMES_INI, ok && found) || (ok && !found);
}

bool config_game_reset(void)
{
	if (!in_game || (gamecfg_read_failed() && !gamecfg_start_over()) ||
	    !forget_legacy_screen() || !gamecfg_reset()) return false;
	legacy_screen_override = false;
	legacy_mode = -1;
	config_set_screen_mode(default_screen);
	game_fields_restore();
	options_mark_updated();
	config_controls_defaults();
	return true;
}

// Clear one override without changing global values or unrelated game keys.
bool config_game_clear(const char *key)
{
	if (!in_game || gamecfg_read_failed())
		return false;
	if (!strcmp(key, "screen")) {
		if (!forget_legacy_screen())
			return false;
		gamecfg_unset(key);
		gamecfg_unset("preset_widescreen");
		legacy_screen_override = false;
		legacy_mode = -1;
		config_set_screen_mode(default_screen);
	} else if (!strcmp(key, "rewind") || !strcmp(key, "controller")) {
		gamecfg_unset(key); options_mark_updated();
	}
	else if (!strncmp(key, "o.", 2)) {
		gamecfg_unset(key);
		options_mark_updated();
	} else {
		int i = 0;
		while (i < GAME_FIELDS && strcmp(key, game_field_keys[i])) i++;
		if (i == GAME_FIELDS)
			return false;
		gamecfg_unset(key);
		*game_fields[i] = default_fields[i];
		config_sync_stereo();
		input_touch_reset();
	}
	return true;
}

void config_control_clear(int row)
{
	// Input rows depend on console/preset visibility. Match their persistent keys through
	// the public row helper to avoid changing that visibility or saved formats.
	const char *key = input_control_key(row);
	if (!in_game || !key)
		return;
	gamecfg_unset(key);
	if (!strcmp(key, "touch_stick"))
		g_cfg.touch_stick = default_touch_stick;
	for (int i = 0; i < INPUT_REMAP_N; i++) {
		char name[32];
		snprintf(name, sizeof(name), "map_%s", input_map_key_name(i));
		if (!strcmp(key, name))
			input_map_set(i, default_maps[i]);
	}
	for (int i = 0; i < INPUT_HOTKEY_N; i++)
		if (!strcmp(key, input_hotkey_key_name(i)))
			input_hotkey_set(i, default_hotkeys[i]);
	input_touch_reset();
}

// A per-game choice equal to what the game would use without it is not an exception: drop it, so a later change of
// the system value reaches this game and the Changed mark goes away. (Field keys: game_fields_store; core options:
// the PlayStation settings page.)
// Does the game's stored choice for key (screen, rewind, controller) equal what the game would use without it?
BB_MENU_CODE static bool stored_is_inherited(const char *key)
{
	if (!strcmp(key, "screen")) {
		/* The all-games Widescreen does not turn on a fix that costs much speed (WS_TOO_SLOW), so there the inherited
		 * picture is 4:3 and a Widescreen choice is an exception. */
		int policy = ws_console_policy();
		if (policy < 0) policy = game_capabilities().widescreen;
		return config_screen_mode() == (default_screen == 2 && policy == WS_TOO_SLOW ? 0 : default_screen);
	}
	if (!strcmp(key, "rewind"))
		return (gamecfg_int(key, 0) != 0) == (factory(key) != 0);
	if (!strcmp(key, "controller")) {
		int inherited = game_capabilities().controller >= 0 ? game_capabilities().controller : default_controller;
		return (gamecfg_int(key, 0) == 1) == (inherited == 1);
	}
	return false;
}
BB_MENU_CODE void config_game_drop_inherited(const char *key)
{
	if (!in_game || !key || !gamecfg_get(key) || !stored_is_inherited(key))
		return;
	if (!strcmp(key, "screen")) config_game_clear(key);
	else { gamecfg_unset(key); options_mark_updated(); }
}

bool config_game_overridden(const char *key) { return in_game && (gamecfg_get(key) || (!strcmp(key, "screen") && legacy_screen_override)); }
// The Changed mark of a PlayStation row: the game keeps a choice that differs from what it would use without it. A
// frontend field stored equal to the system's value (the system changed to match it) is no exception.
BB_MENU_CODE bool config_game_differs(const char *key)
{
	if (!in_game)
		return false;
	const char *stored = gamecfg_get(key);
	if (stored)
		for (int i = 0; i < GAME_FIELDS; i++)
			if (!strcmp(key, game_field_keys[i]))
				return atoi(stored) != default_fields[i];
	if (stored && stored_is_inherited(key))
		return false;   // screen, rewind, controller stored equal to what the game would have anyway
	return config_game_overridden(key);
}

// Controller (technical layer): the player's per-game choice, the game's
// tested value, the all-games choice, then defaults.ini. 1 = analog.
int config_controller(void)
{
	if (in_game && gamecfg_get("controller"))
		return gamecfg_int("controller", 0) == 1;
	if (in_game && game_capabilities().controller >= 0)
		return game_capabilities().controller;
	return in_game ? default_controller : g_cfg.controller;
}
// Rewind (New 3DS, per game): off unless the player turned it on for this game.
bool config_rewind_on(void) { return g_new3ds && in_game && gamecfg_int("rewind", factory("rewind")) != 0; }
// Technical overrides only: Display, Sound, Controls and Saves stay.
void config_game_reset_advanced(const char *const *keys, int n)
{
	if (!in_game) return;
	for (int i = 0; i < n; i++)
		gamecfg_unset(keys[i]);
	options_mark_updated();
}

int control_side(void) {return g_cfg.touch_click_left;}

static BB_MENU_CODE void set_tri_pref(int *pref, const char *key, int v)
{
	if (v == 0 || v == 1) { *pref = v; config_user_changed(key); }
	else { *pref = -1; user_forget(key); }
	config_save();
}
BB_MENU_CODE int config_rail_side(void) { return rail_side_pref; }
BB_MENU_CODE void config_rail_side_set(int side) { set_tri_pref(&rail_side_pref, "action_rail_side", side); }
BB_MENU_CODE int config_rail_labels(void) { return rail_labels_pref; }
BB_MENU_CODE void config_rail_labels_set(int on) { set_tri_pref(&rail_labels_pref, "action_rail_labels", on); }
BB_MENU_CODE int config_button_style(void) { return button_style_pref; }
BB_MENU_CODE void config_button_style_set(int style) { set_tri_pref(&button_style_pref, "action_rail_style", style); }
BB_MENU_CODE int config_paper_style(void) { return paper_style_pref; }
BB_MENU_CODE void config_paper_style_set(int paper)
{
	if (paper >= 0 && paper < 4) { paper_style_pref = paper; config_user_changed("paper_style"); }
	else { paper_style_pref = -1; user_forget("paper_style"); }
	config_save();
}
BB_MENU_CODE int config_auto_dim(void) { return auto_dim_pref; }
BB_MENU_CODE void config_auto_dim_set(int mode) { set_tri_pref(&auto_dim_pref, "auto_dim_bottom", mode); }
BB_MENU_CODE int config_system_dim(int command) {
 const char *key="auto_dim_bottom";
 if(command==BB_DIM_SOURCE)return gamecfg_get(key)!=NULL;
 if(command==BB_DIM_READ)return in_game?gamecfg_int(key,system_dim):system_dim;
 if(in_game){
  if(gamecfg_read_failed())return false;
  if(command==BB_DIM_CLEAR || command==system_dim)gamecfg_unset(key);
  else gamecfg_set_int(key,command);
 }else{
  system_dim=command==BB_DIM_CLEAR?0:command;
  config_save();
 }
 return true;
}
BB_MENU_CODE bool config_auto_dim_for(const bb_system_t *sys) {
 int choice=sys && sys->dim_preference?sys->dim_preference(BB_DIM_READ):BB_DIM_AUTO;
 if(choice==BB_DIM_ON || choice==BB_DIM_OFF)return choice==BB_DIM_ON;
 if(auto_dim_pref<0 && sys && sys->controls && touch_buttons_used())return false;   /* Auto never hides buttons in use */
 return auto_dim_pref<0?!(sys && sys->auto_dim_off):auto_dim_pref!=0;
}
BB_MENU_CODE int config_audio_boost(void) { return audio_boost_pref; }
BB_MENU_CODE void config_audio_boost_set(int level) {
	audio_boost_pref = (level >= 0 && level <= 4) ? level : 0;
	config_user_changed("audio_boost");
	config_save();
}

bool config_setting_changed(const char *key){return key && user_has(key);}
void config_user_forget(const char *key){user_forget(key);}
int config_factory_value(const char *key){return factory(key);}
void config_core_default(const char *key)
{
 for(int i=0;i<novr;i++)if(!strcmp(ovr[i].key,key)) {
  free(ovr[i].key);free(ovr[i].value);
  memmove(ovr+i,ovr+i+1,(--novr-i)*sizeof(ovr[0]));break;
 }
 options_mark_updated();
}
void config_customize_defaults(void)
{
 hands_defaults();
 rail_side_pref = -1;
 rail_labels_pref = -1;
 button_style_pref = -1;
 config_customize_clear();
 paper_style_pref = -1;
 auto_dim_pref = -1;
 audio_boost_pref = 0;
 user_forget("theme");user_forget("hand_skin");user_forget("hand_gloves");
 user_forget("action_rail_side");user_forget("action_rail_labels");user_forget("action_rail_style");user_forget("paper_style");user_forget("auto_dim_bottom");user_forget("audio_boost");
 config_save();
}

const char *bb_settings_hotkey_exception(int slot)
{return in_game && slot>=0 && slot<INPUT_HOTKEY_N?gamecfg_get(input_hotkey_key_name(slot)):NULL;}
int bb_settings_hotkey_get(int slot)
{ return slot>=0 && slot<INPUT_HOTKEY_N ? (in_game?default_hotkeys[slot]:input_hotkey_get(slot)):0; }
/* The Controls screen excludes the other speed shortcut as well as any
 * system shortcuts. Customize has its own picker. Only save the final pair. */
static void shared_hotkey_change(int slot,int direction,bool reset,bool controls,
 bool (*clashes)(void *, unsigned),void *context)
{
 if(slot<0 || slot>=INPUT_HOTKEY_N)return;
 int effective=input_hotkey_get(slot);
 bool exception=in_game && gamecfg_get(input_hotkey_key_name(slot));
 input_hotkey_set(slot,bb_settings_hotkey_get(slot));
 if(reset)input_hotkey_set(slot,input_hotkey_factory(slot));
 else {
  int start=input_hotkey_get(slot);
  int other=controls?bb_settings_hotkey_get(1-slot):0;
  for(;;) {
   input_hotkey_cycle(slot,direction);
   int next=input_hotkey_get(slot);
   if(!next || next==start || (next!=other && (!clashes || !clashes(context,input_hotkey_mask(slot)))))break;
  }
 }
 if(in_game){default_hotkeys[slot]=input_hotkey_get(slot);if(exception)input_hotkey_set(slot,effective);}
 config_user_changed(input_hotkey_key_name(slot));config_save();
}
#ifdef BB_RETRO_SPEED
BB_MENU_CODE void bb_settings_hotkey_cycle_filtered(int slot,int direction,
 bool (*clashes)(void *, unsigned),void *context)
{shared_hotkey_change(slot,direction,false,true,clashes,context);}
#endif
BB_MENU_CODE void bb_settings_controls_cycle(int slot,int direction){shared_hotkey_change(slot,direction,false,true,NULL,NULL);}
void bb_settings_hotkey_cycle(int slot,int direction){shared_hotkey_change(slot,direction,false,false,NULL,NULL);}
void bb_settings_hotkey_default(int slot){shared_hotkey_change(slot,0,true,false,NULL,NULL);}
