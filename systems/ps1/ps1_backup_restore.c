#include "restore_selection.h"
#include "restore_internal.h"
#include "cold_code.h"
#include "emu.h"
#include <stdlib.h>
#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#pragma GCC optimize ("Oz")
#endif

static restore_job job;

void ps1_backup_context(const backup_request *request)
{
 free(job.guard); /* The runner may have rejected a vanished target. */
 job=(restore_job){.request=request};
}

bool ps1_restore_backup(bool game,const hist_entry_t *choice)
{
 job.choice=choice;
 job.game=game;
 emu_prepare_state_load();
 bool ok=backup_run(&job,emu_osd_alert);
 job.request=NULL;
 return ok;
}

/* ring_restore passes the very same pick.entry to state_load_file. */
bool ps1_restore_ready(const char *path,unsigned *skip)
{
 if(!job.guard || job.choice->path!=path)return true;
 /* A confirmed selection never authorizes a different recovery sibling. */
 *skip |= (1u<<SAFE_BACKUP)|(1u<<SAFE_TEMP);
 job.committed=false;
 bool ok=backup_run(&job,emu_osd_alert);
 free(job.guard);
 job.guard=NULL;
 return ok;
}
