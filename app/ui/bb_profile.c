#include "cold_code.h"
#include "app_policy.h"
#include "bb_profile.h"
#include "safefile.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "cold_code.h"
/* Game Boy builds (-DBB_RUNNER_GAPS): what only the Game Boy calls goes to the layout's gaps; other builds never link it. */
#ifdef BB_RUNNER_GAPS
#define BB_GB_GAP BB_MENU_CODE
#else
#define BB_GB_GAP
#endif
static bool identifier(const char *s) {
 if(!s || !*s || strlen(s)>64)return false;
 for(;*s;s++)if(!((*s>='a'&&*s<='z')||(*s>='A'&&*s<='Z')||(*s>='0'&&*s<='9')||*s=='-'||*s=='_'))return false;
 return true;
}
static int choices(const bb_setting_desc *d){return d->kind==BB_SET_TOGGLE?2:d->nvalues;}
typedef struct { bb_profile *profile; bool game; } profile_parse;
static bool read_values(FILE *f,void *data) {
 profile_parse *read=data;
 bb_profile *p=read->profile;
 char line[192],key[96],extra;int v;
 while(fgets(line,sizeof(line),f)){
  if(!strchr(line,'\n') && !feof(f))return false;
  if(sscanf(line,"%95[^=]=%d %c",key,&v,&extra)!=2)continue;
  for(unsigned i=0;i<p->count;i++)if(!strcmp(key,p->schema[i].key) && v>=0 && v<choices(&p->schema[i])) {
   p->value[i]=v;if(read->game)p->overrides|=1u<<i;else p->system_values|=1u<<i;
  }
 }
 return true;
}
static void load_profile(bb_profile *p,const char *path,bool game)
{
 bb_profile staged=*p;
 profile_parse read={&staged,game};
 bb_scope_read result=bb_scope_load(path,read_values,&read);
 if(result==BB_SCOPE_READ)*p=staged;
 if(game)p->game_read=result;else p->system_read=result;
}
BB_MENU_CODE void bb_profile_open(bb_profile *p,const char *system,const char *section,const char *key,const bb_setting_desc *schema,unsigned n,unsigned model) {
 memset(p,0,sizeof(*p));p->schema=schema;p->model=model==BB_NEW?BB_NEW:BB_OLD;p->count=n>BB_PROFILE_MAX?BB_PROFILE_MAX:n;
 for(unsigned i=0;i<p->count;i++)p->value[i]=schema[i].def[model==BB_NEW?BB_NEW:BB_OLD];
 if(!identifier(system)||!identifier(section)||(key&& !identifier(key))){p->system_read=BB_SCOPE_UNREADABLE;return;}
 mkdir(APP_SD_ROOT "/config",0777);mkdir(APP_SD_ROOT "/games",0777);
 char dir[128];snprintf(dir,sizeof(dir),APP_SD_ROOT "/games/%s",system);mkdir(dir,0777);
 snprintf(p->system_path,sizeof(p->system_path),APP_SD_ROOT "/config/%s-%s.ini",system,section);
 if(key)snprintf(p->game_path,sizeof(p->game_path),"%s/%s-%s.ini",dir,key,section);
 load_profile(p,p->system_path,false);memcpy(p->inherited,p->value,sizeof(p->value));
 if(p->game_path[0])load_profile(p,p->game_path,true);
 for(unsigned i=0;i<p->count;i++)if((p->overrides&(1u<<i)) && p->value[i]==p->inherited[i])p->overrides&=~(1u<<i);   /* equal to the system's value: not an exception */
}
static bool save(bb_profile *p) {
 const char *path=p->game_path[0]?p->game_path:p->system_path;if(!*path || !bb_profile_writable(p))return false;
 FILE *f=safe_begin(path);if(!f)return false;
 for(unsigned i=0;i<p->count;i++)if((p->game_path[0]?p->overrides:p->system_values)&(1u<<i))fprintf(f,"%s=%d\n",p->schema[i].key,p->value[i]);
 return safe_finish(f,path,true);
}
BB_MENU_CODE bool bb_profile_change(bb_profile *p,unsigned i,int dir) {
 if(i>=p->count || !choices(&p->schema[i]))return false;
 int old=p->value[i];uint32_t overrides=p->overrides,system=p->system_values;
 p->value[i]=(old+choices(&p->schema[i])+(dir<0?-1:1))%choices(&p->schema[i]);
 /* a value equal to the one it would have without the exception (the system's, or the built-in default) keeps no exception */
 if(p->game_path[0]){if(p->value[i]==p->inherited[i])p->overrides&=~(1u<<i);else p->overrides|=1u<<i;}
 else {if(p->value[i]==p->schema[i].def[p->model])p->system_values&=~(1u<<i);else p->system_values|=1u<<i;}
 if(save(p))return true;
 p->value[i]=old;p->overrides=overrides;p->system_values=system;return false;
}
bool bb_profile_clear(bb_profile *p,unsigned i) {
 if(i>=p->count)return false;
 int old=p->value[i];uint32_t mask=p->overrides,system=p->system_values;
 p->value[i]=p->game_path[0]?p->inherited[i]:p->schema[i].def[p->model];p->overrides&=~(1u<<i);if(!p->game_path[0])p->system_values&=~(1u<<i);
 if(save(p))return true;
 p->value[i]=old;p->overrides=mask;p->system_values=system;return false;
}
BB_GB_GAP const char *bb_profile_source(const bb_profile *p,unsigned i) {
 if(i>=p->count)return "";
 return p->game_path[0]&&(p->overrides&(1u<<i))?"Source: This game":(p->system_values&(1u<<i))?"Source: System defaults":"Source: Built-in default";
}
