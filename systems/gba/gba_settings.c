#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include "app_policy.h"
#include "gba_settings.h"
#include "gba_color.h"
#include "gba_touch.h"
#include "safefile.h"
#include "gba_saveid.h"
#include "config_scope.h"
#include "cold_code.h"
#include "ui_words.h"

GbaSettings gba_settings = { 1, 0, 0, 0, 1, 5, 1, 0, 0 };
void (*gba_settings_changed)(void);
bool gba_settings_solar_game;
static const char *system_path = APP_SD_ROOT "/config/gba.ini";
static char game_path[512];
static unsigned overrides;
gba_touch_config gba_touch_settings = {{GBA_TOUCH_BUTTONS?8:-1,GBA_TOUCH_BUTTONS?0:-1,GBA_TOUCH_BUTTONS?18:-1,GBA_TOUCH_BUTTONS?20:-1},0,0};
/* The stored defaults: with the buttons off (gba_touch.h) every binding is Hide, so nothing differs and nothing is saved. */
static gba_touch_config touch_default(void)
{
 gba_touch_config d=GBA_TOUCH_DEFAULT;
 if(!GBA_TOUCH_BUTTONS)for(unsigned i=0;i<4;i++)d.binding[i]=GBA_TOUCH_HIDE;
 return d;
}
static bool touch_stored(unsigned i) {return i<6 && (GBA_TOUCH_BUTTONS || i>=4);}
static gba_touch_config touch_inherited;
static unsigned touch_overrides;
static const char *const touch_keys[]={"touch_a","touch_b","touch_ff","touch_rewind","touch_side","show_fps"};
static int *touch_field(gba_touch_config *c,unsigned i) {return i<4?&c->binding[i]:i==4?&c->left:&c->fps;}
BB_MENU_CODE bool gba_touch_overridden(unsigned i) {gba_touch_config defaults=touch_default();return i<6 && (game_path[0]?((touch_overrides&(1u<<i)) && *touch_field(&gba_touch_settings,i)!=*touch_field(&touch_inherited,i)):(*touch_field(&gba_touch_settings,i)!=*touch_field(&defaults,i)));}   /* an exception only while it differs from the system's value */
bool gba_touch_inherited(unsigned i,int *value) {if(i>=6)return false;*value=*touch_field(&touch_inherited,i);return true;}
BB_MENU_CODE void gba_touch_setting_set(unsigned i,int value) {
 if(!touch_stored(i))return;
 if(i==4){control_side_set(value);return;}
 *touch_field(&gba_touch_settings,i)=gba_touch_validate(i,value);
 if(game_path[0]) {   /* back at the system's value: no exception kept */
  if(*touch_field(&gba_touch_settings,i)==*touch_field(&touch_inherited,i))touch_overrides&=~(1u<<i);else touch_overrides|=1u<<i;
 }
 gba_settings_save();
}
void gba_touch_setting_clear(unsigned i) {
 if(!touch_stored(i))return;
 if(i==4){control_side_set(0);return;}
 gba_touch_config defaults=touch_default();
 *touch_field(&gba_touch_settings,i)=*touch_field(game_path[0]?&touch_inherited:&defaults,i);
 touch_overrides&=~(1u<<i);gba_settings_save();
}
static GbaSettings inherited;
static int *field(GbaSettings *s,int row) {
	return row==0?&s->screen_size:row==1?&s->smoothing:row==2?&s->color_correction:row==3?&s->frame_blend:row==4?&s->stereo:row==5?&s->solar:&s->rewind;
}
static const char *keys[]={"screen_size","smoothing","color_correction","frame_blend","stereo","solar","rewind"};
typedef struct {
 GbaSettings picture;
 gba_touch_config touch;
 unsigned picture_mask,touch_mask;
} settings_values;
static settings_values committed;
static bb_scope_read system_read=BB_SCOPE_UNREADABLE,game_read;
static bool save_failed;

static settings_values current_values(void)
{return (settings_values){gba_settings,gba_touch_settings,overrides,touch_overrides};}

static void publish(const settings_values *v)
{
 gba_settings=v->picture;gba_touch_settings=v->touch;
 overrides=v->picture_mask;touch_overrides=v->touch_mask;
}

const char *gba_settings_problem(void)
{
 if(!bb_scope_can_write(system_read) || !bb_scope_can_write(game_read))return UI_SETTINGS_UNAVAILABLE;
 return save_failed?UI_CHECK_SD_RETRY:NULL;
}

static bool parse_settings(FILE *f, void *data)
{
 settings_values *v=data;
 char line[96],key[48];int value;
 while(fgets(line,sizeof(line),f)){
  if(!strchr(line,'\n') && !feof(f))return false;
  if(sscanf(line,"%47[^=]=%d",key,&value)!=2)continue;
  for(unsigned i=0;i<6;i++)if(touch_stored(i) && !strcmp(key,touch_keys[i])){
   *touch_field(&v->touch,i)=gba_touch_validate(i,value);
   v->touch_mask|=1u<<i;
  }
  if(!strcmp(key,"screen_fit")){strcpy(key,"screen_size");value=value?1:0;}
  for(int i=0;i<GBA_SETTING_FIELDS;i++)if(!strcmp(key,keys[i])){
   *field(&v->picture,i)=i==2?(value>=0 && value<GBA_COLOR_COUNT?value:0):i==5?(value<0?0:value>10?10:value):i?!!value:value<0?0:value>2?2:value;
   v->picture_mask|=1u<<i;
  }
 }
 return true;
}

static PSX3D_COLD bb_scope_read read_settings(const char *path,bool game)
{
 settings_values v=current_values();
 v.picture_mask=v.touch_mask=0;
 bb_scope_read result=bb_scope_load(path,parse_settings,&v);
 if(result==BB_SCOPE_READ){
  if(!game)v.picture_mask=v.touch_mask=0;
  publish(&v);
 }
 return result;
}

PSX3D_COLD void gba_settings_load(void)
{
 game_path[0]=0;overrides=touch_overrides=0;
 gba_touch_settings=touch_default();
 gba_settings=GBA_SETTINGS_DEFAULT;
 system_read=read_settings(system_path,false);game_read=BB_SCOPE_MISSING;
 inherited=gba_settings;touch_inherited=gba_touch_settings;
 committed=current_values();save_failed=false;
}

PSX3D_COLD void gba_settings_for_identity(const char *path, const char *identity)
{
 gba_settings_load();
 /* The verified owner decides the scope (gba_saveid_open); legacy copies are
  * adopted once by the save family (gba_legacy.c), never here. */
 char id[GBA_ID_LEN];
 if(!identity && !gba_saveid_open(path,id))game_read=BB_SCOPE_UNREADABLE;
 else {
  snprintf(game_path,sizeof(game_path),APP_SD_ROOT "/config/%s.ini",identity?identity:id);
  game_read=read_settings(game_path,true);
 }
 committed=current_values();
 if(gba_settings_changed)gba_settings_changed();
}

void gba_settings_for_game(const char *path)
{
	gba_settings_for_identity(path,NULL);
}
static PSX3D_COLD bool write_settings(void)
{
 if(!bb_scope_can_write(system_read) || !bb_scope_can_write(game_read))return false;
 mkdir(APP_SD_ROOT "/config",0777);
 const char *path=game_path[0]?game_path:system_path;
 FILE *f=safe_begin(path);if(!f)return false;
 for(int i=0;i<GBA_SETTING_FIELDS;i++) if(i!=GBA_SET_STEREO && (!game_path[0] || (overrides&(1u<<i))))
  fprintf(f,"%s=%d\n",keys[i],*field(&gba_settings,i));
 gba_touch_config defaults=touch_default();
 for(unsigned i=0;i<6;i++)if(i!=4 && touch_stored(i) && (game_path[0]?(touch_overrides&(1u<<i)):(*touch_field(&gba_touch_settings,i)!=*touch_field(&defaults,i))))
  fprintf(f,"%s=%d\n",touch_keys[i],*touch_field(&gba_touch_settings,i));
 return safe_finish(f,path,!ferror(f));
}

PSX3D_COLD bool gba_settings_save(void)
{
 save_failed=!write_settings();
 if(save_failed){publish(&committed);return false;}
 committed=current_values();
 if(!game_path[0]){inherited=gba_settings;touch_inherited=gba_touch_settings;}
 if(gba_settings_changed)gba_settings_changed();
 return true;
}

BB_MENU_CODE bool gba_settings_set(int row,int dir)
{
	if(row<0 || row>=GBA_SETTING_FIELDS)return false;
	int *v=field(&gba_settings,row);
	*v=row==2?(*v+GBA_COLOR_COUNT+dir)%GBA_COLOR_COUNT:row==0?(*v+3+dir)%3:row==5?(*v+11+dir)%11:!*v;
	if(game_path[0]) {   /* back at the system's value: no exception kept, a later system change reaches this game */
		if(*v==*field(&inherited,row)) overrides&=~(1u<<row); else overrides|=1u<<row;
	}
	return gba_settings_save();
}
void gba_settings_clear(int row)
{
	if(row < 0 || row >= GBA_SETTING_FIELDS)return;
	GbaSettings defaults=GBA_SETTINGS_DEFAULT;
	*field(&gba_settings,row)=*field(game_path[0]?&inherited:&defaults,row);
	overrides&=~(1u<<row);
	gba_settings_save();
}
BB_MENU_CODE bool gba_settings_overridden(int row)
{ return row>=0 && row<GBA_SETTING_FIELDS && game_path[0] && (overrides&(1u<<row)) && *field(&gba_settings,row)!=*field(&inherited,row); }
const char *gba_settings_source(int row)
{
	return gba_settings_overridden(row)?"Source: This game":"Source: Game Boy Advance defaults";
}

void gba_touch_fps_save_global(void)
{
 int selected=gba_touch_settings.fps;
 char saved_path[sizeof(game_path)];strcpy(saved_path,game_path);
 GbaSettings saved_settings=gba_settings;gba_touch_config saved_touch=gba_touch_settings;
 unsigned saved_overrides=overrides,saved_touch_overrides=touch_overrides;
 settings_values saved_committed=committed;bb_scope_read saved_read=game_read;
 void (*changed)(void)=gba_settings_changed;gba_settings_changed=NULL;
 game_path[0]=0;game_read=BB_SCOPE_MISSING;
 committed=(settings_values){inherited,touch_inherited,0,0};publish(&committed);
 gba_touch_settings.fps=selected;gba_settings_save();
 strcpy(game_path,saved_path);gba_settings=saved_settings;gba_touch_settings=saved_touch;
 overrides=saved_overrides;touch_overrides=saved_touch_overrides;
 committed=saved_committed;game_read=saved_read;gba_settings_changed=changed;
}
static const char *intro_path=APP_SD_ROOT "/config/touch-controls-seen-v2";
bool gba_touch_intro(void)
{
 if(!GBA_TOUCH_BUTTONS)return false;   /* no buttons to introduce */
 FILE *f=fopen(intro_path,"r");if(f){fclose(f);return false;}return true;
}
void gba_touch_intro_shown(void)
{
 mkdir(APP_SD_ROOT "/config",0777);FILE *f=safe_begin(intro_path);
 if(f){fputs("1\n",f);safe_finish(f,intro_path,true);}
}
