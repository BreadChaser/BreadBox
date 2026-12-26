#include "home_continue_worker.h"
#include "app_log.h"
#include "bb_index.h"
#include "bb_registry.h"
#include "bb_save.h"
#include "cold_code.h"
#include "last_picture.h"
#include "library.h"
#include "room.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_progress_owner.h"
#endif
#include <stdlib.h>

#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

static bool continue_cancel(void *arg)
{continue_job *j=arg;bb_index_visible_checkpoint();
 return bb_index_cancelled() || j->serial!=__atomic_load_n(j->current_serial,__ATOMIC_ACQUIRE);}


// Worker only. Never touches configuration, library storage, textures or room.
void cont_probe(void *arg)
{
 continue_job *j=arg;u64 start=svcGetSystemTick();char missing[PATH_LEN];
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 (void)bb_continue_slot_seen(true);
#endif
 if(continue_cancel(j))goto cancelled;
 if(!j->prefix[0] || !j->path[0])goto picture;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bbp_continue_toss_recover(true);
#endif
 const bb_system_t *system=bb_system_continue_adapter(j->path);
 if(system){j->system=system;j->wait_catalog=NULL;
  j->ok=system->shell->continue_path(j->path,&j->saved,continue_cancel,j);
  goto picture;}
 if(library_missing_file_cancel(j->path,missing,sizeof(missing),continue_cancel,j)) {
  j->path[0]=0;
  if(continue_cancel(j))goto cancelled;
  if(j->moved.resolve && !j->moved.resolve(j->moved.data,j->path,sizeof(j->path)))j->path[0]=0;
  if(continue_cancel(j))goto cancelled;
  if(!j->path[0] || library_missing_file_cancel(j->path,missing,sizeof(missing),continue_cancel,j))goto picture;
 }
 j->wait_catalog=NULL;
 if(continue_cancel(j))goto cancelled;
 system=bb_system_for_path(j->path);j->system=system;   // may open the game file (a ZIP's directory): worker only
 if(system && system->shell && system->shell->legacy_continue) {
  // Legacy save metadata and thumbnail, using the captured prefix.
  j->ok=system->shell->legacy_continue->read(j->prefix,&j->saved,j->pixels,&j->thumb,continue_cancel,j);
 } else if(system && system->shell && system->shell->continue_path) {
  j->ok=system->shell->continue_path(j->path,&j->saved,continue_cancel,j);
 } else if(system && system->identify && (system->continue_available || system->save)) {
  bb_content_id id={0};
  bool identified=system->identify(j->path,NULL,&id,NULL,0);
  if(continue_cancel(j))goto cancelled;
  j->ok=identified && (system->continue_available?system->continue_available(&id,&j->saved):bb_save_continue_read(system,&id,&j->saved,continue_cancel,j));
 }
picture:
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bbp_continue_toss_recover(false);
 j->slot=j->ok?bb_continue_slot_seen(false):0u;
 j->used=bb_continue_used_seen();
 if(j->slot && j->pixels)j->picture=j->thumb || bb_slot_picture(j->pixels);   /* a slot's Continue: its own picture (PS1: read beside it), or none */
 (void)bb_continue_slot_seen(true);
 if(continue_cancel(j))goto cancelled;
 if(!j->slot)
#else
 if(continue_cancel(j))goto cancelled;
#endif
 j->picture=j->thumb || (j->pixels && bb_last_picture_read(j->ok?j->path:NULL,j->pixels,continue_cancel,j));
 if(continue_cancel(j))goto cancelled;
 if(j->picture && j->pixels) {
  j->tv=malloc(256*256*2);j->card=malloc(256*256*2);
  if(j->tv && j->card)j->baked=room_scene_tv_bake(j->pixels,j->tv,j->card);
 }
 log_printf("home: Continue worker ms=%lu\n",(unsigned long)((svcGetSystemTick()-start)/(SYSCLOCK_ARM11/1000)));
 __atomic_store_n(&j->done,1,__ATOMIC_RELEASE);return;
cancelled:
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bbp_continue_toss_recover(false);
#endif
 __atomic_store_n(&j->done,2,__ATOMIC_RELEASE);
}

bool bb_home_continue_defer(continue_job *j)
{
 return j && bb_index_defer_low(cont_probe, j);
}
