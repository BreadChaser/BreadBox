/* Registry/session operations run only on menu actions and launch/stop. */
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <strings.h>
#include <sys/stat.h>
#include "page_turn.h"
#include "app_policy.h"
#include "bb_registry.h"
#include "bb_index.h"
/* Weak: the host suites that build this file without the index count as settled. */
bb_index_status_t bb_index_status(void) __attribute__((weak));
const char *bb_index_root(void) __attribute__((weak));
#ifdef __3DS__
#include "cold_code.h"
#endif
#ifndef BB_FRAME_SPEED
#define BB_FRAME_SPEED
#endif
#ifndef BB_LATE_BSS
#define BB_LATE_BSS
#endif
#ifndef BB_LATE_COLD
#define BB_LATE_COLD __attribute__((noinline))
#endif
#ifndef BB_MENU_CODE
#define BB_MENU_CODE __attribute__((noinline))
#endif
#ifdef __3DS__
#define SESSION_COLD __attribute__((optimize("Oz")))
#else
#define SESSION_COLD
#endif
#ifndef BB_COLD_SIZE
#define BB_COLD_SIZE
#endif
/* Game Boy builds (-DBB_RUNNER_GAPS): what only the Game Boy calls goes to the layout's gaps; other builds never link it. */
#ifdef BB_RUNNER_GAPS
#define BB_GB_GAP BB_MENU_CODE
#else
#define BB_GB_GAP
#endif
static const bb_system_t *active;
static bool resume_requested;
bool bb_session_resume_requested(void){return resume_requested;}
bool bb_session_stereo;
BB_FRAME_SPEED const bb_system_t *bb_session_system(void) { return active; }
BB_FRAME_SPEED bool bb_session_active(void) { return active!=NULL; }
#if BB_PROGRESS_PATHS
BB_MENU_CODE const char *bb_session_progress_folder(const char *key)
{
 return key && active && active->shell && active->shell->progress_folder ? active->shell->progress_folder(key) : NULL;
}
#endif
/* Only the active game can own the extra Pause Undo row. */
#include "bb_session_undo.h"
void (*bb_session_undo)(void) BB_LATE_BSS;
SESSION_COLD BB_MENU_CODE bool bb_session_begin(const bb_system_t *s,const bb_launch *l)
{
 (void)l;
 if(active || !s || s->abi!=BB_SYSTEM_ABI)return false;
 if(!(s->models & (1u<<bb_platform_model())))return false;
 if(!bb_platform_release_menu())return false;
 for(unsigned i=0;i<bb_system_count;i++) {
  const bb_shell_ops *ops=bb_systems[i]->shell;
  if(ops && ops->release_menu)ops->release_menu();
 }
 if(!bb_platform_budget(s)) {bb_platform_restore_menu();return false;}
 bb_session_undo=NULL;
 active=s;
 if(!bb_platform_claim(s)) {active=NULL;bb_platform_restore_menu();return false;}
 bb_session_stereo=false;return true;
}
/* A thread the app could not stop: nothing it can still touch is freed or released from
 * then on (a system's arena, its menus), and main ends the process at once (exit_terminal). */
static bool abandoned;
void bb_exit_abandon(void) { __atomic_store_n(&abandoned,true,__ATOMIC_RELEASE); }
bool bb_exit_abandoned(void) { return __atomic_load_n(&abandoned,__ATOMIC_ACQUIRE); }
BB_COLD_SIZE void bb_session_end(void)
{
 extern void history_session_begin(bool enable, const char *group) __attribute__((weak));
 bb_session_undo=NULL;
 if(history_session_begin)history_session_begin(false,NULL);
 if(bb_exit_abandoned()) {bb_session_stereo=false;active=NULL;return;}   /* the core's threads still use the loan */
 bb_platform_drop();bb_session_stereo=false;active=NULL;bb_platform_restore_menu();
}
void bb_session_set_stereo(bool enabled) { bb_session_stereo=enabled; }
SESSION_COLD static void normalized(const char *s,char out[128])
{
 unsigned n=0;
 for(;s && *s && n<127;s++)if((*s>='a'&&*s<='z')||(*s>='0'&&*s<='9')||(*s>='A'&&*s<='Z'))
  out[n++]=*s>='A'&&*s<='Z'?*s+32:*s;
 out[n]=0;
}
SESSION_COLD const bb_system_t *bb_system_folder(const char *name)
{
 char n[128],hint[128];normalized(name,n);
 for(unsigned i=0;i<bb_system_count;i++)for(const char *const *h=bb_systems[i]->folder_hints;h && *h;h++) {
  normalized(*h,hint);size_t len=strlen(hint);
  const char *p=n;
  if(strlen(n)>4 && n[0]>='0'&&n[0]<='9'&&n[1]>='0'&&n[1]<='9'&&n[2]>='0'&&n[2]<='9'&&n[3]>='0'&&n[3]<='9')p=n+4;
  if(!strcmp(n,hint)||(!strncmp(p,hint,len) && (!p[len] || p[len]=='v' || !strncmp(p+len,"rev",3))))return bb_systems[i];
 }
 return NULL;
}
bool bb_system_extension(const bb_system_t *s,const char *path)
{
 const char *ext=path?strrchr(path,'.'):NULL;
 for(const char *const *e=s?s->extensions:NULL;ext && e && *e;e++)
  if(!strcasecmp(ext+1,**e=='.'?*e+1:*e))return true;
 return false;
}
/* The one system whose extensions name the file, else NULL: no file is opened
 * (the menu thread asks; a content probe may read a ZIP's or a disc's directory). */
BB_LATE_COLD const bb_system_t *bb_system_by_extension(const char *path)
{
 const bb_system_t *match=NULL;
 for(unsigned i=0;i<bb_system_count;i++){
  const bb_system_t *s=bb_systems[i];
  if(!bb_system_extension(s,path))continue;
  if(match)return NULL;
  match=s;
 }
 return match;
}
const bb_system_t *bb_system_continue_adapter(const char *path)
{
 const bb_system_t *match=bb_system_by_extension(path);
 const bb_shell_ops *ops=match?match->shell:NULL;
 return ops && ops->continue_path && !ops->continue_capture && !ops->legacy_continue?match:NULL;
}
__attribute__((section(".psx3d_cold.text")))
SESSION_COLD const bb_system_t *bb_system_probe_path(const char *path,bb_entry *entry)
{
 if(!path)return NULL;
 unsigned char *head=NULL;size_t need=0,n=0;bool candidate=false;
 for(unsigned i=0;i<bb_system_count;i++)if(bb_system_extension(bb_systems[i],path)) {
  candidate=true;if(bb_systems[i]->probe_bytes>need)need=bb_systems[i]->probe_bytes;
 }
 if(!candidate)return NULL;
 /* The registry declares the header extent; never silently truncate it. */
 if(need && !(head=malloc(need)))return NULL;
 struct stat st;uint64_t size=need && !stat(path,&st)?st.st_size:0;
 FILE *f=need?fopen(path,"rb"):NULL;
 if(f){n=fread(head,1,need,f);fclose(f);}
 const bb_system_t *winner=NULL;unsigned best=0;bool tie=false;
 const char *name=strrchr(path,'/');name=name?name+1:path;
 char parent[512];snprintf(parent,sizeof(parent),"%s",path);
 char *slash=strrchr(parent,'/');if(slash)*slash=0;
 const char *folder=strrchr(parent,'/');folder=folder?folder+1:parent;
 for(unsigned i=0;i<bb_system_count;i++) {
  const bb_system_t *s=bb_systems[i];if(!bb_system_extension(s,path))continue;
  bb_entry e={0};bool hint=bb_system_folder(folder)==s;
  bb_probe_input in={.path=path,.name=name,.head=head,.head_len=n,.size=size,.folder_match=hint};
  bb_probe_result result=s->probe?s->probe(&in,&e):BB_PROBE_MAYBE;
  unsigned score=result==BB_PROBE_YES?4:result==BB_PROBE_MAYBE?1:0;
  if(score && hint)score++;
  if(score>best){winner=s;best=score;tie=false;if(entry)*entry=e;}
  else if(score && score==best)tie=true;
 }
 free(head);
 return tie?NULL:winner;
}
const bb_system_t *bb_system_for_path(const char *path) {return bb_system_probe_path(path,NULL);}
bool room_show_hands = false;
int sw_room3d = 30;   // room3d=30|60|off: the Old 3DS's room in 3D (video.c); defined here with its switch
float sw_quitturn = .7f;   // quitturn=<seconds>: the confirmed Quit's turn and fade (home.c)
SESSION_COLD bool bb_system_switch(const char *arg)
{
 if(!strcmp(arg,"roomhands=on") || !strcmp(arg,"roomhands=off")){room_show_hands=!strcmp(arg,"roomhands=on");return true;}
 if(!strncmp(arg,"quitturn=",9)){sw_quitturn=strtof(arg+9,NULL);return true;}
 if(ui_page_turn_switch(arg))return true;   // pageturn= pagetop= pagecurl= pageback= pageslow= (page_turn.c)
 if(!strncmp(arg,"room3d=",7)){sw_room3d=!strcmp(arg+7,"60")?60:!strcmp(arg+7,"off")?0:30;return true;}   // the Old's room in 3D (video.c)
 for(unsigned i=0;i<bb_system_count;i++) {
  const bb_shell_ops *s=bb_systems[i]->shell;
  if(s && s->parse_switch && s->parse_switch(arg))return true;
 }
 return false;
}
SESSION_COLD const char *bb_system_autostart(void)
{
 for(unsigned i=0;i<bb_system_count;i++) {
  const bb_shell_ops *s=bb_systems[i]->shell;
  if(s && s->autostart) {const char *path=s->autostart();if(path && *path)return path;}
 }
 return NULL;
}
int bb_system_total(void)
{
 int total=0;
 for(unsigned i=0;i<bb_system_count;i++)total+=bb_system_library_count(bb_systems[i]);
 return total;
}
/* The counts the screens print. bb_system_library_count follows the lists as they are built: it falls to 0 while a
 * launch puts the index away, and each list starts over (a game list is rebuilt from the first game) when a scan
 * replaces the index's snapshot, so the number shown jumped down and climbed again after every game. A shown count
 * only grows until the library has settled (the index finished, every list final), then it is exact: games removed
 * from the card still lower it. A different games folder starts again. Logic (is there a library, is it empty) keeps
 * using bb_system_total / bb_system_library_count. */
static int shown_floor[BB_MAX_SYSTEMS];
static uint32_t shown_root;
static bool counts_settled(void)
{
 if(bb_index_status) {   /* SCANNING from the start request to the result; IDLE while the list is put away */
  const bb_index_status_t state=bb_index_status();
  if(state==BB_INDEX_IDLE || state==BB_INDEX_SCANNING)return false;
 }
 for(unsigned i=0;i<bb_system_count;i++) {
  const bb_shell_ops *ops=bb_systems[i]->shell;
  if(ops && ops->library_final && !ops->library_final())return false;
 }
 return true;
}
static int shown_count(unsigned i,bool settled)
{
 int n=bb_system_library_count(bb_systems[i]);
 if(i>=BB_MAX_SYSTEMS)return n;
 if(settled || n>shown_floor[i])shown_floor[i]=n;
 return shown_floor[i];
}
static bool shown_start(void)
{
 uint32_t root=0;const char *p=bb_index_root?bb_index_root():NULL;   /* empty while the index is put away: the folder is unchanged */
 if(p && *p){root=2166136261u;for(;*p;p++)root=(root^(unsigned char)*p)*16777619u;}
 if(root && root!=shown_root){if(shown_root)memset(shown_floor,0,sizeof(shown_floor));shown_root=root;}
 return counts_settled();
}
int bb_system_total_shown(void)
{
 const bool settled=shown_start();int total=0;
 for(unsigned i=0;i<bb_system_count;i++)total+=shown_count(i,settled);
 return total;
}
void bb_system_counts(char *out,size_t cap)
{
 size_t used=0;if(!cap)return;out[0]=0;
 const bool settled=shown_start();
 const bb_system_t *order[BB_MAX_SYSTEMS];unsigned count=bb_system_display_order(order,BB_MAX_SYSTEMS,false);
 for(unsigned i=0;i<count && used<cap-1;i++) {
  const bb_system_t *s=order[i];unsigned k=0;while(k<bb_system_count && bb_systems[k]!=s)k++;
  int n=k<bb_system_count?shown_count(k,settled):bb_system_library_count(s);
  int wrote=snprintf(out+used,cap-used,"%s%d %s",i?" + ":"",n,s->short_name);
  if(wrote<0)return;
  if((size_t)wrote>=cap-used)return;
  used+=wrote;
 }
}

SESSION_COLD bool bb_system_init(void)
{
 for(unsigned i=0;i<bb_system_count;i++) {
  const bb_shell_ops *s=bb_systems[i]->shell;
  if(s && s->init && !s->init()) {
   while(i) {s=bb_systems[--i]->shell;if(s && s->deinit)s->deinit();}
   return false;
  }
 }
 return true;
}
SESSION_COLD void bb_system_deinit(void)
{
 for(unsigned i=bb_system_count;i;) {
  const bb_shell_ops *s=bb_systems[--i]->shell;
  if(s && s->deinit)s->deinit();
 }
}
BB_MENU_CODE void bb_system_resume(const char *path,bool enabled)
{
 resume_requested=enabled;
 const bb_system_t *s=bb_system_by_extension(path);
 if(!s)s=bb_system_for_path(path);
 if(s && s->shell && s->shell->resume)s->shell->resume(enabled);
}
BB_FRAME_SPEED const char *bb_session_title(void)
{
 return active && active->shell && active->shell->title?active->shell->title():"";
}

BB_FRAME_SPEED BB_GB_GAP void bb_session_tick(void) { if(active && active->tick)active->tick(); }
__attribute__((weak)) unsigned bb_platform_model(void) {return BB_OLD;}
int bb_setting(const bb_system_t *s,unsigned row)
{
 if(!s || row>=s->nsettings)return 0;
 return s->setting_value?s->setting_value(row):s->settings[row].def[bb_platform_model()==BB_NEW?BB_NEW:BB_OLD];
}

int bb_system_cover_id(const bb_system_t *s,int index)
{
 if(index<0 || index>=65536)return -1;
 for(unsigned i=0;i<bb_system_count;i++)if(bb_systems[i]==s)return ((int)i+1)*65536+index;
 return -1;
}

int bb_system_library_count(const bb_system_t *s)
{
 return s && s->shell && s->shell->count?s->shell->count():bb_platform_count(s);
}
