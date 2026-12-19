/* GPL-2.0-or-later. The same notebook is used during setup and in Settings. */
#include <stdio.h>
#include <string.h>
#include "app_paths.h"
#include "bb_index.h"
#include "bb_datapack.h"
#include "bb_setup.h"
#include "bb_setup_view.h"
#include "ui_fit.h"
#include "ui_format.h"
#include "ui_style.h"
#include "bb_setup_view_io.h"

/* The rows as plain words, for a screen that lays them out itself (io->rows_card). */
enum { SETUP_ROWS_MAX = 8, SETUP_ROW_TEXT = 72 };
typedef struct { char label[SETUP_ROWS_MAX][SETUP_ROW_TEXT], value[SETUP_ROWS_MAX][SETUP_ROW_TEXT]; unsigned n; } setup_rows;

typedef struct {
 setup_rows *rows;
 char games[72], saves[72], note[160];
 bb_setup_save_progress move;
 bb_art_transfer art[BB_COVER_TRANSFERS];
 bb_cover_totals box_art, spine_logos;
 const bb_setup_view_io *io;
 bool scanning, held, setup;
} setup_page;

static void snapshot(setup_page *page)
{
 const bb_setup_view_io *io=page->io;
 char path[PATH_LEN];
 unsigned entries;
 bool cache;
 bb_index_status_t scan=io->bb_index_scan_progress(path,sizeof(path),&entries,&cache);
 unsigned found=io->bb_system_total();
 page->scanning=scan==BB_INDEX_SCANNING || (page->held && scan==BB_INDEX_IDLE);
 page->note[0]=0;
 if(page->scanning){
  unsigned dots=1+(io->time_ms()/400)%3;
  io->snprintf(page->games,sizeof(page->games),"%u found",found);
  if(path[0]){
   const char *folder=!strncmp(path,"sdmc:",5)?path+5:path;
   char tail[116];
   ui_path_tail(tail,sizeof(tail),folder,35);
   io->snprintf(page->note,sizeof(page->note),"Checking %s%.*s",tail,(int)dots,"...");
  }else io->snprintf(page->note,sizeof(page->note),"Finding games folder%.*s",(int)dots,"...");
 }else if(scan==BB_INDEX_ERROR || scan==BB_INDEX_LIMITED){
  io->snprintf(page->games,sizeof(page->games),"%u found · scan incomplete",found);
 }else if(scan==BB_INDEX_COMPLETE || cache){
  io->snprintf(page->games,sizeof(page->games),"%u found",found);
 }else io->snprintf(page->games,sizeof(page->games),"No scan running");

 io->bb_setup_read_saves(&page->move);
 bb_setup_save_progress *s=&page->move;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(s->receipt_failed)io->snprintf(page->saves,sizeof(page->saves),"SD card is full");
 else
#endif
 if(s->state==BB_WORK_FAILED && s->unchecked)
  io->snprintf(page->saves,sizeof(page->saves),s->unchecked==1?"%u game unchecked":"%u games unchecked",s->unchecked);
 else if(s->total_known){
  /* The value column holds about 18 characters: the count of files left was cut off on every console. */
  io->snprintf(page->saves,sizeof(page->saves),s->total<1000?"%u of %u moved":"%u of %u",s->done,s->total);
 }else if(s->state==BB_WORK_WAITING)io->snprintf(page->saves,sizeof(page->saves),"Checking...");
 else if(s->state==BB_WORK_FAILED)io->snprintf(page->saves,sizeof(page->saves),"Could not move files");
 else io->snprintf(page->saves,sizeof(page->saves),"No move running");
 if(!page->held){
  io->covers_transfers(page->art);
  io->covers_collection_progress(&page->box_art);
  io->covers_spine_progress(&page->spine_logos);
 }
}

static void transfer_progress_text(const bb_setup_view_io *io,const bb_art_transfer *item,char *progress,size_t cap)
{
 if(item->size && item->bytes<=item->size)
  io->snprintf(progress,cap,"%u%%",(unsigned)((uint64_t)item->bytes*100/item->size));
 else if(item->bytes)io->snprintf(progress,cap,"%u KB",(item->bytes+1023)/1024);
 else io->snprintf(progress,cap,"Checking");
}

static unsigned art_left(const bb_cover_totals *art)
{
 const unsigned settled=art->ready+art->missing+art->unverified;
 return settled<art->total?art->total-settled:0;
}

static void row_add(const setup_page *page,const char *label,const char *value)
{
 setup_rows *rows=page->rows;
 if(rows->n>=SETUP_ROWS_MAX)return;
 page->io->snprintf(rows->label[rows->n],SETUP_ROW_TEXT,"%s",label);
 page->io->snprintf(rows->value[rows->n],SETUP_ROW_TEXT,"%s",value?value:"");
 rows->n++;
}

static void fitted(const setup_page *page,float x,float y,float width,const char *text,uint32_t ink)
{
 if(page->rows){row_add(page,text,NULL);return;}
 const bb_setup_view_io *io=page->io;
 io->text(x,y,UI_TEXT_FLOOR,ink,0,io->ui_fit(text,UI_TEXT_FLOOR,width));
}

static void transfer_line(const setup_page *page,const bb_art_transfer *item,float y,float left,float right,uint32_t ink)
{
 const bb_setup_view_io *io=page->io;
 const char *const kinds[]={"","Box art","Spine logo","System logo","Game data"};
 char progress[sizeof(item->title)];
 transfer_progress_text(io,item,progress,sizeof(progress));
 if(page->rows){row_add(page,item->title[0]?item->title:kinds[item->kind],progress);return;}
 float title_width=right-io->text_width(UI_TEXT_FLOOR,progress)-UI_CARD_VALUE_GAP-left;
 fitted(page,left,y,title_width,item->title[0]?item->title:kinds[item->kind],ink);
 io->text(right,y,UI_TEXT_FLOOR,ink,true,progress);
}

static void art_value(const bb_setup_view_io *io,const bb_cover_totals *art,char *out,size_t cap)
{
 io->snprintf(out,cap,"%u ready · %u left",art->ready,art_left(art));
}

static void work_rows(const setup_page *page)
{
 const bb_setup_view_io *io=page->io;
 const bool room=io->theme_is_room();
 const uint32_t ink=io->ink(room);
 const float left=room?UI_CARD_TEXT_X:UI_DIALOG_TEXT_X;
 const float right=room?UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT:UI_DIALOG_TEXT_X+UI_DIALOG_TEXT_W;
 const float width=right-left;
 const float first=room?io->paper_top(UI_ROOM_CARD_RULE_Y+UI_SETUP_LINE,UI_TEXT_FLOOR):UI_DIALOG_TEXT_Y;
 const char *queue=page->scanning?"After scan":page->held?"After setup":"Idle";
 const char *box=queue,*spine=queue;
 const char *const data_states[]={
  [DP_CHECK_WAITING]="Waiting to check", [DP_CHECK_ACTIVE]="Checking",
  [DP_CHECK_DONE]="Check finished", [DP_CHECK_FAILED]="Check failed", [DP_CHECK_OFFLINE]="No internet"
 };
 dp_check_state check=io->datapack_check_status();
 if(check==DP_CHECK_WAITING && page->box_art.offline)check=DP_CHECK_OFFLINE;
 const char *data=data_states[check];
 unsigned transfers=0;
 for(unsigned i=0;i<BB_COVER_TRANSFERS;i++){
  transfers+=page->art[i].kind!=BB_ART_NO_TRANSFER;
  switch(page->art[i].kind){
  case BB_ART_BOX_TRANSFER:box="Working";break;
  case BB_ART_SPINE_TRANSFER:spine="Working";break;
  case BB_ART_DATA_TRANSFER:data="Checking for an update";break;
  default:break;
  }
 }
 char totals[sizeof(page->games)], logos[sizeof(page->games)];
 const bb_cover_totals *covers=&page->box_art;
 if(covers->planned){
  art_value(io,covers,totals,sizeof(totals));
  box=totals;
 }
 if(page->spine_logos.planned && page->spine_logos.total){
  art_value(io,&page->spine_logos,logos,sizeof(logos));
  spine=logos;
 }
 bool complete=page->setup && covers->planned && !art_left(covers) &&
  (!page->spine_logos.planned || !art_left(&page->spine_logos)) &&
  (page->move.state==BB_WORK_DONE || page->move.state==BB_WORK_IDLE) &&
  (check==DP_CHECK_DONE || check==DP_CHECK_FAILED);
 unsigned used=transfers+!!covers->missing+!!page->spine_logos.missing+
  (covers->planned && covers->offline && art_left(covers))+(covers->unverified || complete);
 char kept[SETUP_ROW_TEXT]={0}, compact[SETUP_ROW_TEXT];
 const char *saves=page->saves;
 if(page->move.state==BB_WORK_DONE && page->move.retained){
  io->snprintf(kept,sizeof(kept),page->move.retained==1?"%u game uses old saves":"%u games use old saves",page->move.retained);
  if(used>UI_SETUP_DETAIL_ROW-UI_SETUP_TRANSFER_ROW){
   io->snprintf(compact,sizeof(compact),"%u moved · %s",page->move.done,kept);
   saves=compact;
   kept[0]=0;
  }
 }
 const char *labels[]={"Games","Save files","Box art","Spine logos","Game data"};
 const char *values[]={page->games,saves,box,spine,data};
 for(unsigned i=0;i<BB_WORK_COUNT;i++){
  float y=first+i*UI_SETUP_LINE;
  if(page->rows){row_add(page,labels[i],values[i]);continue;}
  io->text(left,y,UI_TEXT_FLOOR,ink,0,labels[i]);
  float value_width=width-io->text_width(UI_TEXT_FLOOR,labels[i])-UI_CARD_VALUE_GAP;
  io->text(right,y,UI_TEXT_FLOOR,ink,true,io->ui_fit(values[i],UI_TEXT_FLOOR,value_width));
 }
 if(page->move.state==BB_WORK_ACTIVE){
  fitted(page,left,first+UI_SETUP_TITLE_ROW*UI_SETUP_LINE,width,page->move.title,ink);
  fitted(page,left,first+UI_SETUP_DETAIL_ROW*UI_SETUP_LINE,width,page->move.file,ink);
 }else if(page->held && page->note[0]){
  fitted(page,left,first+UI_SETUP_DETAIL_ROW*UI_SETUP_LINE,width,page->note,ink);
 }else{
  unsigned row=UI_SETUP_TRANSFER_ROW;
  if(kept[0])fitted(page,left,first+row++*UI_SETUP_LINE,width,kept,ink);
  for(unsigned i=0;i<BB_COVER_TRANSFERS;i++)if(page->art[i].kind!=BB_ART_NO_TRANSFER)
   transfer_line(page,&page->art[i],first+row++*UI_SETUP_LINE,left,right,ink);
  if(row<=UI_SETUP_DETAIL_ROW && covers->missing){
   char note[sizeof(page->note)];
   io->snprintf(note,sizeof(note),"No match for %u covers",covers->missing);
   fitted(page,left,first+row++*UI_SETUP_LINE,width,note,ink);
  }
  if(row<=UI_SETUP_DETAIL_ROW && page->spine_logos.missing){
   char note[sizeof(page->note)];
   io->snprintf(note,sizeof(note),"No match for %u spine logos",page->spine_logos.missing);
   fitted(page,left,first+row++*UI_SETUP_LINE,width,note,ink);
  }
  if(row<=UI_SETUP_DETAIL_ROW && covers->planned && covers->offline && art_left(covers)){
   char note[sizeof(page->note)];
   io->snprintf(note,sizeof(note),"%u covers waiting for internet",art_left(covers));
   fitted(page,left,first+row++*UI_SETUP_LINE,width,note,ink);
  }
  if(row<=UI_SETUP_DETAIL_ROW && covers->unverified){
   char note[sizeof(page->note)];
   io->snprintf(note,sizeof(note),"%u covers unverified",covers->unverified);
   fitted(page,left,first+row*UI_SETUP_LINE,width,note,ink);
  }else if(row<=UI_SETUP_DETAIL_ROW && complete){
   fitted(page,left,first+UI_SETUP_DETAIL_ROW*UI_SETUP_LINE,width,"Setup complete",ink);
  }
 }
}

static void work_sheet(void *arg){work_rows(arg);}

static void work_bottom(const bb_setup_view_io *io,const char *title,bool held,const ui_button_t *back)
{
 setup_page page={.io=io,.held=held,.setup=!strcmp(title,"Setup")};
 snapshot(&page);
 if(io->rows_card){   /* the same bar card as every list: the rows as plain words, Back in the left rail */
  setup_rows rows={.n=0};
  const char *labels[SETUP_ROWS_MAX],*values[SETUP_ROWS_MAX];
  page.rows=&rows;
  work_rows(&page);
  for(unsigned i=0;i<rows.n;i++){labels[i]=rows.label[i];values[i]=rows.value[i];}
  io->rows_card(title,labels,values,rows.n,held?NULL:back);
  return;
 }
 if(io->theme_is_room())io->ui_room_card_art(title,work_sheet,&page);
 else{
  io->ui_menu_backdrop();
  io->ui_menu_header(title,NULL);
  work_rows(&page);
 }
 if(!held)io->ui_bar_draw(back,1);
}



void mod_setup_view_draw(const bb_setup_view_io *io,bb_setup_page page, const ui_button_t *back)
{
 if (!io || !io->snprintf || !io->bb_index_scan_progress || !io->bb_system_total ||
     !io->time_ms || !io->bb_setup_read_saves || !io->covers_transfers ||
     !io->covers_collection_progress || !io->covers_spine_progress || !io->text ||
     !io->text_width || !io->ui_fit || !io->ink || !io->paper_top ||
     !io->theme_is_room || !io->datapack_check_status || !io->ui_room_card_art ||
     !io->ui_menu_backdrop || !io->ui_menu_header || !io->ui_bar_draw ||
     (page != BB_SETUP_VIEW_HELD && !back))
  return;
 work_bottom(io,page==BB_SETUP_VIEW_BACKGROUND?"Background work":"Setup",page==BB_SETUP_VIEW_HELD,back);
}
