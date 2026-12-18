#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "backup_sheet.h"
#include "../../overlays/backups/rows.h"
static int fail;
static int points(const char *group,const char *path,hist_entry_t *rows,int max,hist_probe probe)
{
 assert(!strcmp(group,"slot2") && !strcmp(path,"slot2/continue") && max==20 && !probe);
 rows[0].kind=HIST_TIMER;
 return 1;
}
static int batteries(const char *group,const char *ext,hist_entry_t *rows,int max)
{
 assert(!strcmp(group,"slot2") && !strcmp(ext,".sav") && max==28);
 rows[0]=(hist_entry_t){.size=0};
 rows[1]=(hist_entry_t){.size=32768};
 rows[2]=(hist_entry_t){.size=8192,.kind=HIST_SAVE};
 return fail?-1:3;
}
static card_list_result cards(card_copy_t **out,int *n)
{
 *n=5;
 *out=calloc(*n,sizeof **out);
 (*out)[1].e=(hist_entry_t){.when=10,.size=131072};
 (*out)[2].e.size=131071;
 (*out)[3].e=(hist_entry_t){.when=20,.size=131072+64};
 (*out)[3].card=1;
 (*out)[4].e=(hist_entry_t){.when=5,.size=131072+3904};
 return CARD_LIST_PARTIAL;
}
int main(void)
{
 for(int a=0;a<=20;a++)for(int g=0;g<=36;g++){
  sheet_cursor cursor={a,g,0,0};
  for(int dir=1;dir>=-1;dir-=2)for(int i=0;i<a+g;i++){
   int line=sheet_line(&cursor,cursor.sel);
   assert(line>=cursor.first && line<cursor.first+SHEET_LINES);
   int y=sheet_y(&cursor,line);
   assert(y+SHEET_HIT<230 && sheet_hit(&cursor,100,y)==cursor.sel);
   assert(sheet_hit(&cursor,100,y-16)==cursor.sel && sheet_hit(&cursor,100,y+15)==cursor.sel);
   assert(sheet_hit(&cursor,100,y-17)<0 && sheet_hit(&cursor,100,y+16)<0);
   assert(sheet_hit(&cursor,-1,y)<0 && sheet_hit(&cursor,100,27)<0);
   sheet_move(&cursor,dir);
  }
  assert(cursor.sel==0);
 }
 backup_reader reader={points,batteries,cards,free};
 backup_request r={.group="slot2",.current="slot2/continue",.battery_bytes=8192};
 backup_inventory b;
 for(int i=0;i<4;i++){
  r.ps1=i==3;
  backup_scan(&b,&r,&reader);
  assert(!backup_row(&b,-1) && backup_row(&b,0)->kind==HIST_TIMER);
  assert(b.copies==(r.ps1?3:1));
  if(r.ps1){
   assert(b.status==CARD_LIST_PARTIAL && b.game.cards[0].card==1);
   assert(backup_row(&b,1)->when==20 && backup_row(&b,2)->when==10);
  }else assert(b.status==CARD_LIST_READY && backup_row(&b,1)->kind==HIST_SAVE);
  assert(!backup_row(&b,b.points+b.copies));
  backup_release(&b,&reader);
 }
 fail=1;r.ps1=false;
 backup_scan(&b,&r,&reader);
 assert(b.status==CARD_LIST_UNAVAILABLE && !backup_row(&b,1));
 return 0;
}
