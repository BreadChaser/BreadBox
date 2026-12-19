#pragma once
#include "backup_sheet.h"

/* Call only after the picker returns and releases its image. */
bool bb_save_restore_backup(bool game,const hist_entry_t *choice);
