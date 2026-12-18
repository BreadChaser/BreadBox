#include "backup_sheet.h"
BB_MENU_CODE backup_result bb_save_backups(hist_entry_t *choice,const unsigned *suspended,backup_result (*open_sheet)(const backup_request *))
{
 char path[512];
 if(!live || !playing || poisoned || stopped || !slot_path(BB_SLOT_CONTINUE,path,sizeof path))
  return BACKUP_POSTCARDS;
 backup_request request={key,path,cartridge_probe,false,choice,suspended,ram_bytes,NULL};
 return open_sheet(&request);
}
