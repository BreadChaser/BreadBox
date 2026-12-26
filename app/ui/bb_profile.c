#include "cold_code.h"
#include "app_policy.h"
#include "bb_profile.h"
#include "bb_controls.h"
#include "safefile.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "cold_code.h"
#include "bb_paths.h"
/* Game Boy builds (-DBB_RUNNER_GAPS): what only the Game Boy calls goes to the layout's gaps; other builds never link it. */
#ifdef BB_RUNNER_GAPS
#define BB_GB_GAP BB_MENU_CODE
#else
#define BB_GB_GAP
#endif
bool bb_profile_identifier(const char *s) {
 if(!s || !*s || strlen(s)>64)return false;
 for(;*s;s++)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='-'||*s=='_'))return false;
 return true;
}
static int choices(const bb_setting_desc *d){return d->kind==BB_SET_TOGGLE?2:d->nvalues;}
/* Controls append six virtual buttons to the physical schema. Only the
 * key and factory value differ from the first physical button. */
static inline bool touch_row(const bb_profile *p,unsigned row)
{
 return row>=BB_CONTROL_TOUCH && p->count==BB_CONTROL_ROWS && p->schema[0].category==BB_CAT_CONTROLS;
}
static BB_MENU_CODE const char *profile_key(const bb_profile *p,unsigned row)
{
 static const char keys[][7] BB_MENU_CONST={"touch0","touch1","touch2","touch3","touch4","touch5"};
 return touch_row(p,row)?keys[row-BB_CONTROL_TOUCH]:p->schema[row].key;
}
static BB_MENU_CODE int profile_default(const bb_profile *p,unsigned row)
{
 return touch_row(p,row)?bb_touch_default(row):p->schema[row].def[p->model];
}
static BB_MENU_CODE int profile_choices(const bb_profile *p,unsigned row)
{
 return choices(&p->schema[touch_row(p,row)?0:row]);
}
typedef struct { bb_profile *profile; bool game; } profile_parse;
static inline __attribute__((always_inline)) bool read_profile_values(FILE *f,void *data,bool identity) {
 profile_parse *read=data;
 bb_profile *p=read->profile;
 char line[192],key[96],extra;int v;
 while(fgets(line,sizeof(line),f)){
  if(!strchr(line,'\n') && !feof(f))return false;
  if(sscanf(line,"%95[^=]=%d %c",key,&v,&extra)!=2)continue;
  for(unsigned i=0;i<p->count;i++)if(!strcmp(key,profile_key(p,i)) && (identity || (v>=0 && v<profile_choices(p,i)))) {
   p->value[i]=v;if(read->game)p->overrides|=1u<<i;else p->system_values|=1u<<i;
  }
 }
 return true;
}
static bool read_values(FILE *f,void *data);
static BB_MENU_CODE bool read_identity_values(FILE *f,void *data){return read_profile_values(f,data,true);}

static inline __attribute__((always_inline)) void load_profile_with(bb_profile *p,const char *path,bool game,
    bool (*read_fn)(FILE *,void *))
{
 bb_profile staged=*p;
 profile_parse read={&staged,game};
 bb_scope_read result=bb_scope_load(path,read_fn,&read);
 if(result==BB_SCOPE_READ)*p=staged;
 if(game)p->game_read=result;else p->system_read=result;
}
/* Keep these ordinary inputs in control order. The identity reader below
 * must not reorder the parser before the NES runner's anchored entry. */
static __attribute__((no_reorder)) void load_profile(bb_profile *p,const char *path,bool game)
{load_profile_with(p,path,game,read_values);}
static __attribute__((no_reorder)) bool read_values(FILE *f,void *data)
{return read_profile_values(f,data,false);}
static BB_MENU_CODE void load_identity_profile(bb_profile *p,const char *path,bool game)
{load_profile_with(p,path,game,read_identity_values);}

static inline __attribute__((always_inline)) bool prepare_profile(bb_profile *p,const bbp_game *game,const char *section,
    const bb_setting_desc *schema,unsigned n,unsigned model) {
 const char *system=game->system,*key=game->key;
 memset(p,0,sizeof(*p));p->schema=schema;p->model=model==BB_NEW?BB_NEW:BB_OLD;p->count=n>BB_PROFILE_MAX?BB_PROFILE_MAX:n;
 for(unsigned i=0;i<p->count;i++)p->value[i]=profile_default(p,i);
 if(!bb_profile_identifier(system)||!bb_profile_identifier(section)||(key&& !bb_profile_identifier(key))){p->system_read=BB_SCOPE_UNREADABLE;return false;}
 bbp_make_folders(BBP_FOLDER_CONFIG,game, false);bbp_make_folders(BBP_FOLDER_GAMES,game, false);
 bbp_path(p->system_path,sizeof(p->system_path),BBP_PROFILE_SYSTEM,game,0,section);
#if BB_PROGRESS_PATHS
 bool invalid=false;
 if(key){
  int length=bbp_path(p->game_path,sizeof(p->game_path),BBP_PROFILE,game,0,section);
  invalid=length<0 || length>=(int)sizeof(p->game_path);
  if(invalid){p->game_path[0]=0;p->game_read=BB_SCOPE_UNREADABLE;}
 }
#else
 if(key)bbp_path(p->game_path,sizeof(p->game_path),BBP_PROFILE,game,0,section);
#endif
 return true;
}
#if BB_PROGRESS_PATHS
BB_MENU_CODE void bb_profile_open_game(bb_profile *p,const bbp_game *game,const char *section,
 const bb_setting_desc *schema,unsigned n,unsigned model) {
 if(!prepare_profile(p,game,section,schema,n,model))return;
#else
BB_MENU_CODE void bb_profile_open(bb_profile *p,const char *system,const char *section,const char *key,const bb_setting_desc *schema,unsigned n,unsigned model) {
 if(!prepare_profile(p,BBP_GAME(system,key),section,schema,n,model))return;
#endif
 load_profile(p,p->system_path,false);memcpy(p->inherited,p->value,sizeof(p->value));
 if(p->game_path[0])load_profile(p,p->game_path,true);
 for(unsigned i=0;i<p->count;i++)if((p->overrides&(1u<<i)) && p->value[i]==p->inherited[i])p->overrides&=~(1u<<i);   /* equal to the system's value: not an exception */
}
#if BB_PROGRESS_PATHS
BB_MENU_CODE void bb_profile_open(bb_profile *p,const char *system,const char *section,const char *key,
 const bb_setting_desc *schema,unsigned n,unsigned model) {
 bb_profile_open_game(p,BBP_GAME(system,key),section,schema,n,model);
}
#endif
BB_MENU_CODE void bb_profile_open_identity(bb_profile *p,const char *system,const char *section,
    const char *key,const bb_setting_desc *schema,unsigned n,unsigned model) {
 if(!prepare_profile(p,BBP_GAME(system,key),section,schema,n,model))return;
 load_identity_profile(p,p->system_path,false);memcpy(p->inherited,p->value,sizeof(p->value));
 if(p->game_path[0])load_identity_profile(p,p->game_path,true);
}
/* Controls files are unversioned decimal key/value records. Never rewrite a
 * future schema, a partial final record or an out-of-range value the legacy
 * reader ignored. Other settings also have free-form identity values. */
static BB_MENU_CODE bool controls_records(FILE *f,void *data)
{
 const bb_profile *p=data;
 char line[96];
 uint32_t seen=0;
 while(fgets(line,sizeof line,f)) {
  char *eq=strchr(line,'=');
  if(!eq)return false;
  *eq++=0;
  unsigned row=0;
  while(row<p->count && strcmp(line,profile_key(p,row)))row++;
  if(row==p->count || (seen&(1u<<row)))return false;
  seen|=1u<<row;
  if(*eq<'0' || *eq>'9')return false;
  int value=0;
  while(*eq>='0' && *eq<='9') {
   value=value*10+*eq++-'0';
   if(value>=profile_choices(p,row))return false;
  }
  if(*eq=='\r')eq++;
  if(*eq!='\n')return false;
 }
 return true;
}
static bool save(bb_profile *p) {
 if(!p->game_path[0] && bbp_family_blocked(true))return false;
 const char *path=p->game_path[0]?p->game_path:p->system_path;if(!*path || !bb_profile_writable(p))return false;
 if(p->count==BB_CONTROL_ROWS && p->schema[0].category==BB_CAT_CONTROLS &&
    !bb_scope_can_write(bb_scope_load(path,controls_records,p)))return false;
 FILE *f=safe_begin(path);if(!f)return false;
 for(unsigned i=0;i<p->count;i++)if((p->game_path[0]?p->overrides:p->system_values)&(1u<<i))if(fprintf(f,"%s=%d\n",profile_key(p,i),p->value[i])<0)return safe_finish(f,path,false);
 return safe_finish(f,path,true);
}
/* Apply one choice atomically. A catalogue identity stays explicit at
 * game scope, while a stepped choice can return to its inherited value. */
static BB_MENU_CODE bool store_choice(bb_profile *p,unsigned i,int value,bool explicit_game) {
 int old=p->value[i];uint32_t overrides=p->overrides,system=p->system_values;
 uint32_t bit=1u<<i;
 p->value[i]=value;
 if(p->game_path[0]) {
  if(explicit_game || value!=p->inherited[i])p->overrides|=bit;
  else p->overrides&=~bit;
 } else {
  if(value==profile_default(p,i))p->system_values&=~bit;
  else p->system_values|=bit;
 }
 if(save(p))return true;
 bb_scope_report_failure();
 p->value[i]=old;p->overrides=overrides;p->system_values=system;return false;
}
BB_MENU_CODE bool bb_profile_change(bb_profile *p,unsigned i,int dir) {
 if(i>=p->count)return false;
 int n=profile_choices(p,i);
 return n && store_choice(p,i,(p->value[i]+n+(dir<0?-1:1))%n,false);
}
BB_MENU_CODE bool bb_profile_set(bb_profile *p,unsigned i,int value) {
 return i<p->count && store_choice(p,i,value,true);
}
bool bb_profile_clear(bb_profile *p,unsigned i) {
 if(i>=p->count)return false;
 return store_choice(p,i,p->game_path[0]?p->inherited[i]:profile_default(p,i),false);
}
BB_GB_GAP const char *bb_profile_source(const bb_profile *p,unsigned i) {
 if(i>=p->count)return "";
 return p->game_path[0]&&(p->overrides&(1u<<i))?"Source: This game":(p->system_values&(1u<<i))?"Source: System defaults":"Source: Built-in default";
}
