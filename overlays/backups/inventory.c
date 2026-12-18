#include "backup_sheet.h"

/* cards_list groups rows by physical card. Merge by date without losing
 * card identity. The cartridge list is already in newest sequence order. */
void backup_scan(backup_inventory *b,const backup_request *request,const backup_reader *reader)
{
 b->ps1=request->ps1;
 b->points=reader->points(request->group,request->current,b->states,BACKUP_STATES,request->probe);
 b->unavailable=b->points<0;
 if(b->unavailable)b->points=0;
 if(b->ps1){
  b->status=reader->cards(&b->game.cards,&b->copies);
  card_copy_t *cards=b->game.cards;
  int n=b->copies;
  b->copies=0;
  for(int i=0;i<n;i++){
   if(!card_size_known(cards[i].e.size))continue;
   if(i!=b->copies)cards[b->copies]=cards[i];
   b->copies++;
  }
  for(int i=1;i<b->copies;i++){
   card_copy_t next=cards[i];
   int j=i;
   while(j && cards[j-1].e.when<next.e.when){cards[j]=cards[j-1];j--;}
   cards[j]=next;
  }
 }else{
  int n=reader->batteries(request->group,".sav",b->game.batteries,BACKUP_BATTERIES);
  b->status=n<0?CARD_LIST_UNAVAILABLE:CARD_LIST_READY;
  b->copies=0;
  for(int i=0;i<n;i++){
   hist_entry_t *e=b->game.batteries+i;
   if(e->size<=0 || (size_t)e->size!=request->battery_bytes)continue;
   if(i!=b->copies)b->game.batteries[b->copies]=*e;
   b->copies++;
  }
 }
}

const hist_entry_t *backup_row(const backup_inventory *b,int i)
{
 if(i<0 || i>=b->points+b->copies)return NULL;
 if(i<b->points)return b->states+i;
 i-=b->points;
 return b->ps1?&b->game.cards[i].e:b->game.batteries+i;
}

void backup_release(backup_inventory *b,const backup_reader *reader)
{
 if(b->ps1)reader->release(b->game.cards);
}
