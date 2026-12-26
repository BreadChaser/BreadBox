#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>
#include "bb_system.h"
#include "app_policy.h"
#include "gba_settings_snapshot.h"
#include "gba_color.h"
#include "gba_touch.h"
#include "safefile.h"
#include "gba_saveid.h"
#include "config_scope.h"
#include "cold_code.h"
#include "ui_words.h"
#include "bb_paths.h"

BB_MENU_CODE int control_cartridge_fps(void) {return gba_touch_settings.fps;}

GbaSettings gba_settings = { 1, 0, 0, 0, 1, 5, 1, 0, 0 };
void (*gba_settings_changed)(void);
bool gba_settings_solar_game;
#if BB_PROGRESS_PATHS
static PSX3D_COLD bool gba_system_path(char *out, size_t cap)
{
 int length=bbp_path(out,cap,BBP_CONFIG_SYSTEM,BBP_GAME(GBA_SYSTEM_ID,NULL),0,NULL);
 return length>0 && length<(int)cap;
}
#else
static const char *system_path = BBP_SYSTEM_CONFIG(GBA_SYSTEM_ID);
#endif
static char game_path[512];
static unsigned overrides;
/* The frozen setup reads four reserved fields. Never load or save them. */
gba_touch_config gba_touch_settings={{-1,-1,-1,-1},0,0};
/* The fixed color window includes this snapshot validator before the
 * stereo helpers. Only field 5 reaches it. Keep its compiled layout. */
#define FROZEN_DEFAULT ((gba_touch_config){{8,0,18,20},0,0})
static inline int gba_touch_validate(unsigned field,int value)
{
 if(field==4)return -1;   /* retired, keep the FPS index and frozen layout */
 if(field==5)return value>=0 && value<=2?value:0;
 if(value==-1 || value==0 || (value>=2 && value<=8) || value==10 || value==11 || (value>=16 && value<=20))return value;
 return field<4?FROZEN_DEFAULT.binding[field]:-1;
}
static gba_touch_config touch_default(void)
{
 gba_touch_config d=FROZEN_DEFAULT;
 for(unsigned i=0;i<4;i++)d.binding[i]=-1;
 return d;
}
static bool touch_stored(unsigned i){return i<6 && i!=4 && i==5;}
static gba_touch_config touch_inherited;
static unsigned touch_overrides;
static const char *const touch_keys[]={[5]="show_fps"};
static int *touch_field(gba_touch_config *c,unsigned i) {return i<4?&c->binding[i]:&c->fps;}
BB_MENU_CODE bool gba_touch_overridden(unsigned i) {gba_touch_config defaults=touch_default();return touch_stored(i) && (game_path[0]?((touch_overrides&(1u<<i)) && *touch_field(&gba_touch_settings,i)!=*touch_field(&touch_inherited,i)):(*touch_field(&gba_touch_settings,i)!=*touch_field(&defaults,i)));}   /* an exception only while it differs from the system's value */
bool gba_touch_inherited(unsigned i,int *value) {if(!touch_stored(i))return false;*value=*touch_field(&touch_inherited,i);return true;}
BB_MENU_CODE void gba_touch_setting_set(unsigned i,int value) {
 if(!touch_stored(i))return;
 *touch_field(&gba_touch_settings,i)=gba_touch_validate(i,value);
 if(game_path[0]) {   /* back at the system's value: no exception kept */
  if(*touch_field(&gba_touch_settings,i)==*touch_field(&touch_inherited,i))touch_overrides&=~(1u<<i);else touch_overrides|=1u<<i;
 }
 gba_settings_save();
}
void gba_touch_setting_clear(unsigned i) {
 if(!touch_stored(i))return;
 gba_touch_config defaults=touch_default();
 *touch_field(&gba_touch_settings,i)=*touch_field(game_path[0]?&touch_inherited:&defaults,i);
 touch_overrides&=~(1u<<i);gba_settings_save();
}
static GbaSettings inherited;
static int *field(GbaSettings *s,int row) {
	return row==0?&s->screen_size:row==1?&s->smoothing:row==2?&s->color_correction:row==3?&s->frame_blend:row==4?&s->stereo:row==5?&s->solar:&s->rewind;
}
static const char *keys[]={"screen_size","smoothing","color_correction","frame_blend","stereo","solar","rewind"};
typedef gba_settings_values settings_values;
enum { DIM_BIT=1u<<6 };
static int dim,inherited_dim;
static settings_values committed;
static bb_scope_read system_read=BB_SCOPE_UNREADABLE,game_read;
static bool save_failed;

static settings_values current_values(void)
{return (settings_values){gba_settings,gba_touch_settings,overrides,touch_overrides,dim};}

static void publish(const settings_values *v)
{
 gba_settings=v->picture;gba_touch_settings=v->touch;
 dim=v->dim;overrides=v->picture_mask;touch_overrides=v->touch_mask;
}

const char *gba_settings_problem(void)
{
 if(!bb_scope_can_write(system_read) || !bb_scope_can_write(game_read))return UI_SETTINGS_UNAVAILABLE;
 return save_failed?UI_CHECK_SD_RETRY:NULL;
}

static BB_MENU_CODE bool parse_settings(FILE *f, void *data)
{
 settings_values *v=data;
 char line[96],key[48];int value;
 while(fgets(line,sizeof(line),f)){
  if(!strchr(line,'\n') && !feof(f))return false;
  if(sscanf(line,"%47[^=]=%d",key,&value)!=2)continue;
  if(!strcmp(key,"auto_dim_bottom") && value>=BB_DIM_AUTO && value<=BB_DIM_OFF){
   v->dim=value;v->touch_mask|=DIM_BIT;
  }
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

__attribute__((noinline,section(".bb_menu.text.gba_settings_snapshot_read"))) void gba_settings_snapshot_read(gba_settings_snapshot *s, const char *identity, const char *folder)
{
 s->system=(settings_values){.picture=GBA_SETTINGS_DEFAULT,.touch=touch_default()};
 settings_values values=s->system;
#if BB_PROGRESS_PATHS
 char system[512];
 s->system_read=gba_system_path(system,sizeof system)?bb_scope_load(system,parse_settings,&values):BB_SCOPE_UNREADABLE;
#else
 (void)folder;
 s->system_read=bb_scope_load(system_path,parse_settings,&values);
#endif
 if(s->system_read==BB_SCOPE_READ){
  values.picture_mask=values.touch_mask=0;
  s->system=values;
 }
 s->game=s->system;
 s->game_read=BB_SCOPE_MISSING;
 s->path[0]=0;
 if(!identity)return;
 bbp_game game={.system=GBA_SYSTEM_ID,.key=identity
#if BB_PROGRESS_PATHS
  ,.progress_dir=folder
#endif
 };
 int length=bbp_path(s->path,sizeof(s->path),BBP_CONFIG_GAME,&game,0,NULL);
 if(length<=0 || length>=(int)sizeof(s->path)){s->path[0]=0;s->game_read=BB_SCOPE_UNREADABLE;return;}
 values=s->system;
 s->game_read=bb_scope_load(s->path,parse_settings,&values);
 if(s->game_read==BB_SCOPE_READ)s->game=values;
}

__attribute__((noinline,section(".bb_menu.text.gba_settings_snapshot_apply"))) void gba_settings_snapshot_apply(const gba_settings_snapshot *s, bool game)
{
 strcpy(game_path,game?s->path:"");
 system_read=s->system_read;
 game_read=game?s->game_read:BB_SCOPE_MISSING;
 inherited_dim=s->system.dim;
 inherited=s->system.picture;
 touch_inherited=s->system.touch;
 committed=game?s->game:s->system;
 save_failed=false;
 publish(&committed);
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
 dim=BB_DIM_AUTO;
 game_path[0]=0;overrides=touch_overrides=0;
 gba_touch_settings=touch_default();
 gba_settings=GBA_SETTINGS_DEFAULT;
#if BB_PROGRESS_PATHS
 char path[512];
 system_read=gba_system_path(path,sizeof path)?read_settings(path,false):BB_SCOPE_UNREADABLE;
#else
 system_read=read_settings(system_path,false);
#endif
 game_read=BB_SCOPE_MISSING;
 inherited_dim=dim;inherited=gba_settings;touch_inherited=gba_touch_settings;
 committed=current_values();save_failed=false;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
PSX3D_COLD void gba_settings_for_progress(const char *path,const char *identity,const char *folder)
#else
PSX3D_COLD void gba_settings_for_identity(const char *path, const char *identity)
#endif
{
 gba_settings_load();
 /* The verified owner decides the scope (gba_saveid_open); legacy copies are
  * adopted once by the save family (gba_legacy.c), never here. */
 char id[GBA_ID_LEN];
 if(!identity && !gba_saveid_open(path,id))game_read=BB_SCOPE_UNREADABLE;
 else {
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  const bbp_game game={.system=GBA_SYSTEM_ID,.key=identity?identity:id,.progress_dir=folder};
  int length=bbp_path(game_path,sizeof(game_path),BBP_CONFIG_GAME,&game,0,NULL);
  if(length<0 || length>=(int)sizeof(game_path)){game_path[0]=0;game_read=BB_SCOPE_UNREADABLE;}
  else game_read=read_settings(game_path,true);
#else
  bbp_path(game_path,sizeof(game_path),BBP_CONFIG_GAME,BBP_GAME(GBA_SYSTEM_ID,identity?identity:id),0,NULL);
  game_read=read_settings(game_path,true);
#endif
 }
 committed=current_values();
 if(gba_settings_changed)gba_settings_changed();
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
PSX3D_COLD void gba_settings_for_identity(const char *path,const char *identity)
{
 gba_settings_for_progress(path,identity,gba_saveid_progress_folder(identity));
}
#endif
void gba_settings_for_game(const char *path)
{
	gba_settings_for_identity(path,NULL);
}
static PSX3D_COLD bool write_settings(void)
{
 if(!game_path[0] && bbp_family_blocked(true))return false;
 if(!bb_scope_can_write(system_read) || !bb_scope_can_write(game_read))return false;
#if BB_PROGRESS_PATHS
 char sys_buf[512];
 const char *path=game_path[0]?game_path:(gba_system_path(sys_buf,sizeof sys_buf)?sys_buf:NULL);
 if(!path)return false;
 if(!game_path[0])mkdir(bbp_settings_dir(),0777);
 else if(!bbp_new_state_base(game_path))mkdir(BBP_CONFIG_DIR,0777);
#else
 mkdir(BBP_CONFIG_DIR,0777);
 const char *path=game_path[0]?game_path:system_path;
#endif
 FILE *f=safe_begin(path);if(!f)return false;
 for(int i=0;i<GBA_SETTING_FIELDS;i++) if(i!=GBA_SET_STEREO && (!game_path[0] || (overrides&(1u<<i))))
  fprintf(f,"%s=%d\n",keys[i],*field(&gba_settings,i));
 gba_touch_config defaults=touch_default();
 for(unsigned i=0;i<6;i++)if(touch_stored(i) && (game_path[0]?(touch_overrides&(1u<<i)):(*touch_field(&gba_touch_settings,i)!=*touch_field(&defaults,i))))
  fprintf(f,"%s=%d\n",touch_keys[i],*touch_field(&gba_touch_settings,i));
 if(game_path[0]?(touch_overrides&DIM_BIT)!=0:dim!=0)fprintf(f,"auto_dim_bottom=%d\n",dim);
 return safe_finish(f,path,!ferror(f));
}

PSX3D_COLD bool gba_settings_save(void)
{
 save_failed=!write_settings();
 if(save_failed){publish(&committed);bb_scope_report_failure();return false;}
 committed=current_values();
 if(!game_path[0]){inherited_dim=dim;inherited=gba_settings;touch_inherited=gba_touch_settings;}
 if(gba_settings_changed)gba_settings_changed();
 return true;
}

BB_MENU_CODE int gba_dim_preference(int command)
{
 if(command==BB_DIM_READ)return dim;
 if(command==BB_DIM_SOURCE)return !!(touch_overrides&DIM_BIT);
 dim=command==BB_DIM_CLEAR?(game_path[0]?inherited_dim:BB_DIM_AUTO):command;
 if(game_path[0] && dim!=inherited_dim)touch_overrides|=DIM_BIT;
 else touch_overrides&=~DIM_BIT;
 return gba_settings_save();
}

/* The game path stays bound to the launch. Keep the cartridge values aside
 * while the existing atomic writer addresses the system file. */
BB_MENU_CODE void gba_scope_swap(gba_settings_snapshot *held,bool system)
{
 if(system){
  strcpy(held->path,game_path);
  held->game=current_values();
  game_path[0]=0;
  committed=(settings_values){inherited,touch_inherited,0,0,inherited_dim};
 }else{
  strcpy(game_path,held->path);
  committed=held->game;
  for(int i=0;i<GBA_SETTING_FIELDS;i++)
   if(!(committed.picture_mask&(1u<<i)))*field(&committed.picture,i)=*field(&inherited,i);
  if(!(committed.touch_mask&(1u<<5)))committed.touch.fps=touch_inherited.fps;
  if(!(committed.touch_mask&DIM_BIT))committed.dim=inherited_dim;
 }
 publish(&committed);
 if(!system && gba_settings_changed)gba_settings_changed();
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
 committed=(settings_values){inherited,touch_inherited,0,0,inherited_dim};publish(&committed);
 gba_touch_settings.fps=selected;gba_settings_save();
 strcpy(game_path,saved_path);gba_settings=saved_settings;gba_touch_settings=saved_touch;
 overrides=saved_overrides;touch_overrides=saved_touch_overrides;
 dim=saved_committed.dim;committed=saved_committed;game_read=saved_read;gba_settings_changed=changed;
}
#if BB_PROGRESS_PATHS
#define intro_path bbp_touch_intro_marker()
#else
static const char *intro_path=BBP_TOUCH_INTRO_MARKER;
#endif
bool gba_touch_intro(void){return false;}
/* Its plain text keeps its trunk size in every build: it shares the fixed GBA color hole with pinned GBA 3D helpers. */
void gba_touch_intro_shown(void)
{
 const char *path=intro_path;
 if(!bbp_family_ready(true))return;
 FILE *f=safe_begin(path);
 if(f){fputs("1\n",f);safe_finish(f,path,true);}
}
