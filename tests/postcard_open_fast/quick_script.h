/* Run the same two physical holds and Pause Undo against both controllers.
 * Hash actual, nonempty files at each boundary, including a fresh Continue. */
#include "control_actions.h"
#include "backup_sheet.h"
#include <zlib.h>
static unsigned long quick_digest(const char *path)
{
 FILE *file=fopen(path,"rb");
 assert(file);
 unsigned char bytes[4096];
 unsigned long crc=0;
 size_t n,total=0;
 while((n=fread(bytes,1,sizeof(bytes),file))) {
  crc=crc32(crc,bytes,n);
  total+=n;
 }
 assert(total && !ferror(file) && !fclose(file));
 return crc;
}

/* Let every file through the probe so filtering by file format cannot
 * accidentally hide a Quick or Undo entry from the inventory test. */
static bool quick_probe(hist_entry_t *e,bool previous,bool verify)
{ (void)verify;return !previous || !access(e->path,F_OK); }
static card_list_result no_cards(card_copy_t **entries,int *count)
{ *entries=NULL;*count=0;return CARD_LIST_READY; }
static void quick_sheet(const char *group,const char *current,const char *quick)
{
 backup_inventory list={0};
 backup_reader reader={history_older,history_game_saves,no_cards,free};
 backup_request request={.group=group,.current=current,.probe=quick_probe,
                         .ps1=!strcmp(group,"game"),.battery_bytes=sizeof(unsigned)};
 backup_scan(&list,&request,&reader);
 assert(!list.unavailable && list.points==BACKUP_STATES);
 assert(list.copies==(request.ps1?0:HIST_RING));
 for(int i=0;i<list.points+list.copies;i++){
  const hist_entry_t *e=backup_row(&list,i);
  assert(e && strcmp(e->path,quick) && strcmp(e->ext,".st12") && strcmp(e->ext,".state12"));
  assert(strcmp(e->ext,".stu") && strcmp(e->ext,".state11"));
 }
 backup_release(&list,&reader);
}

static void quick_script(void)
{
 char fixed[BB_SLOTS+1][512],quick[512];
 unsigned long before[BB_SLOTS+1];
 quick_setup(fixed,quick);
 for(int i=0;i<=BB_SLOTS;i++)before[i]=quick_digest(fixed[i]);
 assert(access(quick,F_OK)!=0);
 const char *group=quick_group();
 enum { N=3*HIST_RING };
 hist_entry_t before_list[N+1],after[N+1];
 unsigned long hashes[N];
 for(unsigned i=0;i<HIST_RING;i++){
  assert(history_add(group,HIST_TIMER,".sta",&i,sizeof i));
  assert(history_add(group,HIST_DELETE,".st0",&i,sizeof i));
  assert(history_add(group,HIST_SAVE,".sav",&i,sizeof i));
 }
 assert(history_list(group,false,before_list,N+1)==N);
 for(unsigned i=0;i<N;i++)hashes[i]=quick_digest(before_list[i].path);
 quick_sheet(group,fixed[BB_SLOTS],quick);
 control_hold hold={0};
 unsigned long saved=0;
 for(unsigned round=0;round<6;round++)for(unsigned step=0;step<3;step++) {
  if(step<2) {
   unsigned key=step?2:1;
   quick_play(step?0x55:0x22);
   assert(!control_hold_poll(&hold,key,key,1,2,0));
   assert(!control_hold_poll(&hold,key,0,1,2,499));
   unsigned command=control_hold_poll(&hold,key,0,1,2,500);
   assert(command==(step?4u:2u));
   quick_command(command);
   assert(!control_hold_poll(&hold,0,0,1,2,501));
  } else quick_undo();
  quick_sheet(group,fixed[BB_SLOTS],quick);
  assert(history_list(group,false,after,N+1)==N);
  for(unsigned i=0;i<N;i++) {
   assert(!strcmp(before_list[i].path,after[i].path));
   assert(hashes[i]==quick_digest(after[i].path));
  }
  assert(quick_live()==(step==2?0x55:0x22));
  if(!step)saved=quick_digest(quick);
  assert(quick_digest(quick)==saved);
  for(int i=0;i<=BB_SLOTS;i++)assert(quick_digest(fixed[i])==before[i]);
 }
 printf("%s: six Quick rounds, history, 12 postcards and Continue unchanged\n",group);
}
