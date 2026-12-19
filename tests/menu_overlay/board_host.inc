/* Execute the sealed sheet's actual entry with the board harness's inputs.
 * Record the independent result before the running core accepts a restore. */
#include "backup_overlay.h"
unsigned backup_entry(const bb_overlay_imports *,void *);
static backup_result sheet_result;
static int sheet_visits;
static bool sheet_missing;
static u16 sheet_pixel;
static char sheet_words[512];
static bool sheet_poll(u32 *keys,u32 *held)
{
 if(!aptMainLoop())return false;
 input_poll();*keys=input_keys_down();*held=input_keys_held();return true;
}
static void sheet_init(pc_view *v,bool saving,bool cont,const char *game,const char *stamp)
{ memset(v,0,sizeof *v); }
static bool sheet_preview(pc_card *pic,const u16 *px,unsigned w,unsigned h)
{ assert(w==256 && h==192);sheet_pixel=*px;return true; }
static int sheet_paper(pc_view *v,pc_palette *p)
{ memset(p,0,sizeof *p);return 82; }
static float sheet_baseline(int face){return 24;}
static void sheet_rect(float x,float y,float w,float h,u32 color){}
static const char *sheet_fit(const char *s,float size,float width){return s;}
static void sheet_text(C2D_Font f,float x,float y,float size,u32 color,u32 flags,const char *word)
{
 size_t n=strlen(sheet_words);
 snprintf(sheet_words+n,sizeof sheet_words-n," %s",word);
}
static void sheet_present(pc_view *v,void (*bottom)(void *))
{
 sheet_words[0]=0;
 assert(v->bar[0].key==KEY_B && v->bar[1].key==KEY_L);
 assert(v->nbar==2 || (v->nbar==3 && v->bar[2].key==KEY_A));
 bottom(v);
#ifdef BB_PS1_EQ
 ui_trace_begin("Backups",1,0,0);ui_trace_row(0,sheet_words,"",0);
 page_turn_host_frame((const void *)bottom);
 host_script_present();
#endif
}
static bool sheet_navigate(page_route route){return ui_page_navigate(route);}
backup_result backup_open(const backup_request *request)
{
 const backup_io calls={
  .reader={history_older,history_game_saves,cards_list,free},.allocate=malloc,
  .format=snprintf,.age=history_age_text,.tag=history_ring_tag,.kind=history_card_kind,.why=history_ring_why,
  .init=sheet_init,.finish=pc_close,.picture=sheet_preview,.clear=pc_card_clear,.keys=pc_bar_keys,
  .baseline=sheet_baseline,.text=sheet_text,.fit=sheet_fit,.rect=sheet_rect,.navigate=sheet_navigate,.swap=ui_swap_keys,
  .poll=sheet_poll,.touch=hidTouchRead,.present=sheet_present,.paper=sheet_paper
 };
 const bb_overlay_imports imports={BACKUP_ABI,sizeof calls,&calls};
 if(sheet_missing)return BACKUP_UNAVAILABLE;
 if(!request)return backup_entry(&imports,NULL);
 sheet_visits++;
 sheet_result=backup_entry(&imports,(void *)request);
 return sheet_result;
}

/* Restore validation has its own fault suite. Check the selected row reaches
 * it exactly once and both decisions reach the right frozen-core boundary. */
#ifndef BB_PS1_EQ
#include "restore_internal.h"
static int host_confirm(const char *title,const char *body,const char *const *answers,int n,int lit)
{
 assert(n==2 && lit==0 && !strcmp(answers[0],"Cancel") && !strcmp(answers[1],"Put it back"));
 assert(!strcmp(title,"Put this memory card back?") && strstr(body,"Card 1 - ") && strstr(body,"kept in the backups"));
 return ui_confirm_action(title,body,answers[1],true)?1:0;
}
#endif
static const backup_request *host_context;
void ps1_backup_context(const backup_request *request){host_context=request;}
bool ps1_restore_backup(bool game,const hist_entry_t *choice)
{
 assert(host_context && host_context->ps1 && host_context->choice==choice);
 assert(host_context->probe && host_context->current && host_context->group && choice->path[0]);
 if(!game && !strcmp(host_context->current,choice->path)){
  hist_entry_t live=*choice;
  assert(host_context->probe(&live,true,true) && live.when==choice->when);
  host_context=NULL;
  return true;
 }
 assert(sheet_result==(game?BACKUP_GAME:BACKUP_STATE));
 const backup_request *request=host_context;
 host_context=NULL;
#ifdef BB_PS1_EQ
 return true;
#else
 if(!game)return true;
 const restore_io callbacks={.reader={.cards=cards_list,.release=free},.format=snprintf,
  .kind=history_card_kind,.age=history_age_text,.saves=cards_copy_saves,.ask=host_confirm,
  .archive=history_adopt_copies};
 const bb_overlay_imports imports={RESTORE_ABI,sizeof callbacks,&callbacks};
 restore_job job={.request=request,.choice=choice,.game=true};
 return restore_entry(&imports,&job) && job.committed;
#endif
}
