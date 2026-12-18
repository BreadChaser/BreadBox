#pragma once
#include "backup_sheet.h"

/* Borrow the active request for one synchronous restore decision. */
void ps1_backup_context(const backup_request *request);
bool ps1_restore_backup(bool game,const hist_entry_t *choice);
bool ps1_restore_ready(const char *path,unsigned *skip);
