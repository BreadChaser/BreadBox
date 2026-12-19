#include "restore_internal.h"
#include "bb_save.h"
#include "ui_words.h"
#include "battery_seal.h"
#include "cold_code.h"
#include <stdlib.h>
#ifdef __3DS__
#include "ui.h"
BB_MENU_OBJECT;
#pragma GCC optimize ("Oz")
#else
int ui_confirm_pick_n(const char *,const char *,const char *const *,int,int);
#endif

/* Both put-back questions use the destructive confirmation guard. */
static int confirm_restore(const char *title,const char *body,const char *const *answers,int count,int initial)
{
 return ui_confirm_pick_n(title,body,answers,count,initial);
}

bool backup_run(restore_job *job,void (*notice)(const char *))
{
 static const restore_io io BB_MENU_TEXT_CONST={
  .reader={history_older,history_game_saves,cards_list,free},.allocate=malloc,
  .list=history_list,.archive=history_adopt_copies,.aside=bb_save_retire_continue,
  .keep=history_keep_current,.age=history_age_text,.kind=history_card_kind,.saves=cards_copy_saves,
  .format=snprintf,.ask=confirm_restore,.flush=bb_save_flush,
  .read=safe_read_exact,.verify=safe_verify,.restore=safe_restore,
#if BB_PROGRESS_PATHS
  .seal=battery_seal_write,
#endif
 };
 static const bb_overlay_imports imports={RESTORE_ABI,sizeof io,&io};
 unsigned result=0;
 if(bb_menu_overlay_call("restore",RESTORE_TAG,&imports,job,&result)!=BB_OVERLAY_OK || !result){
  /* A release failure cannot undo a published battery. Finish the reset. */
  if(!job->committed)notice(UI_BACKUPS_UNAVAILABLE);
 }
 return job->committed;
}
