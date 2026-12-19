// Continue snapshots: the UI captures names only; all SD reads run on the index worker's low lane (an unavailable worker leaves the last one up).
#include "home_continue_worker.h"
static continue_job *continue_work;static unsigned continue_serial,continue_asked,continue_key;
static bool continue_pending, continue_answered, continue_wait_saves;
static BB_LATE_BSS const bb_shell_ops *continue_wait_catalog;
BB_LATE_BSS static u16 *continue_pixels;BB_LATE_BSS static bool continue_pixels_fixed;   // fixed: the permanent boot buffer (home_continue_init)
static bool continue_picture, continue_same;HOME_SLOTS_SEEN;   // Save Slots: the slots' change epoch cont_poll last saw
static u16 *continue_tv, *continue_card;static const bb_system_t *continue_system;   // the published game's system
static BB_MENU_CODE bool home_continue_ready(void)
{
 return cont_ok && !continue_pending && !continue_work && !continue_wait_catalog && home_cont_shown==home_cont_snap;
}
__attribute__((noinline, section(".bb_menu.text.cont_request_refresh")))
void cont_request_refresh(void)
{
 __atomic_add_fetch(&continue_serial,1,__ATOMIC_RELEASE);
 continue_wait_catalog=NULL;
 continue_pending=true;
}
// Main thread: immutable inputs in, completed snapshot out; no filesystem or synchronous fallback, on entry, reveal and Settings return too.
/* Publish the picture: copied into the boot buffer (home_continue_init), else the job's block taken over. */
BB_MENU_CODE static void continue_take_pixels(continue_job *j)
{if(continue_pixels_fixed){if(j->pixels)memcpy(continue_pixels,j->pixels,BB_PICTURE_W*BB_PICTURE_H*2);free(j->pixels);}
 else{free(continue_pixels);continue_pixels=j->pixels;} j->pixels=NULL;}
static __attribute__((noinline, optimize("Oz"), section(".bb_menu.text.cont_poll")))
bool cont_poll(void)
{
 bool changed=false;HOME_SLOTS_FOLLOW();
 unsigned epoch=bb_later_epoch(),key=bb_home_continue_key();
 if(continue_asked!=epoch || (!continue_work && continue_key!=key))continue_pending=true;
 if(continue_work && __atomic_load_n(&continue_work->done,__ATOMIC_ACQUIRE)) {
  continue_job *j=continue_work;
  if(j->epoch!=epoch || j->key!=key)continue_pending=true;
  else if(j->done==1 && j->serial==__atomic_load_n(&continue_serial,__ATOMIC_ACQUIRE)) {
   continue_key=j->key;
   continue_wait_catalog=j->wait_catalog;
   if(continue_wait_catalog && !j->ok)goto release;   // the catalog can still supply the launch path
   if (!j->ok && (j->during_save_move || bb_setup_moving_saves())) {
    continue_wait_saves=true;
    continue_pending=true;
    goto release;
   }
   continue_answered=true;
   u64 start=svcGetSystemTick();
   if(cont_tex_ok){video_gpu_idle();C3D_TexDelete(&cont_tex);}
   cont_tex_ok=false;cont_ok=j->ok;cont_saved=j->saved;continue_system=j->system;HOME_CONTINUE_SLOT(j,home_slot,home_slot_chosen,home_cont_slot);HOME_SLOTS_FRESH();
   memcpy(cont_path,j->path,sizeof(cont_path));
   memcpy(continue_save,j->save,sizeof(continue_save));
   memcpy(continue_title,j->title,sizeof(continue_title));
   continue_same=continue_picture && j->picture && continue_pixels && j->pixels &&
    !memcmp(continue_pixels,j->pixels,BB_PICTURE_W*BB_PICTURE_H*2);
   continue_take_pixels(j);
   free(continue_tv);free(continue_card);continue_tv=continue_card=NULL;
   if(j->baked){continue_tv=j->tv;continue_card=j->card;j->tv=j->card=NULL;}
   continue_picture=j->picture;
   if(j->thumb && continue_card)cont_tex_ok=room_scene_picture_upload(&cont_tex,continue_card);
   changed=true;
   log_printf("home: Continue publish us=%lu\n",(unsigned long)((svcGetSystemTick()-start)/(SYSCLOCK_ARM11/1000000)));
  }
 release:
  if(j->moved.release)j->moved.release(j->moved.data);
  free(j->pixels);free(j->tv);free(j->card);free(j);continue_work=NULL;
 }
 /* A missing generated playlist can be rebuilt once the catalog settles.
  * An intact launch path stays available while the index is still building. */
 if(continue_wait_catalog && continue_wait_catalog->library_final()){
  continue_wait_catalog=NULL;
  continue_pending=true;
 }
 if(continue_wait_saves)continue_wait_saves=bb_setup_moving_saves();
 // The worker reads what the save writer produces: only once its jobs for it have settled (home_gate.c)
 if(continue_pending && !continue_work && !continue_wait_saves && (continue_asked==epoch || bb_later_continue_idle())) {
  continue_job *j=calloc(1,sizeof(*j));if(!j)return changed;
  continue_asked=j->epoch=epoch;j->key=key;
  j->serial=__atomic_load_n(&continue_serial,__ATOMIC_ACQUIRE);j->current_serial=&continue_serial;
  j->during_save_move=bb_setup_moving_saves();
  snprintf(j->path,sizeof(j->path),"%s",g_cfg.last_game_path);
  snprintf(j->save,sizeof(j->save),"%s",g_cfg.last_game_save);
  snprintf(j->title,sizeof(j->title),"%s",g_cfg.last_game);
  cont_capture_prefix(j->prefix,sizeof(j->prefix));
  // Owned inputs only, by extension: probing (a disc's or ZIP's directory) and path resolution stay on the worker.
  const bb_system_t *system=bb_system_by_extension(j->path);
  const bb_shell_ops *shell=system?system->shell:NULL;
  if(shell && shell->continue_capture){
   bool cached=!strncasecmp(j->path,BBP_CACHE_DIR "/",sizeof BBP_CACHE_DIR) ||
    !strncasecmp(j->path,BBP_LEGACY_PLAYLIST_DIR "/",sizeof BBP_LEGACY_PLAYLIST_DIR);
   if(cached && j->prefix[0] && shell->library_final && !shell->library_final())j->wait_catalog=shell;
   else shell->continue_capture(j->title,cached?j->save:NULL,&j->moved);
  }
  j->pixels=malloc(BB_PICTURE_W*BB_PICTURE_H*2);
  if(!bb_index_defer_low(cont_probe,j)){
   if(j->moved.release)j->moved.release(j->moved.data);
   free(j->pixels);free(j);return changed;
  }
  continue_work=j;continue_pending=false;
 }
 return changed;
}
// Boot: the one kept Continue picture sits low in the heap, not in a fresh block per game (split the Old's heap).
BB_MENU_CODE void home_continue_init(void)
{if(!continue_pixels)continue_pixels_fixed=(continue_pixels=malloc(BB_PICTURE_W*BB_PICTURE_H*2))!=NULL;}
// Called after index shutdown, never on a Library/Settings visit. A timed-out
// shutdown may still own a callback: cancel it but leave its buffers/map alive.
static __attribute__((noinline, section(".bb_menu.text.cont_request_stop")))
void cont_request_stop(void)
{
 __atomic_add_fetch(&continue_serial,1,__ATOMIC_RELEASE);continue_pending=false;continue_wait_catalog=NULL;
}
bool home_release_cache(void)
{
 cont_request_stop();
 if(continue_work && !__atomic_load_n(&continue_work->done,__ATOMIC_ACQUIRE))return false;
 if(continue_work){
  continue_job *j=continue_work;
  if(j->moved.release)j->moved.release(j->moved.data);
  free(j->pixels);free(j->tv);free(j->card);free(j);continue_work=NULL;
 }
 // Keep one converted 96 KiB picture across gameplay. The return can queue it
 // immediately on the visible lane instead of showing snow behind cont_probe.
 free(continue_tv);free(continue_card);
 continue_tv=continue_card=NULL;continue_same=false;
 return true;
}
