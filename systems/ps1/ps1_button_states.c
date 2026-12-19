/* Quick uses Pause's state format and loader at the end of a completed
 * frame. Neither the card presenter nor the history writer runs here. */
#include "savestates.h"
#include "cold_code.h"
#include "bb_slots.h"
#define BB_DEFINE_QUICK_NOTICES
#include "quick_notices.h"
#include "statefile.h"
#include "history.h"
#include "ps1_progress_paths.h"
#include <stdlib.h>
#include <stdio.h>
#ifdef __3DS__
#include <libretro.h>
#include "emu.h"
#include "rewind.h"
#include "ps1_launch_routes.h"
#include "app_paths.h"
#endif
BB_MENU_OBJECT;
#ifdef BB_UI_FIXTURES
/* The rapid-input link has more space for code than for constants. */
BB_MENU_TEXT_STRINGS;
#endif
#pragma GCC optimize ("Os")

static bool quick_write(const char *path)
{
 safe_format_t fmt=emu_prepare_state_load();
 void *buf=fmt.size?malloc(fmt.size):NULL;
 if(!buf)return false;
 state_reason=STATE_WHY_MANUAL;
 bool ok=retro_serialize(buf,fmt.size) && state_seal(buf,fmt.size) && safe_write(path,&fmt,buf,false);
 free(buf);
 return ok;
}

#include "bb_session_undo.h"
static void undo_quick_load(void);

/* Pause's undo_set is private. Observe its commit points instead. Archiving
 * alone is insufficient: the new state can still fail to reach disk. */
bool ps1_replacing_postcard;
extern int __real_states_backup_slot_expected(const char *,const char *,hist_entry_t *,const states_token_t *);
int __wrap_states_backup_slot_expected(const char *path,const char *group,hist_entry_t *old,const states_token_t *token)
{
 int result=__real_states_backup_slot_expected(path,group,old,token);
 ps1_replacing_postcard=result>0;
 return result;
}

extern int __real_states_run(bool,const char *,const char *,int *,states_pick_t *);
int __wrap_states_run(bool saving,const char *prefix,const char *title,int *slot,states_pick_t *pick)
{
 int page=__real_states_run(saving,prefix,title,slot,pick);
 if(states_deleted.done)bb_session_undo=NULL;
 return page;
}

static const char *quick_run(const char *prefix,unsigned command)
{
 char path[SAFE_PATH_CAP],undo_path[SAFE_PATH_CAP];
 int n=ps1_progress_slot_path(path,sizeof path,prefix,BB_PS1_QUICK,false);
 int m=snprintf(undo_path,sizeof undo_path,ps1_progress_is_routed(prefix)?"%s/Undo.state":"%s.stu",prefix);
 const char *failed=quick_failed;
 if((unsigned)n>=sizeof path || (unsigned)m>=sizeof undo_path)return failed;
 if(command!=8)bb_quick_wait(command==2,true);
 if(command==2) {
  if(!quick_write(path))return failed;
  history_budget_invalidate();
  return quick_saved;
 }
 bool undoing=command==8;
 states_token_t token;
 if(!undoing) {
  u32 saved;
  state_probe(prefix,BB_PS1_QUICK,&saved,&token,true,0);
  if(token.kind==STATES_TOKEN_EMPTY)return quick_missing;
  if(token.kind==STATES_TOKEN_NONE)return failed;
  /* Free the pre-load snapshot before the loader reserves its block. */
  if(!quick_write(undo_path))return "Could not keep Undo";
  bb_undo_mark();bb_session_undo=undo_quick_load;
 }
 const char *alert,*msg;
 bool partly;
 bool ok=states_load_expected(undoing?undo_path:path,-99,false,undoing?NULL:&token,
                              NULL,NULL,NULL,retro_unserialize,&alert,&msg,&partly);
 if(partly)retro_reset();
 if(ok || partly)rewind_reset();
 if(alert)emu_osd_alert(alert);
 if(!ok)return alert?NULL:failed;
 bb_session_undo=undoing?NULL:undo_quick_load;
 return undoing?"Undid load":quick_loaded;
}

#ifdef __3DS__
#include "app_config.h"
#include "app_input.h"
static void ps1_quick(unsigned command)
{
 char prefix[SAFE_PATH_CAP];
 const char *key=config_game_key();
 if(!key)return;
 int n=PS1_ROUTE_PATH(prefix,sizeof prefix,PSX3D_STATE_DIR,key,"");
 if((unsigned)n>=sizeof prefix)return;
 const char *msg=quick_run(prefix,command);
 if(msg)emu_osd(msg);
}
static void undo_quick_load(void){ps1_quick(8);}
void input_buttons_commit(void)
{
 unsigned cmd=bb_button_command;
 bb_button_command=0;
 ps1_quick(cmd);
}
#endif
