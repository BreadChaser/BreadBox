static BB_MENU_CODE bool shared_token_matches(const char *path,const void *data,size_t size,safe_source_t selected,unsigned present,const void *expected)
{return history_matches(path,data,size,selected,present,expected,header_valid);}
static const postcard_metadata postcard_meta={.sidecar_matches=history_sidecar,.matches=shared_token_matches};
static BB_MENU_CODE postcard_result prepare_numbered(unsigned slot,const char *path,bool remove_slot,const bb_slot_token *expected)
{
 if(writer && !save_writer_flush(writer))return POSTCARD_ARCHIVE_FAILED;
 safe_format_t fmt=state_format();
 char ext[16];snprintf(ext,sizeof(ext),BBP_STATE_EXT_FMT,slot);
 if(!remove_slot)return postcard_preserve_expected(path,&fmt,key,ext,&postcard_meta,expected);
 return postcard_archive_expected(path,&fmt,key,ext,HIST_DELETE,&postcard_meta,true,expected).result;
}
static postcard_result archive_slot(unsigned slot,bool remove_slot,const bb_slot_token *expected)
{
 char path[512];
 if(bb_slot_card((int)slot)<0 || !slot_path(slot,path,sizeof(path)))return POSTCARD_MISSING;
 bb_save_settle();
 return prepare_numbered(slot,path,remove_slot,expected);
}
static BB_MENU_CODE void numbered_saved(const char *path,unsigned slot)
{
 safe_format_t fmt=state_format();
 history_saved_over(key,path,slot,&fmt);
}
static __attribute__((noinline)) bool delete_op(unsigned slot,const bb_slot_token *expected,bool *stale)
{if(stale)*stale=false;postcard_result r=archive_slot(slot,true,expected);if(r==POSTCARD_KEPT)return true;if(r==POSTCARD_STALE){if(stale)*stale=true;return false;}if(r!=POSTCARD_MISSING)notice(UI_PC_DELETE_FAILED);return false;}
BB_LATE_COLD bool bb_save_delete(unsigned slot){return bb_save_delete_expected(slot,NULL,NULL);}
BB_MENU_CODE bool bb_save_delete_expected(unsigned slot,const bb_slot_token *expected,bool *stale){state_buffers(true);bool ok=delete_op(slot,expected,stale);state_buffers(false);return ok;}
__attribute__((optimize("Os"))) bool bb_save_deleted(bool restore)
{
 hist_entry_t entry;unsigned slot;char path[512];
 if(!live || !postcard_last_deleted(key,state_base,".state",&entry,&slot) ||
   bb_slot_card((int)slot)<0 || !slot_path(slot,path,sizeof(path)))return false;
 if(!restore)return true;
 postcard_result result=postcard_restore(path,&entry);
 if(result==POSTCARD_KEPT)return true;
 if(result!=POSTCARD_OCCUPIED && result!=POSTCARD_MISSING)notice(UI_PC_RESTORE_FAILED);
 return false;
}
/* Undo a confirmed replacement, never a state load. Use only the verified
 * previous generation of this card, and rotate the current one to backup. */
BB_MENU_CODE __attribute__((optimize("Os"))) bool bb_save_undo_card(unsigned slot,uint32_t crc,uint32_t saved)
{
 char path[512];
 if(!live || bb_slot_card(slot)<0 || !slot_path(slot,path,sizeof path))return false;
 bb_save_settle();
 state_buffers(true);
 safe_format_t fmt=state_format();
 safe_info_t info;
 state_header *old=safe_load(path,&fmt,~(1u<<SAFE_BACKUP),&info);
 if(!old && info.outcome==SAFE_ABSENT){
  char ext[16];hist_entry_t entry;
  snprintf(ext,sizeof ext,BBP_STATE_EXT_FMT,slot);
  if(history_last_save(key,ext,&entry))old=safe_load(entry.path,&fmt,ONLY_CURRENT,&info);
 }
 bool ok=old && !info.weak && old->crc==crc && info.bytes==fmt.size &&
         safe_write(path,&fmt,old,true);
 safe_release(old);
 state_buffers(false);
 if(ok)bb_save_time_write(path,crc,saved);
 return ok;
}
