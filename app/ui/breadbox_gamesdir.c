#include "app_policy.h"
/* The saved games folder against what the start (or a retry) can read. The saved choice is the player's:
 * a fallback root (a common folder found instead) is used for the session only and never written over it,
 * so a card that failed to read for a moment cannot lose a custom folder. The state lives in config.c
 * (config_save writes bb_unreadable_dir while a fallback is in use). */
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "games_dir.h"
#include "bb_index.h"
#include "cold_code.h"

#define COLD __attribute__((noinline,section(".psx3d_cold.text")))   /* menus only: the per-frame code keeps its place */

enum { DISCOVERY_PENDING, DISCOVERY_READY, DISCOVERY_DISCARDED };
typedef struct {
 int state;
 bool found;
 char saved[PATH_LEN], root[PATH_LEN];
} discovery_job;
static discovery_job *discovery BB_LATE_BSS;
static bool discovery_refresh BB_LATE_BSS;

__attribute__((noinline,section(".bb_menu.text.bb_games_dir_discover_cancel"))) void bb_games_dir_discover_cancel(void)
{
 discovery_job *job=discovery;
 discovery=NULL;
 if(job && __atomic_exchange_n(&job->state,DISCOVERY_DISCARDED,__ATOMIC_ACQ_REL)==DISCOVERY_READY)
  free(job);
}

/* a folder was chosen by the player: the saved choice is replaced, nothing is unavailable any more */
BB_COLD_SIZE COLD void bb_games_dir_chosen(void)
{
 bb_games_dir_discover_cancel();
 bb_unreadable_dir[0]=0;
 bb_games_dir_session=false;
 bb_games_dir_gone=false;
}

/* the start (or the first-run screen) found `found` while looking for the saved folder */
BB_COLD_SIZE COLD void bb_games_dir_found(const char *found)
{
 const char *saved=bb_unreadable_dir[0]?bb_unreadable_dir:g_cfg.games_dir;
 char norm[PATH_LEN];
 /* nothing saved yet, or found is the saved folder (a system folder's parent counts): that is the choice */
 if(!saved[0] || (bb_index_root_normalize(saved,norm,sizeof(norm)) && !strcmp(norm,found))) {
  bool changed=strcmp(found,g_cfg.games_dir) || bb_unreadable_dir[0];
  if(changed)log_printf(saved[0]?"library: migrated system folder to common root %s\n":"library: first run, using common games root %s\n",found);
  snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"%s",found);
  bb_games_dir_chosen();
  if(changed)config_save();
  return;
 }
 /* a fallback: this session only, the saved folder stays in the config and is reported unavailable */
 if(!bb_unreadable_dir[0])snprintf(bb_unreadable_dir,sizeof(bb_unreadable_dir),"%s",saved);
 snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"%s",found);
 bb_games_dir_session=true;
 bb_games_dir_gone=false;
 log_printf("library: saved folder %s cannot be read, using %s for this session only\n",bb_unreadable_dir,found);
}

/* the saved folder cannot be read and nothing else was found: keep it, flag it */
BB_COLD_SIZE COLD void bb_games_dir_unreadable(void)
{
 snprintf(bb_unreadable_dir,sizeof(bb_unreadable_dir),"%s",g_cfg.games_dir);
 bb_games_dir_session=false;
 bb_games_dir_gone=true;
 log_printf("library: games folder %s is not available\n",bb_unreadable_dir);
}

/* Rescan / SELECT: the saved folder reads again, use it */
COLD bool bb_games_dir_retry(void)
{
 struct stat st;
 if(!bb_unreadable_dir[0] || stat(bb_unreadable_dir,&st) || !S_ISDIR(st.st_mode))return false;
 snprintf(g_cfg.games_dir,sizeof(g_cfg.games_dir),"%s",bb_unreadable_dir);
 log_printf("library: saved folder %s reads again\n",g_cfg.games_dir);
 bb_games_dir_chosen();
 return true;
}

BB_COLD_SIZE static __attribute__((noinline,section(".bb_menu.text.discovery_run"))) void discovery_run(void *arg)
{
 discovery_job *job=arg;
 if(__atomic_load_n(&job->state,__ATOMIC_ACQUIRE)!=DISCOVERY_DISCARDED && !bb_index_cancelled())
  job->found=bb_index_discover(job->saved,job->root,sizeof(job->root));
 if(__atomic_exchange_n(&job->state,DISCOVERY_READY,__ATOMIC_ACQ_REL)==DISCOVERY_DISCARDED)
  free(job);
}

BB_COLD_SIZE __attribute__((noinline,section(".bb_menu.text.bb_games_dir_discover_start"))) bool bb_games_dir_discover_start(bool refresh)
{
 if(discovery){discovery_refresh|=refresh;return true;}
 discovery_job *job=calloc(1,sizeof(*job));
 if(!job)return false;
 snprintf(job->saved,sizeof(job->saved),"%s",bb_unreadable_dir[0]?bb_unreadable_dir:g_cfg.games_dir);
 if(!bb_index_background_start() || !bb_index_defer_visible(discovery_run,job)){free(job);return false;}
 discovery=job;
 discovery_refresh=refresh;
 return true;
}

__attribute__((noinline,section(".bb_menu.text.bb_games_dir_discover_poll"))) bb_games_dir_probe bb_games_dir_discover_poll(void)
{
 discovery_job *job=discovery;
 if(!job)return BB_GAMES_DIR_IDLE;
 if(__atomic_load_n(&job->state,__ATOMIC_ACQUIRE)!=DISCOVERY_READY)return BB_GAMES_DIR_CHECKING;
 discovery=NULL;
 bool found=job->found;
 if(found){
  bb_games_dir_found(job->root);
  bb_index_start(g_cfg.games_dir,discovery_refresh);
 }else if(g_cfg.games_dir[0] && !bb_games_dir_session)bb_games_dir_unreadable();
 free(job);
 return found?BB_GAMES_DIR_FOUND:BB_GAMES_DIR_ABSENT;
}
