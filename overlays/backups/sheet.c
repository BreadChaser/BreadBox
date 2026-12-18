#include "backup_overlay.h"
#include "bb_point_reader.h"
#include "ui_words.h"
#include "rows.h"
#include <string.h>

static const backup_io *io;
#ifdef __3DS__
#define malloc io->allocate
#define free io->reader.release
#define snprintf io->format
#define fopen io->open
#define fread io->read
#define fclose io->close
#define fseek io->seek
#define fgetc io->get_byte
#undef ferror
#define ferror io->read_error
#include "point_picture.inc"
#undef malloc
#undef free
#undef snprintf
#undef fopen
#undef fread
#undef fclose
#undef fseek
#undef fgetc
#undef ferror
#endif

typedef struct {
 pc_view view;
 backup_inventory list;
 sheet_cursor cursor;
 int left;
 char detail[128];
 uint16_t *pixels;
} sheet;

static const char *label(const hist_entry_t *e)
{
 if(!e)return "None yet";
 return e->kind>=HIST_CARD_SESSION && e->kind<=HIST_CARD_PIN?io->kind(e->kind):io->tag(e->kind);
}

#define ui_face_baseline io->baseline
static void lettering(int x,int y,float font,u32 ink,u32 align,const char *word)
{ io->text(NULL,x,UI_TEXT_CENTRED_TOP(y,font),font,ink,align,word); }

static void bottom(void *data)
{
 sheet *s=data;
 pc_palette p;
 int x=s->left=io->paper(&s->view,&p);
 const sheet_cursor *c=&s->cursor;
 int split=c->points?c->points:1,end=split+(c->copies?c->copies:1);
 for(int i=c->first;i<end && i<c->first+SHEET_LINES;i++){
  int row=sheet_row(c,i),y=sheet_y(c,i);
  bool game=i>=split;
  if(i==c->first || i==split){
   int head=i==c->first?27:y-26;
   lettering(x+10,head,UI_FONT_SUBTITLE,p.ink,0,game?"Game saves":"Auto-saves");
   io->rect(x+10,head+11,SHEET_WIDTH-20,1,p.edge);
  }
  const hist_entry_t *e=backup_row(&s->list,row);
  if(row>=0 && row==c->sel){
   io->rect(x+5,y-14,SHEET_WIDTH-11,29,p.glow);
   for(int k=0;k<5;k++)io->rect(x+8+k,y-4+k,1,9-2*k,p.ink);
  }
  const char *word=!e && (game?s->list.status!=CARD_LIST_READY:s->list.unavailable)?UI_UNAVAILABLE:label(e);
  lettering(x+17,y,UI_FONT_BODY,p.ink,0,io->fit(word,UI_FONT_BODY,e?116:195));
  if(e){
   char age[40];
   io->age(age,sizeof age,e->when);
   sheet_age(age);
   lettering(x+SHEET_WIDTH-12,y,UI_FONT_VALUE,p.ink,C2D_AlignRight,io->fit(age,UI_FONT_VALUE,SHEET_AGE_WIDTH));
  }
 }
}

static void select_row(sheet *s,const backup_request *request)
{
 int i=s->cursor.sel;
 bool game=i>=s->list.points;
 const hist_entry_t *e=backup_row(&s->list,i);
 pc_view *v=&s->view;
 pc_card *pic=&v->card[0];
 io->clear(pic);
 v->big_of=-1;
 hist_preview preview=request->preview?request->preview:history_picture;
 if(e && !game && s->pixels && preview(e,s->pixels))io->picture(pic,s->pixels,256,192);
 pic->used=true;
 pic->saved=e?history_display_time(e->when):0;
 v->nbar=e?3:2;
 v->bar[2]=(ui_button_t){KEY_A,game && e?"Restore":"Load",UI_ICON_LOAD,false};
 v->stamp=game && e?"Game saves":"Auto-saves";
 if(!e || (game && s->list.status!=CARD_LIST_READY))
  io->format(s->detail,sizeof s->detail,"%s",!s->list.unavailable && s->list.status==CARD_LIST_READY?"None yet":"Some backups are unavailable");
 else if(!game)io->why(s->detail,sizeof s->detail,e);
 else if(s->list.ps1)io->format(s->detail,sizeof s->detail,"%s - %s",s->list.game.cards[i-s->list.points].label,label(e));
 else io->format(s->detail,sizeof s->detail,"%s",label(e));
 v->game=s->detail;
}

static backup_result visit(sheet *s,const backup_request *request)
{
 pc_view *v=&s->view;
 sheet_cursor *c=&s->cursor;
 *c=(sheet_cursor){s->list.points,s->list.copies,0,0};
 v->nbar=3;
 v->bar[0]=(ui_button_t){KEY_B,"Back",UI_ICON_BACK,false};
 v->bar[1]=(ui_button_t){KEY_L,"Postcards",UI_ICON_LEFT,false};
 select_row(s,request);
 io->navigate(PAGE_POSTCARDS_NEXT);
 int repeat=0;
 unsigned epoch=*request->suspended;
 u32 k,held,last=0;
 for(;;){
  io->present(v,bottom);
  if(!io->poll(&k,&held))return BACKUP_BACK;
  if(epoch!=*request->suspended){
   epoch=*request->suspended;
   const hist_entry_t *selected=backup_row(&s->list,c->sel);
   bool had_selection=selected!=NULL;
   hist_entry_t last_row;
   if(had_selection)last_row=*selected;
   backup_release(&s->list,&io->reader);
   backup_scan(&s->list,request,&io->reader);
   *c=(sheet_cursor){s->list.points,s->list.copies,0,0};
   if(had_selection)for(int i=0;i<c->points+c->copies;i++){
    const hist_entry_t *e=backup_row(&s->list,i);
    if(e->when==last_row.when && !strcmp(e->path,last_row.path)){sheet_move(c,i);break;}
   }
   select_row(s,request);continue;
  }
  k=io->keys(v,k);
  held&=KEY_UP|KEY_DOWN|KEY_CPAD_UP|KEY_CPAD_DOWN;
  if(held!=last || (held&k))repeat=0;
  else if(held && ++repeat>UI_REPEAT_DELAY && (repeat-UI_REPEAT_DELAY)%UI_REPEAT_INTERVAL==0)k|=held;
  last=held;
  int before=c->sel;
  if(k&KEY_TOUCH){
   touchPosition p;
   io->touch(&p);
   int row=sheet_hit(c,p.px-s->left,p.py);
   if(row>=0){
    if(row==before)k|=KEY_A;
    else sheet_move(c,row-before);
   }
  }else if(k&(KEY_DOWN|KEY_CPAD_DOWN))sheet_move(c,1);
  else if(k&(KEY_UP|KEY_CPAD_UP))sheet_move(c,-1);
  k=io->swap(k,UI_SWAP_MENU);
  if(k&KEY_B)return BACKUP_BACK;
  if(k&KEY_L){io->navigate(PAGE_POSTCARDS_PREV);return BACKUP_POSTCARDS;}
  if(before!=c->sel){select_row(s,request);continue;}
  const hist_entry_t *e=backup_row(&s->list,c->sel);
  if(e && (k&KEY_A)){
   *request->choice=*e;
   return c->sel<c->points?BACKUP_STATE:BACKUP_GAME;
  }
 }
}

unsigned backup_entry(const bb_overlay_imports *imports,void *arg)
{
 if(!imports || imports->abi!=BACKUP_ABI || imports->size!=sizeof(*io) ||
    !imports->table)return BACKUP_UNAVAILABLE;
 if(!arg)return BACKUP_READY;
 io=imports->table;
 sheet *s=io->allocate(sizeof *s);
 if(!s)return BACKUP_POSTCARDS;
 backup_scan(&s->list,arg,&io->reader);
 io->init(&s->view,false,false,NULL,NULL);
 s->view.backups=true;
 s->pixels=io->allocate(256*192*2);
 backup_result result=visit(s,arg);
 io->finish(&s->view);
 io->reader.release(s->pixels);
 backup_release(&s->list,&io->reader);
 io->reader.release(s);
 return result;
}
