#include "bb_loading.h"
#include "backup_restore.h"
#include "page_turn.h"
#include "ui_terms.h"
#ifdef BB_PICTURE_LOSS_KEEP
#include "pause_warning.h"
#endif
#include <string.h>
#include <sys/types.h>
#include "app_policy.h"
#include "theme.h"
#include "app_config.h"
#include "ui_format.h"
#include "app_log.h"
#include "dev_switches.h"
#include "platform_video.h"
#include "app_input.h"
#include "ui_list.h"
#include "ui_pause.h"
#include "ui_guard.h"
#include "ui.h"
#include "uisound.h"
#include "playlog.h"
#include "ui_actions.h"
#include "bb_pause.h"
#include "quick_notices.h"
#include "r15_screens.h"
#include "last_picture.h"
#include "bb_feature_ui.h"
#include "settings_turn.h"
#include "bb_save.h"
#include "history.h"
#include "cold_code.h"
#include "ui_words.h"
#include "devtools.h"
#include "postcards.h"
#include "postcard_fill.h"
#include "ui_motion.h"
#ifdef BB_HOME_IMAGE_BUILD
#include "bb_pause_host_state.h"
#endif
#include <stdlib.h>
#include <string.h>
#include <time.h>
#ifdef BB_HOME_IMAGE_BUILD
#define config (bb_pause_host_state_get()->config)
#define paused (bb_pause_host_state_get()->paused)
#define menu_row (bb_pause_host_state_get()->menu_row)
#define state_slot (bb_pause_host_state_get()->state_slot)
#define pause_notice_buf (bb_pause_host_state_get()->notice)
#define notice_until (bb_pause_host_state_get()->notice_until)
#define pause_point (bb_pause_host_state_get()->pause_point)
#define menu_list (bb_pause_host_state_get()->menu_list)
#define undo_ready (bb_pause_host_state_get()->undo_ready)
#define undo_delete (bb_pause_host_state_get()->undo_delete)
#define undo_checked (bb_pause_host_state_get()->undo_checked)
#define undo_card (bb_pause_host_state_get()->undo_card)
#define closing_row (bb_pause_host_state_get()->closing_row)
#define pressed_row (bb_pause_host_state_get()->pressed_row)
#define open_card_row (bb_pause_host_state_get()->open_card_row)
#define undo_time (bb_pause_host_state_get()->undo_time)
#define went_back (bb_pause_host_state_get()->went_back)
#define continue_older (bb_pause_host_state_get()->continue_older)
#define session_continue_note (bb_pause_host_state_get()->session_continue_note)
#define quit_chosen (bb_pause_host_state_get()->quit_chosen)
#define paused_scene (bb_pause_host_state_get()->paused_scene)
#define quit_px (bb_pause_host_state_get()->quit_px)
#define quit_w (bb_pause_host_state_get()->quit_w)
#define quit_h (bb_pause_host_state_get()->quit_h)
#else
static bb_pause_config config;
static bool paused;
static unsigned menu_row,state_slot;
static char notice[192];
#define pause_notice_buf notice
static u64 notice_until;
static bb_pause_point pause_point;
#endif
static const char *pause_notice(void)
{
 if(svcGetSystemTick()>=notice_until)return NULL;
 /* a refused load's whole reason stays on the Load board; the card's strip has three lines: its one-line form */
 const char *why=bb_save_refusal(),*brief=bb_save_refusal_brief();
 return why && brief && !strcmp(pause_notice_buf,why)?brief:pause_notice_buf;
}
#define menu_title config.title
static void message(const char *s){bb_pause_notice(s);sfx_play(SFX_ERROR);}   /* the card says why a press could not be done */
static bool save_state(unsigned slot){return bb_save_state(slot,true);}
static bool load_state(unsigned slot){return bb_save_state(slot,false);}
static BB_MENU_CODE void postcard_failed_sync(unsigned slot,char *wording)
{
 ui_postcard_failure(slot,aptShouldClose(),!theme_is_room() && !strcmp(wording,UI_PC_SAVE_FAILED));
 wording[0]=0;
 sfx_play(SFX_ERROR);
}
/* a board card (0..11, then Continue) -> the save service's file index (bb_slots.h) */
static unsigned file_of(int card){return card==PC_CONTINUE?BB_SLOT_CONTINUE:(unsigned)bb_slot_file(card);}

#ifndef BB_HOME_IMAGE_BUILD
const ui_button_t bb_pause_bar[3] = {
    {KEY_B,"Resume",UI_ICON_PLAY,false}, {KEY_X,"Save",UI_ICON_SAVE,false}, {KEY_A,"Select",UI_ICON_OPEN,false}
};
#endif
#define pause_bar bb_pause_bar
#define PAUSE_BAR 3
#ifndef BB_HOME_IMAGE_BUILD
static flist_t menu_list;
static bool undo_ready,undo_delete,undo_checked;
static struct { unsigned file_plus_one; uint32_t crc,saved; } undo_card BB_LATE_BSS;
#endif
static ui_guard_t confirm_guard BB_LATE_BSS;   /* the age of the replace or toss question from its first drawn frame: its second press waits (ui_guard.h) */
/* Stable row IDs. rows_build sets their display order. */
enum {K_RESUME=BB_PAUSE_RESUME,K_UNDO=BB_PAUSE_UNDO,K_SAVE=BB_PAUSE_SAVE,K_LOAD=BB_PAUSE_LOAD,K_SETTINGS=BB_PAUSE_SETTINGS,
 K_CONTROLS=BB_PAUSE_CONTROLS,K_CHEATS=BB_PAUSE_CHEATS,K_SYSTEM=BB_PAUSE_SYSTEM,K_RESET=BB_PAUSE_RESET,K_QUIT=BB_PAUSE_QUIT};
typedef struct {unsigned char kind,index;} pause_item;
#define PAUSE_ITEMS 24
static pause_item items[PAUSE_ITEMS];
static int nitems;
#ifndef BB_HOME_IMAGE_BUILD
/* "Quit game": it goes back to the game's shelf, not the room (deep UI test F08) */
static const char *const kind_name[]={"Resume","Undo","Save postcard","Load postcard","Settings","Controls","Cheats","",UI_RESTART_GAME,"Quit game"};
static const unsigned char kind_icon[]={UI_ICON_PLAY,UI_ICON_BACK,UI_ICON_SAVE,UI_ICON_LOAD,UI_ICON_SLIDERS,UI_ICON_PADS,UI_ICON_STAR,UI_ICON_NONE,UI_ICON_RESET,UI_ICON_EXIT};
_Static_assert(sizeof(kind_name)/sizeof(*kind_name)==BB_PAUSE_KINDS && sizeof(kind_icon)==BB_PAUSE_KINDS,"one name and icon per shared row");
static int closing_row=-1,pressed_row=-1;
#endif
static bool card_closing(void){return __atomic_load_n(&ui_resume_pending,__ATOMIC_ACQUIRE)>>24==UI_MOTION_PHASE_OUT;}
/* A hand-over is still dimming out or in (ui_swap_keys would buffer what is pressed now). */
static bool card_fading(void)
{
 u32 state=__atomic_load_n(&ui_resume_pending,__ATOMIC_ACQUIRE),phase=state>>24;
 if(!phase)return false;
 if(phase!=UI_MOTION_PHASE_IN)return true;
 u32 now=(u32)(svcGetSystemTick()/(SYSCLOCK_ARM11/UI_MOTION_CLOCK_HZ));
 return ((now-state) & 0xffffff)<UI_MOTION_CLOCK_HZ*UI_MOTION_DIM_S;
}
PSX3D_COLD bool bb_pause_closing(int *row, u32 *keys)
{
 if(closing_row<0)return false;
 if(!card_closing()){closing_row=-1;return false;}
 *row=closing_row;*keys&=UI_SWAP_REMOTE;
 return true;
}
PSX3D_COLD u32 bb_pause_swap_keys(int row, u32 keys, u32 swaps)
{
 if(card_fading())keys&=~KEY_A;   // never buffered into an activation of whatever row is selected when it ends
 u32 out=ui_swap_keys(keys,swaps);
 if(out){closing_row=pressed_row=-1;return out;}
 if(keys&swaps)pressed_row=row;   // taken now, or held while the card is still opening
 if(card_closing() && closing_row<0)closing_row=pressed_row>=0?pressed_row:row;
 return out;
}
#ifndef BB_HOME_IMAGE_BUILD
PSX3D_COLD void bb_pause_rows_open(void){closing_row=pressed_row=-1;}
static int *open_card_row;
PSX3D_COLD void bb_pause_card_open(int *row){bb_pause_rows_open();open_card_row=row;}
#endif
PSX3D_COLD u32 bb_pause_card_swap_keys(u32 keys, u32 swaps){return bb_pause_swap_keys(*open_card_row,keys,swaps);}
#ifndef BB_HOME_IMAGE_BUILD
const char *bb_pause_row_name(int kind){return kind>=0 && kind<BB_PAUSE_KINDS?kind_name[kind]:"";}
unsigned char bb_pause_row_icon(int kind){return kind>=0 && kind<BB_PAUSE_KINDS?kind_icon[kind]:UI_ICON_NONE;}
#endif
static bool system_row_shown(unsigned i)
{
 const bb_pause_row *r=&config.system->pause_rows[i];
 return !r->visible || r->visible();
}
static void rows_build(void)
{
 static const unsigned char order[]={K_RESUME,K_UNDO,K_SAVE,K_LOAD,K_RESET,K_QUIT,K_SETTINGS,K_CONTROLS,K_CHEATS,K_SYSTEM};
 nitems=0;
 for(unsigned pos=0;pos<sizeof(order);pos++) {
  int k=order[pos];
  if(k==K_UNDO && !undo_ready && !undo_delete)continue;
  if(k==K_CONTROLS && !config.system->controls)continue;
  if(k==K_CHEATS && !config.system->cheats)continue;
  if(k==K_SYSTEM) {
   for(unsigned i=0;i<config.system->npause_rows && nitems<PAUSE_ITEMS;i++)
    if(system_row_shown(i))items[nitems++]=(pause_item){K_SYSTEM,(unsigned char)i};
   continue;
  }
  if(nitems<PAUSE_ITEMS)items[nitems++]=(pause_item){(unsigned char)k,0};
 }
}
static const bb_pause_row *system_row(int row){return &config.system->pause_rows[items[row].index];}
static int pause_find_system_icon(unsigned char icon)
{
 for(int i=0;i<nitems;i++)if(items[i].kind==K_SYSTEM && system_row(i)->icon==icon)return i;
 return -1;
}
static int pause_count(void){return nitems;}
/* Slots used, read when the card opens and after each save (12 stat calls; nothing per frame). */
static bb_pause_slots slots_now={-1,0,-1,0};
#define used_count slots_now.used
#define free_slot slots_now.free_card
static void slots_scan(void)
{
 used_count=0;free_slot=-1;
 uint32_t present=bb_save_slots_present();   /* not a stat per slot: ~1 s on the Old (bb_save.c) */
 for(int i=0;i<PC_SLOTS;i++) {
  if(present>>file_of(i)&1)used_count++;
  else if(free_slot<0)free_slot=i;
 }
}
#define SAVED_SECONDS 3
void bb_pause_slots_saved(bb_pause_slots *s,int card){sfx_play(SFX_SAVE);s->saved_card=card;s->saved_until=svcGetSystemTick()+SAVED_SECONDS*SYSCLOCK_ARM11;}
void bb_pause_row_value(int kind,const bb_pause_slots *sl,ui_card_row_t *out)
{
 static char save_text[24];
 switch(kind) {
 case BB_PAUSE_SAVE:
  if(sl->saved_card>=0 && svcGetSystemTick()<sl->saved_until){snprintf(save_text,sizeof(save_text),"Saved");out->tone=UI_TONE_GREEN;}
  else if(sl->free_card>=0){snprintf(save_text,sizeof(save_text),"\xee\x80\x82 postcard %d",bb_slot_shown(sl->free_card));   /* the X button's glyph, not the letter */out->tone=UI_TONE_BLUE;}
  else snprintf(save_text,sizeof(save_text),"All %d used",PC_SLOTS);
  out->value=save_text;break;
 case BB_PAUSE_LOAD:out->value=">";out->dim=false;break;
 case BB_PAUSE_SETTINGS:case BB_PAUSE_CONTROLS:case BB_PAUSE_CHEATS:case BB_PAUSE_RESET:out->value=">";break;
 default:break;
 }
}
#ifndef BB_HOME_IMAGE_BUILD
/* "Select + R" for hotkey i (the input's own "SELECT+R"), "" when it is off. */
const char *bb_pause_hotkey(int i)
{
 static char out[32];
 const char *name=input_hotkey_combo_name(input_hotkey_get(i));
 if(!strcmp(name,"off"))return "";
 return ui_keys_text(name,out,sizeof(out));
}
#endif
static const char *pause_label(int row,void *ud)
{
 (void)ud;
 return items[row].kind==K_SYSTEM?system_row(row)->label:bb_pause_row_name(items[row].kind);
}
#ifndef BB_HOME_IMAGE_BUILD
static uint32_t undo_time BB_MENU_BSS;
BB_MENU_CODE void bb_undo_mark(void){undo_time=history_now();}
BB_MENU_CODE const char *bb_undo_age(void)
{
 static char age[24] BB_MENU_BSS;
 history_age_text(age,sizeof age,undo_time);
 return age;
}
#endif
static void card_row(int row,void *ud,ui_card_row_t *out)
{
 (void)ud;
 pause_item it=items[row];
 out->label=pause_label(row,NULL);out->icon=bb_pause_row_icon(it.kind);out->tone=UI_TONE_RED;
 bb_pause_row_value(it.kind,&slots_now,out);
 switch(it.kind) {
 case K_UNDO:if(!undo_delete)out->value=bb_undo_age();break;
 case K_SYSTEM: {
  const bb_pause_row *r=system_row(row);
  out->value=r->value?r->value():NULL;out->icon=r->icon;out->tone=r->tone;out->arrows=r->arrows;
  out->dim=r->enabled && !r->enabled();
  break;
 }
 default:break;
 }
}
static void draw_paused_top(void *unused); /* rendered by the shared pause component */
static void game_in_glass(void *unused);
static void draw_pause(void *unused); /* rendered by the shared pause component */
typedef struct { const char *title,*text; ui_button_t bar[2]; } bb_confirm_t;
static void draw_confirm(void *ud); /* rendered by the shared pause component */
bool bb_pause_confirm(const char *title,const char *text,const char *action) {
    bb_confirm_t c={title,text,{{KEY_B,"Cancel",UI_ICON_CROSS,false},{KEY_A,action,(u8)ui_action_icon(action,UI_ICON_CHECK),false}}};   /* the answer's own icon */
    bool released=false;   /* every question here loses progress (Reset): the opening button is let go first, A waits UI_GUARD_DESTRUCTIVE_TICKS */
    ui_page_navigate(PAGE_DESTRUCTIVE_OPEN);
    sfx_play(SFX_DIALOG);ui_swap_enter();   /* the press that opened it never answers it */
    while(aptMainLoop()) {
        dev_tick_keys();input_poll();
#ifdef __3DS__
        u32 k=input_keys_down();
        if(k&KEY_TOUCH){   /* the popup's two buttons: the left one is A's action, the right one is B's Cancel */
            touchPosition tp;hidTouchRead(&tp);
            int hit=r15_confirm_popup_hit((float)tp.px,(float)tp.py);
            if(hit==0)k|=KEY_A;else if(hit==1)k|=KEY_B;
        }
#else
        u32 k=ui_header_back(ui_bar_input(c.bar,2,input_keys_down()));
#endif
        k=ui_swap_confirm_keys_for(released?k:k&KEY_B,true,UI_SWAP_MENU);
        if(!(input_keys_held()&(KEY_A|KEY_B|KEY_TOUCH)))released=true;
        if(k&KEY_B){sfx_play(SFX_DENY);ui_page_navigate(PAGE_QUESTION_BACK);return false;}
        if(released && (k&KEY_A)){sfx_play(SFX_CONFIRM);ui_page_navigate(PAGE_QUESTION_BACK);return true;}
        ui_pause_frame();ui_begin();ui_page_present(false,draw_paused_top,draw_confirm,&c);
    }
    return false;
}
/* The Continue question, the same for every system (deep UI test Old F3): A plays on, X starts over after
 * one more question; B goes back to the shelf with nothing played (it used to start over). */
#ifndef BB_HOME_IMAGE_BUILD
const ui_button_t bb_continue_bar[4]={{KEY_B,"Back",UI_ICON_BACK,R15_BAR_ANSWERS},{KEY_X,"Start over",UI_ICON_START,false},{KEY_A,"Continue",UI_ICON_PLAY,false},{KEY_Y,"Older",UI_ICON_LOAD,false}};
#endif
int bb_continue_input(u32 keys,bool older)
{
 /* B and Y: the gate's back / select. A and a confirmed start over hand over to the game: their sound now. */
 if(keys&KEY_B)return BB_CONTINUE_BACK;
 if(keys&KEY_A){sfx_now(SFX_SELECT);return BB_CONTINUE_YES;}
 if(older && (keys&KEY_Y))return BB_CONTINUE_OLDER;
 if(keys&KEY_X) {
  if(ui_confirm_destructive_action("Start over?","Continue goes to Backups.\nPostcards & saves stay.","A  Start over",false)){sfx_flush();return BB_CONTINUE_OVER;}
  ui_question_open();   /* the card dims in again: its answers count only once it is seen */
 }
 return BB_CONTINUE_ASK;
}
#ifndef BB_HOME_IMAGE_BUILD
static bool went_back;
void bb_continue_went_back(void){went_back=true;}
bool bb_continue_went_back_take(void){bool b=went_back;went_back=false;return b;}
#endif
static struct {pc_card card;u32 saved;} continue_view;
#ifndef BB_HOME_IMAGE_BUILD
static bool continue_older BB_LATE_BSS;
#endif
static void draw_continue_top(void *unused); /* rendered by the shared pause component */
static void draw_continue(void *note); /* rendered by the shared pause component */
#ifndef BB_HOME_IMAGE_BUILD
static const char *session_continue_note BB_LATE_BSS;
const char bb_continue_over_failed[] BB_MENU_CONST=UI_CONTINUE_OVER_FAILED;
BB_MENU_CODE void bb_pause_continue_note_set(const char *note)
{
    session_continue_note=note;
}
#endif
static int prompt_loop(void) {
    /* the Continue point's own picture and time (the game has not drawn anything yet) */
    bb_slot_info in={0};
    uint16_t *px=linearAlloc(BB_THUMB_MAX_W*BB_THUMB_MAX_H*2);
    memset(&continue_view,0,sizeof(continue_view));
    bb_save_slot_info(BB_SLOT_CONTINUE,&in,px);
    if(!in.used && !bb_save_continue_present(BB_SLOT_CONTINUE)){if(px)linearFree(px);return BB_CONTINUE_ASK;}
    if(px && in.w)pc_picture(&continue_view.card,px,in.w,in.h);
    if(px)linearFree(px);
    continue_view.saved=in.saved;
    int answer=BB_CONTINUE_ASK;const char *note=session_continue_note;
    bb_save_continue_hold(true);   /* until it is answered, HOME, sleep, Close and the end keep the old one */
    continue_older=bb_save_older(NULL);
    ui_page_navigate(PAGE_CONTINUE_OPEN);
    ui_question_open();
    while(aptMainLoop() && answer==BB_CONTINUE_ASK) {
        dev_tick_keys();input_poll();
#ifdef __3DS__
        u32 k=r15_bar_card_touch(bb_continue_bar,BB_CONTINUE_BUTTONS(continue_older),note!=NULL,0,NULL,input_keys_down());
#else
        u32 k=ui_bar_input(bb_continue_bar,BB_CONTINUE_BUTTONS(continue_older),input_keys_down());
#endif
        k=ui_question_swap_keys(k,KEY_A);
        answer=bb_continue_input(k,continue_older);
        if(answer==BB_CONTINUE_OLDER){
            ui_page_navigate(PAGE_OLDER_OPEN);
            if(bb_save_older(bb_older_pick))break;   /* already restored: no second launch load */
            if(bb_save_stopped()){answer=BB_CONTINUE_BACK;break;}
            answer=BB_CONTINUE_ASK;
            ui_page_navigate(PAGE_OLDER_BACK);
            ui_question_open();
            continue;
        }
        if(answer==BB_CONTINUE_YES && !bb_loading_active())ui_swap_cover();
        /* Start over: the old one to the backups first; if it can't be moved nothing starts over (it stays, held) */
        if(answer==BB_CONTINUE_OVER && !ui_question_aside()){answer=BB_CONTINUE_ASK;note=bb_continue_over_failed;}   /* (a failed one puts the card up again: its answers count once it is seen) */
        if(answer!=BB_CONTINUE_ASK)break;
        ui_pause_frame();ui_begin();ui_page_present(false,draw_continue_top,draw_continue,(void *)note);
    }
    pc_card_clear(&continue_view.card);
    if(answer==BB_CONTINUE_ASK)answer=BB_CONTINUE_BACK;   /* closed while asking: nothing was chosen */
    if(answer==BB_CONTINUE_BACK)bb_continue_went_back();   /* the hold stays to the end: nothing is made */
    else if(answer==BB_CONTINUE_YES)bb_save_continue_answered();
    return answer;
}
/* The Continue question is a page of the notebook: it turns in, and back when it is left with B (to the shelf). */
int bb_pause_prompt(void)
{
    bb_loading_pause(true);
    int answer=prompt_loop();
    bb_loading_pause(false);
    if(answer==BB_CONTINUE_BACK && aptMainLoop())ui_page_navigate(PAGE_CONTINUE_BACK);
    else if(answer==BB_CONTINUE_YES || answer==BB_CONTINUE_OVER || answer==BB_CONTINUE_OLDER)ui_page_game_started();
    return answer;
}
/* Save state / Load state: the postcard board (postcards.h). It opens from one folder listing
 * (bb_save_slots_present); the listed cards are then read one at a time, the selected one first, with the
 * same per-card read the board used to make for every card before its first frame (bb_save_slot_info), on
 * the save service's thread so the board keeps drawing and answering (board_fill). The listing
 * only draws the board. A or X reads its card first when that card was not read yet (listed or not), and A
 * always does when it would save with no question (Save on a free card): a file the listing missed, or a
 * name the SD card cannot answer for, is then a used card, and the press asks first as it always has
 * (Replace? / Toss?). A Load press on a card that read used where it was drawn free only shows it. */
static BB_MENU_CODE void slot_update(pc_view *v,bb_slot_token *tokens,int i,const bb_slot_info *in,const uint16_t *px)
{
 pc_card *c=&v->card[i];
 pc_card_clear(c);
 c->used=in->used;c->saved=in->saved;c->played=in->played;
 if(tokens)tokens[i]=in->token;
 if(in->w && px)pc_picture(c,px,in->w,in->h);
}
static BB_MENU_CODE void slot_read(pc_view *v,bb_slot_token *tokens,int i,uint16_t *px,bool verify)
{
 bb_slot_info in;
 if(verify)bb_save_slot_info_verified(file_of(i),&in,px);
 else bb_save_slot_info(file_of(i),&in,px);
 slot_update(v,tokens,i,&in,px);
}
/* One card's reads off the menu thread (postcard_fill.c), into the board's picture buffer; the board only puts
 * the finished card up (a texture upload, a few ms). One read at a time; the buffer is the reader's until the
 * read is taken. */
typedef struct { pc_fill_job job; bb_slot_info info; uint16_t *px; } board_fill;
static BB_MENU_CODE void board_fill_read(pc_fill_job *job)
{board_fill *f=(board_fill *)job;bb_save_slot_info(file_of(job->card),&f->info,f->px);}
/* A started read onto its card once it has finished; wait: now. v NULL: the board is closing, nothing is put
 * up. false: still reading. */
static BB_MENU_CODE bool board_fill_take(pc_view *v,bb_slot_token *tokens,board_fill *f,bool wait,uint32_t *shown)
{
 if(f->job.card<0)return true;
 if(wait)pc_fill_wait(&f->job);
 else if(!pc_fill_done(&f->job))return false;
 if(v){slot_update(v,tokens,f->job.card,&f->info,f->px);if(shown)*shown|=1u<<f->job.card;}
 f->job.card=-1;
 return true;
}
/* Back from Home or sleep: Continue may have been written meanwhile, so drop any pre-suspend read of it and
 * queue a fresh read (shown keeps its bit so an immediate press still compares against what the board showed). */
static BB_MENU_CODE void board_after_suspend(board_fill *f,unsigned *suspends,uint32_t *listed,uint32_t *unread)
{
 if(f->job.suspended==*suspends)return;
 *suspends=f->job.suspended;
 if(f->job.card==PC_CONTINUE)f->job.card=-1;
 *listed|=1u<<PC_CONTINUE;*unread|=1u<<PC_CONTINUE;
}
#define BOARD_DIRS (KEY_UP|KEY_DOWN|KEY_LEFT|KEY_RIGHT|KEY_CPAD_UP|KEY_CPAD_DOWN|KEY_CPAD_LEFT|KEY_CPAD_RIGHT)
/* The card the next read is for: the selected one, else the nearest unread one. -1: all read. */
static BB_MENU_CODE int board_next(uint32_t unread,int sel)
{
 int best=-1,best_d=PC_CARDS;
 for(int i=0;i<PC_CARDS;i++)if(unread>>i&1) {
  int d=i>sel?i-sel:sel-i;
  if(d<best_d){best_d=d;best=i;}
 }
 return best;
}
/* After a frame: a finished read goes up and the next one starts (the selected card first; none while a card
 * animates; Continue only while nothing is being saved, so it is never read while written). */
static BB_MENU_CODE void board_fill_step(pc_view *v,bb_slot_token *tokens,board_fill *f,uint32_t *unread,uint32_t listed,uint32_t *shown)
{
 if(!board_fill_take(v,tokens,f,false,shown) || pc_animating(v))return;
 int next=board_next(*unread&listed&(bb_later_idle()?~0u:~(1u<<PC_CONTINUE)),v->sel);
 if(next>=0){*unread&=~(1u<<next);pc_fill_start(&f->job,next,board_fill_read);}
}
/* Does the card show what a read by name just found? A card not read yet (drawn from the listing) showed
 * only that it is used; a read one, its time, play time and picture too. */
static BB_MENU_CODE bool board_shows(const pc_card *c,const bb_slot_info *in,const uint16_t *px,bool read)
{
 if(c->used!=in->used)return false;
 if(!read)return true;
 if(c->saved!=in->saved || c->played!=in->played)return false;
 if(!px || (!c->full && in->w))return true;   /* no picture to compare (memory): the times decide */
 return c->full?c->fw==in->w && c->fh==in->h && !memcmp(c->full,px,(size_t)in->w*in->h*2):!in->w;
}
/* What a press (A or X: Load, Save, Replace, Toss, either answer) acts on is the exact copy shown on the card.
 * Opening Replace? or Toss? on an already-read card with a verified token does no SD read; actions (Load,
 * Replace, Toss) join any reader in flight and check that token directly against the copy loaded, preserved or
 * removed. Unread cards, apparent free cards, suspended Continue or unverifiable tokens read by name first. */
static BB_MENU_CODE u32 board_check(pc_view *v,bb_slot_token *tokens,const bb_slot_token *confirm_tok,
 uint32_t *unread,uint32_t *shown,u32 k,uint16_t *px,board_fill *f)
{
 if(!(k&(KEY_A|KEY_X)))return k;
 int i=v->sel;
 bool read=(*shown>>i&1)!=0,busy=(*unread>>i&1)!=0 || f->job.card==i;
 bool fresh=read && !busy && v->card[i].used && tokens[i].kind!=BB_SLOT_TOKEN_NONE;
 if(fresh && v->saving && (k&KEY_A) && !v->confirm_replace)return k;
 if(fresh && (k&KEY_X) && !v->confirm_delete && i<PC_SLOTS)return k;
 if(fresh && ((v->saving && (k&KEY_A) && v->confirm_replace && confirm_tok->kind!=BB_SLOT_TOKEN_NONE) ||
              ((k&KEY_X) && v->confirm_delete && i<PC_SLOTS && confirm_tok->kind!=BB_SLOT_TOKEN_NONE) ||
              (!v->saving && (k&KEY_A)))){
  board_fill_take(v,tokens,f,true,shown);
  if(i==PC_CONTINUE)bb_save_settle();
  return k;
 }
 bool in_flight=f->job.card==i;
 if(in_flight){
  bool was_used=v->card[i].used;
  bb_slot_token was_tok=tokens[i];
  board_fill_take(v,tokens,f,true,shown);
  if(i==PC_CONTINUE)bb_save_settle();
  *unread&=~(1u<<i);
  bool same=read?bb_slot_token_equal(&was_tok,&tokens[i]):v->card[i].used==was_used;
  if(same && (tokens[i].kind!=BB_SLOT_TOKEN_NONE || v->saving || (k&KEY_X)))return k;
  bool asking=v->confirm_replace || v->confirm_delete;
  v->confirm_replace=v->confirm_delete=false;
  return asking || (!v->saving && (k&KEY_A))?k&~(KEY_A|KEY_X):k;
 }
 board_fill_take(v,tokens,f,true,shown);
 if(i==PC_CONTINUE)bb_save_settle();
 bb_slot_info in;
 bb_save_slot_info(file_of(i),&in,px);
 *unread&=~(1u<<i);
 bool same=board_shows(&v->card[i],&in,px,read) && (!read || bb_slot_token_equal(&tokens[i],&in.token));
 if(same && read)return k;
 slot_update(v,tokens,i,&in,px);
 *shown|=1u<<i;
 if(same && (in.token.kind!=BB_SLOT_TOKEN_NONE || v->saving || (k&KEY_X)))return k;
 bool asking=v->confirm_replace || v->confirm_delete;
 v->confirm_replace=v->confirm_delete=false;
 return asking || (!v->saving && (k&KEY_A))?k&~(KEY_A|KEY_X):k;
}
/* Where loading opens, trunk's rule: the last slot used this session if it holds a postcard, else the
 * newest (equal dates: the first; a card with no date counts as oldest). The dates come with the reads, so
 * the board opens on its first listed card and moves there once every listed card is read (board_settle). */
static BB_MENU_CODE int board_newest(const pc_view *v,int open)
{
 if(v->card[open].used)return open;
 int best=-1;
 for(int i=0;i<PC_CARDS;i++)if(v->card[i].used && (best<0 || v->card[i].saved>v->card[best].saved))best=i;
 return best<0?open:best;
}
static int slot_bar(pc_view *v)
{
 return v->nbar=pc_bar_build(v->bar,v->saving,v->confirm_replace || v->confirm_delete,v->card[v->sel].used,v->sel<PC_SLOTS,v->can_backups);
}
enum { SLOTS_MENU=-3, SLOTS_QUIT=-2, SLOTS_BACK=-1 };
#ifndef BB_HOME_IMAGE_BUILD
const char saving_postcard[] BB_MENU_CONST="Saving...";
#endif
static const char tossing_postcard[] BB_MENU_CONST="Tossing...";
static const char board_menu_label[] BB_MENU_CONST="Menu";
static const ui_button_t board_menu BB_MENU_DATA={KEY_B,board_menu_label,UI_ICON_BACK,false};
static BB_MENU_CODE bool board_menu_pressed(u32 edges)
{
    if(ui_header_back(ui_bar_input(&board_menu,1,edges)) & KEY_B)return true;
    if(!(edges & KEY_TOUCH))return false;
    touchPosition p;
    hidTouchRead(&p);
    return p.px>=UI_PLAY_DETAIL_MENU_X && p.px<UI_PLAY_DETAIL_MENU_X+UI_PLAY_DETAIL_MENU_W &&
           p.py>=UI_PLAY_DETAIL_MENU_Y && p.py<UI_PLAY_DETAIL_MENU_Y+UI_PLAY_DETAIL_MENU_H;
}

static BB_MENU_CODE int board_saved(pc_view *v,bb_slot_token *tokens,const bb_slot_info *info,uint16_t *px)
{
 if(tokens && tokens[v->sel].kind==BB_SLOT_TOKEN_VALID) {
  undo_card.file_plus_one=file_of(v->sel)+1;
  undo_card.crc=tokens[v->sel].crc;
  undo_card.saved=v->card[v->sel].saved;
  bb_undo_mark();undo_ready=undo_checked=true;
  undo_delete=false;
 }
 state_slot=v->sel;
 ui_postcard_saved(file_of(v->sel));
 if(info)slot_update(v,tokens,v->sel,info,px);
 else slot_read(v,tokens,v->sel,px,false);   // synchronous save: the sidecars are on disk
 v->notice=NULL;
 pc_animate(v,PC_ANIM_STAMP,v->sel);sfx_card_closes();
 return v->sel;
}

static BB_MENU_CODE int board_save_step(pc_view *v,bb_slot_token *tokens,uint32_t *shown,bb_numbered_save *save,bool *writing,uint16_t *px)
{
 if(!bb_later_done(&save->task))return SLOTS_BACK;
 bb_save_collect();
 *writing=false;
 if(save->saved) {
#ifdef BB_PICTURE_LOSS_KEEP
  if(save->picture_lost)bb_pause_notice(BB_NOTICE_NO_PICTURE);
#endif
  return board_saved(v,tokens,&save->info,px);
 }
 v->notice=NULL;
 if(save->stale) {
  slot_read(v,tokens,v->sel,px,true);
  *shown|=1u<<v->sel;
  return SLOTS_BACK;
 }
 ui_postcard_failure(save->slot,false,false);sfx_play(SFX_ERROR);
 return SLOTS_BACK;
}
static BB_MENU_CODE int board_load_card(pc_view *v,bb_slot_token *tokens,uint32_t *shown,uint16_t *px)
{
 unsigned slot=file_of(v->sel);
 bool stale=false,saved_undo=false;
 pause_notice_buf[0]=0;
 bool loaded=bb_save_state_expected(slot,false,&tokens[v->sel],&stale,&saved_undo);
 if(saved_undo)bb_undo_mark();
 if(loaded) {
  undo_card.file_plus_one=0;undo_delete=false;undo_ready=saved_undo;
  if(v->sel<PC_SLOTS)state_slot=v->sel;
  sfx_play(SFX_LOAD);sfx_card_closes();
  return v->sel;
 }
 if(stale) {
  slot_read(v,tokens,v->sel,px,true);
  *shown|=1u<<v->sel;
  return SLOTS_BACK;
 }
 if(saved_undo || !bb_save_refusal()){undo_card.file_plus_one=0;undo_delete=false;undo_ready=saved_undo;}
 pc_notice(v,pause_notice_buf);
 return SLOTS_BACK;
}
static BB_MENU_CODE bool board_toss_card(pc_view *v,bb_slot_token *tokens,const bb_slot_token *confirm_tok,uint32_t *shown,uint16_t *px)
{
 bool stale=false;
 pause_notice_buf[0]=0;
 if(bb_save_delete_expected(file_of(v->sel),confirm_tok,&stale)) {
  undo_ready=false;undo_delete=true;
  pc_animate(v,PC_ANIM_TOSS,v->sel);
  return true;
 }
 if(stale) {
  slot_read(v,tokens,v->sel,px,true);
  *shown|=1u<<v->sel;
 } else if(pause_notice_buf[0]) {
  ui_confirm_ok(UI_PC_DELETE_TITLE,UI_PC_CHECK_SD,true);
  pause_notice_buf[0]=0;
 }
 return false;
}
static BB_MENU_CODE bool board_delete_start(pc_view *v,bb_slot_token *tokens,const bb_slot_token *confirm_tok,
                                           uint32_t *shown,uint16_t *px,bb_numbered_delete *del,int *tossed,u64 *last_tick)
{
 bool stale=false;
 if(bb_save_delete_start_expected(del,file_of(v->sel),confirm_tok,&stale)) {
  v->notice=tossing_postcard;
  return true;
 }
 if(stale) {
  slot_read(v,tokens,v->sel,px,true);
  *shown|=1u<<v->sel;
  *last_tick=svcGetSystemTick();
 } else if(board_toss_card(v,tokens,confirm_tok,shown,px)) {
  *tossed=v->sel;
 }
 return false;
}
static BB_MENU_CODE __attribute__((optimize("Os"), noinline)) void board_delete_step(pc_view *v,bb_slot_token *tokens,uint32_t *shown,bb_numbered_delete *del,bool *deleting,int *tossed,uint16_t *px)
{
 if(!bb_later_done(&del->task))return;
 *deleting=false;
 v->notice=NULL;
 if(del->deleted) {
  undo_ready=false;undo_delete=true;
  pc_animate(v,PC_ANIM_TOSS,v->sel);
  *tossed=v->sel;
 } else if(del->stale) {
  slot_read(v,tokens,v->sel,px,true);
  *shown|=1u<<v->sel;
 } else if(del->failed) {
  ui_confirm_ok(UI_PC_DELETE_TITLE,UI_PC_CHECK_SD,true);
 }
}
static BB_MENU_CODE int board_save_sync(pc_view *v,bb_slot_token *tokens,const bb_slot_token *exp,uint32_t *shown,uint16_t *px,bool *unshown_failure)
{
 bool stale=false;
 pause_notice_buf[0]=0;
 if(bb_save_state_expected(file_of(v->sel),true,exp,&stale,NULL))return board_saved(v,tokens,NULL,px);
 v->notice=NULL;
 if(stale){slot_read(v,tokens,v->sel,px,true);*shown|=1u<<v->sel;return SLOTS_BACK;}
 postcard_failed_sync(file_of(v->sel),pause_notice_buf);
 *unshown_failure=true;
 return SLOTS_BACK;
}
static BB_MENU_CODE void board_settle_writes(bool writing, bb_numbered_save *save, bool deleting, bb_numbered_delete *del)
{
    if(writing) {
        bb_save_settle();
        bb_save_collect();
        if(save->saved)ui_postcard_saved(save->slot);
        else if(!save->stale)ui_postcard_failure(save->slot,aptShouldClose(),false);
    }
    if(deleting) {
        bb_save_settle();
        if(del->deleted){undo_ready=false;undo_delete=true;}
    }
}
/* End the postcard read before entering the sheet. Only after it unmaps
 * may the separate restore image confirm and apply a selection. Return true
 * to close the board (Back, shutdown or a successful restore). */
static BB_MENU_CODE bool board_visit_backups(pc_view *v,bb_slot_token *tokens,board_fill *fill,
 uint32_t *shown,int *result)
{
 board_fill_take(v,tokens,fill,true,shown);
 hist_entry_t choice;
 backup_result action=bb_save_backups(&choice,&fill->job.suspended,backup_open);
 if(action==BACKUP_BACK)return true;
 if(action==BACKUP_UNAVAILABLE)v->can_backups=false;
 if(action!=BACKUP_STATE && action!=BACKUP_GAME)return false;
 pause_notice_buf[0]=0;
 if(bb_save_restore_backup(action==BACKUP_GAME,&choice)){
  undo_card.file_plus_one=0;
  undo_delete=undo_ready=false;
  sfx_play(SFX_LOAD);sfx_card_closes();
  *result=PC_CONTINUE;
  return true;
 }
 if(!gspHasGpuRight() || aptShouldClose()){*result=SLOTS_QUIT;return true;}
 if(pause_notice_buf[0])pc_notice(v,pause_notice_buf);
 ui_page_navigate(PAGE_POSTCARDS_PREV);
 return false;
}

// Back returns to the same pause row.
static int slots_run(bool saving) {
    pc_view *v=calloc(1,sizeof(*v));
    if(!v)return SLOTS_BACK;
    unsigned linear_before=(unsigned)(linearSpaceFree()/1024);
    pc_open(v,saving,true,config.title,config.system->short_name);
    v->can_backups=!saving && backup_open(NULL)==BACKUP_READY;
    uint16_t *px=linearAlloc(BB_THUMB_MAX_W*BB_THUMB_MAX_H*2);   /* not the game's heap */
    uint32_t unread=(1u<<PC_CARDS)-1u,listed=0,shown=0,present=bb_save_slots_present();   /* no card read yet */
    bb_slot_token tokens[PC_CARDS],confirm_tok={0};
    memset(tokens,0,sizeof(tokens));
    for(int i=0;i<PC_CARDS;i++)if(present>>file_of(i)&1){listed|=1u<<i;v->card[i].used=true;}   /* drawn used until read */
    {int used=0;for(int i=0;i<PC_CARDS;i++)used+=v->card[i].used;
     log_printf("pause: %s board, %d of %d cards used, linear free %uK -> %uK (the board took %uK)\n",saving?"save":"load",used,PC_CARDS,
      linear_before,(unsigned)(linearSpaceFree()/1024),linear_before-(unsigned)(linearSpaceFree()/1024));}
    unsigned w,h;
    if(saving && px && bb_save_picture(px,&w,&h))pc_picture(&v->now,px,w,h);
    v->sel=state_slot<PC_SLOTS?(int)state_slot:0;
    const int open_sel=v->sel;
    bool settle=!saving;   /* loading: one move to the newest once the dates are read, until the first press or touch */
    if(!saving && !v->card[v->sel].used)   // loading: start on the first listed card (dates come with the reads)
        for(int i=PC_CARDS-1;i>=0;i--)if(v->card[i].used)v->sel=i;
    int result=SLOTS_BACK,tossed=-1;
    bool return_to_menu=false,writing=false,deleting=false,unshown_failure=false;
    bb_numbered_save save={0};
    bb_numbered_delete del={0};
    board_fill fill={.job={.card=-1,.toss_state=&del.task.state},.px=px};
    pc_fill_guard(&fill.job);   /* Home, sleep and exit wait for a read in flight */
    unsigned suspends=0;
    u64 last_tick=svcGetSystemTick();
    ui_page_navigate(PAGE_POSTCARDS_OPEN);
    while(true) {
        if(!aptMainLoop() || !gspHasGpuRight() || dev_tick(true)){result=SLOTS_QUIT;break;}
        input_poll();
        board_after_suspend(&fill,&suspends,&listed,&unread);
        u32 edges=input_keys_down();
        u32 k=0;
        if(edges || (input_keys_held()&BOARD_DIRS))settle=false;   /* the player is choosing: no move after this */
        if(writing || result>=0) return_to_menu |= board_menu_pressed(edges);
        if(writing) {
            result=board_save_step(v,tokens,&shown,&save,&writing,px);
            if(!writing){
                unshown_failure=result<0 && !save.stale;
                last_tick=svcGetSystemTick();   // a new notice keeps its time after HOME or sleep
            }
        } else if(deleting) {
            board_delete_step(v,tokens,&shown,&del,&deleting,&tossed,px);
            if(!deleting)last_tick=svcGetSystemTick();
        } else if(result>=0) {
            // The completed board accepts one Menu request while the stamp lands
            // or the board fades away. Never replay the save press into Pause.
            if(!pc_animating(v)) {
                if(return_to_menu)break;
                k=KEY_START;
            }
        } else if(!pc_animating(v)) {
            slot_bar(v);
            k=pc_bar_keys(v,edges);
            if(v->can_backups && !v->confirm_delete && (k&KEY_R)){
                if(board_visit_backups(v,tokens,&fill,&shown,&result))break;
                last_tick=svcGetSystemTick();
                continue;
            }
            int before=v->sel;
            if(pc_input(v,&k))k|=KEY_A;
            if(v->sel!=before)settle=false;   /* moved by the player, a held key's repeat too */
        }
        k=ui_swap_keys(k,KEY_START);
        if(!writing && !deleting && result<0)k=board_check(v,tokens,&confirm_tok,&unread,&shown,k,px,&fill);
        if(k&KEY_START)break;   // the stamp has landed
        if(k&KEY_B) {
            if(!v->confirm_replace && !v->confirm_delete){state_slot=v->sel<PC_SLOTS?(unsigned)v->sel:state_slot;break;}
            v->confirm_replace=v->confirm_delete=false;k=0;
        }
        /* replace and toss ask again with the same button: that second press waits UI_GUARD_DESTRUCTIVE_TICKS */
        if(v->confirm_replace || v->confirm_delete)k=ui_guard_keys(k,ui_guard_age(&confirm_guard,ui_motion_clock()),UI_GUARD_DESTRUCTIVE_TICKS);
        bool pick=(k&KEY_A)!=0;
        pc_card *c=&v->card[v->sel];
        if(pick && v->saving) {
            if(v->sel==PC_CONTINUE)pc_notice(v,"Continue is written for you when you leave the game.");
            else if(c->used && !v->confirm_replace){
                ui_page_navigate(PAGE_POSTCARD_INLINE);
                v->confirm_replace=true;v->confirm_delete=false;confirm_tok=tokens[v->sel];
                ui_guard_arm(&confirm_guard,0);
            }
            else {
                const bb_slot_token *exp=v->confirm_replace?&confirm_tok:&tokens[v->sel];
                bool stale=false;
                v->confirm_replace=false;return_to_menu=false;
                writing=bb_save_numbered_start_expected(&save,file_of(v->sel),px,exp,&stale);
                if(writing)v->notice=saving_postcard;
                else if(stale){slot_read(v,tokens,v->sel,px,true);shown|=1u<<v->sel;last_tick=svcGetSystemTick();}
                else {result=board_save_sync(v,tokens,exp,&shown,px,&unshown_failure);last_tick=svcGetSystemTick();}
            }
        } else if(pick && c->used) {
            result=board_load_card(v,tokens,&shown,px);
            if(result>=0)continue;
        }
        if((k&KEY_X) && c->used && v->sel<PC_SLOTS) {
            if(!v->confirm_delete){
                ui_page_navigate(PAGE_POSTCARD_INLINE);
                v->confirm_delete=true;v->confirm_replace=false;confirm_tok=tokens[v->sel];
                ui_guard_arm(&confirm_guard,0);sfx_play(SFX_MOVE);
            }
            else {
                v->confirm_delete=false;
                deleting=board_delete_start(v,tokens,&confirm_tok,&shown,px,&del,&tossed,&last_tick);
            }
        }
        if(!gspHasGpuRight()){result=SLOTS_QUIT;break;}
        u64 tick=svcGetSystemTick();
        pc_tick(v,(float)(tick-last_tick)/SYSCLOCK_ARM11);
        if(writing || deleting)v->notice_t=2.5f;
        last_tick=tick;
        if(tossed>=0 && !pc_animating(v)){pc_card_clear(&v->card[tossed]);shown&=~(1u<<tossed);tokens[tossed]=(bb_slot_token){.kind=BB_SLOT_TOKEN_EMPTY};tossed=-1;}
        if(settle && !(unread&listed) && fill.job.card<0 && !writing && !deleting && result<0 && !pc_animating(v) && !v->confirm_replace && !v->confirm_delete) {
            settle=false;   /* once, silently, before this frame shows it: the next press meets what it shows */
            v->sel=board_newest(v,open_sel);
        }
        if(writing || result>=0){v->bar[0]=board_menu;v->nbar=1;}
        else if(deleting || pc_animating(v))v->nbar=0;
        ui_pause_frame();ui_begin();ui_page_present(false,postcards_top,postcards_bottom,v);
        if(!writing && !deleting && result<0)board_fill_step(v,tokens,&fill,&unread,listed,&shown);   /* after the frame */
        bool failed_to_menu=unshown_failure && return_to_menu;
        unshown_failure=false;
        if(failed_to_menu){
            result=SLOTS_MENU;
            break;
        }
    }
    board_settle_writes(writing,&save,deleting,&del);
    if(return_to_menu && (result>=0 || result==SLOTS_MENU)) {
        // Reuse the board's slot information so Pause can render immediately.
        used_count=0;free_slot=-1;
        for(int i=0;i<PC_SLOTS;i++) {
            if(v->card[i].used)used_count++;
            else if(free_slot<0)free_slot=i;
        }
        ui_page_navigate(PAGE_POSTCARDS_BACK);
        ui_swap_enter();
        menu_row=0;menu_list.init=false;
        result=SLOTS_MENU;
    } else if(result==SLOTS_BACK || result==SLOTS_MENU)ui_page_navigate(PAGE_POSTCARDS_BACK);
    board_fill_take(NULL,NULL,&fill,true,NULL);   /* a read still going: done before its buffer goes */
    pc_fill_unguard();
    if(px)linearFree(px);
    pc_close(v);
    free(v);
    return result;
}

static __attribute__((noinline,section(".bb_menu.text.pause_settings_run"))) bool settings_run(void)
{
 if(!bb_settings_visible())return true;
 if(!config.system->settings_model && config.settings) {
  ui_page_navigate(PAGE_SETTINGS_OPEN);
  if(!bb_settings_turn())return true;
  bool leaving = config.settings();
  if(!leaving && bb_settings_visible())ui_page_navigate(PAGE_SETTINGS_BACK);
  return leaving || !bb_settings_visible();
 }
 bb_settings_context c={.game=true,.running=true,.title=config.title};
 bb_settings_run(config.system,&c,draw_paused_top,NULL);
 return !bb_settings_turn();
}
/* X: the next free slot in one tap. All twelve used: the Save board, to pick the one to replace.
 * Returns 0 stay in the menu, 1 resume the game (a board save), 2 quit. */
static int save_now(void)
{
 /* The scan said this card is free: check its one file before writing (one stat, only on X), so a
  * scan that missed a file can never put a new postcard over an old one. Used: the board decides. */
 if(free_slot>=0 && !bb_save_absent(file_of(free_slot)))free_slot=-1;   /* there, or unsure (SD error) */
 if(free_slot<0){sfx_play(SFX_SELECT);int result=slots_run(true);return result==SLOTS_QUIT?2:result>=0?1:0;}
#ifdef BB_PICTURE_LOSS_KEEP
 // The warning belongs to the Continue point (taken when the card opened), not to this postcard: a postcard that
 // got its picture must not clear it, and its own "Saved" line must not replace it.
 bool continue_warned=bb_pause_warning_up(pause_notice_buf,svcGetSystemTick(),notice_until);
#endif
 pause_notice_buf[0]=0;
 if(save_state(file_of(free_slot))) {
  state_slot=(unsigned)free_slot;bb_pause_slots_saved(&slots_now,free_slot);ui_postcard_saved(file_of(free_slot));
#ifdef BB_PICTURE_LOSS_KEEP
  if(bb_pause_warning_stays(continue_warned,pause_notice_buf))bb_pause_notice(BB_NOTICE_NO_PICTURE);   // the one line that stays
  else
#endif
  notice_until=0;   // the value says "Saved" and the picture is stamped: no line of red handwriting as well
  slots_scan();
 } else sfx_play(SFX_ERROR);   // bb_save_state left its reason in the notice
 return 0;
}
/* The game's frame when the player quits from the card (the save service's picture, as a postcard takes it). */
#ifndef BB_HOME_IMAGE_BUILD
static uint16_t *quit_px;
static unsigned quit_w,quit_h;
#endif
static void quit_picture_drop(void){if(quit_px)linearFree(quit_px);quit_px=NULL;}
static void quit_picture_take(void)
{
 quit_picture_drop();
 quit_px=linearAlloc(BB_THUMB_MAX_W*BB_THUMB_MAX_H*2);   /* not the game's heap */
 if(quit_px && !bb_save_picture(quit_px,&quit_w,&quit_h))quit_picture_drop();
}
#ifndef BB_HOME_IMAGE_BUILD
bool bb_pause_last_picture(const char *game_path)
{
 if(!quit_px)return false;
 bb_last_picture_save(game_path,quit_px,(int)quit_w,(int)quit_h,(int)quit_w);
 quit_picture_drop();
 return true;
}
#endif
#ifdef __3DS__
static BB_MENU_CODE u32 pause_r15_touch(u32 pending_keys, bool *rail_direct)
{
    if (rail_direct) *rail_direct = false;
    u32 k = pending_keys & ~KEY_TOUCH;
    if (!(pending_keys & KEY_TOUCH)) return k;
    touchPosition tp; hidTouchRead(&tp);
    int ridx = -1, rhit = -1;
    bool rw_avail = config_rewind_on() || pause_find_system_icon(UI_ICON_REWIND) >= 0;
    u32 rk = r15_pause_touch_dispatch(true, rw_avail, false, config.system && config.system->cheats != NULL, (float)tp.px, (float)tp.py, &ridx, &rhit);
    if (ridx >= 0) {
        k |= rk;
        if (ridx == 4) {
            for (int i = 0; i < nitems; i++) if (items[i].kind == K_CHEATS) { menu_row = (unsigned)i; k |= KEY_A; if (rail_direct) *rail_direct = true; break; }
        } else if (ridx == 2 || ridx == 3) {
            int idx = pause_find_system_icon(ridx == 2 ? UI_ICON_REWIND : UI_ICON_FF);
            if (idx >= 0) { menu_row = (unsigned)idx; k |= KEY_A; if (rail_direct) *rail_direct = true; }
        }
    } else if (rhit >= 0) {
        int scroll = (int)menu_row >= R15_PAUSE_VISIBLE_ROWS ? (int)menu_row - R15_PAUSE_VISIBLE_ROWS + 1 : 0;
        int target = scroll + rhit;
        if (target >= 0 && target < nitems) { if ((unsigned)target == menu_row) k |= KEY_A; else menu_row = (unsigned)target; }
    }
    return k;
}
#endif

/* One frame of the pause card (ordinary frames and the ones that wait for a battery write). */
static BB_MENU_CODE void pause_present(void)
{
    rows_build();
    if(menu_row>=(unsigned)nitems)menu_row=nitems-1;
    ui_card_update(&menu_list,menu_row,pause_count());
    ui_pause_frame();
    ui_begin(); ui_page_present(false,draw_paused_top,draw_pause,NULL);
}
/* The GPU queues the bottom swap on completion. A top-screen VBlank alone
 * does not mean the player can see the ready card. Keep dropping input
 * until both steps finish, without submitting another frame. */
#ifdef __3DS__
BB_MENU_CODE bool pause_ready_visible(void)
{
    for(;;) {
        if(!aptMainLoop() || !gspHasGpuRight())return false;
        if(video_gpu_poll_idle() && !gspIsPresentPending(GSP_SCREEN_BOTTOM))return true;
        input_poll();
        gspWaitForVBlank1();
    }
}
#else
bool pause_ready_visible(void) { return true; }   /* synchronous host presentation */
#endif

/* Draw through the battery drain while dropping input. APT still owns HOME, sleep and Close. */
typedef struct { u64 entered, first_frame; } pause_wait;   /* ticks: the pause began, its card first drawn */
static BB_MENU_CODE bool pause_saving_frame(void *arg)
{
    pause_wait *wait=arg;
    if(!aptMainLoop() || !gspHasGpuRight())return false;
    input_poll();
    if(notice_until!=UINT64_MAX){
        snprintf(pause_notice_buf,sizeof(pause_notice_buf),"%s",saving_postcard);notice_until=UINT64_MAX;
    }
    pause_present();
    if(!wait->first_frame){
        if(!pause_ready_visible())return false;
        wait->first_frame=svcGetSystemTick();
    }
    return true;
}
static unsigned pause_ms(u64 from,u64 to){return (unsigned)((to-from)/(SYSCLOCK_ARM11/1000));}
unsigned bbp_first_folder_pending(void) __attribute__((weak));   /* app/services/bb_first_folder.c */
/* A first Play's folder still being made (bb_first_folder.h): Quit, postcards, Reset, system rows and the game's
 * own files (Settings, Controls, Cheats) wait for it behind the "Saving..." card, then run as always. A Close or
 * lost screens end the card; the writes behind it then wait for the folder under the close watch. */
static BB_MENU_CODE void folder_wait(int row)
{
    if(row!=K_QUIT && row!=K_SETTINGS && row!=K_CONTROLS && row!=K_CHEATS &&
       row!=K_SAVE && row!=K_LOAD && row!=K_RESET && row!=K_SYSTEM)return;
    pause_wait wait={svcGetSystemTick(),svcGetSystemTick()};
    while(bbp_first_folder_pending && bbp_first_folder_pending() && pause_saving_frame(&wait)){}
    if(notice_until==UINT64_MAX)notice_until=0;
}

static BB_MENU_CODE bool pause_open_and_save(bool saving,pause_wait *wait,bool *continue_waiting,u32 *opening_keys)
{
    bool left=false;
    if(!ui_pause_open()){
        left=true;(void)bb_save_pause_flush_finish(NULL,NULL,&left);return false;
    }
    if(!saving) {
        pause_present();
        left=!pause_ready_visible();
        if(!left)wait->first_frame=svcGetSystemTick();
    }
    *continue_waiting=bb_save_pause_flush_finish(saving?pause_saving_frame:NULL,wait,&left);
    u64 written=svcGetSystemTick();
    if(notice_until==UINT64_MAX)notice_until=0;
    if(left){return false;}
    if(!wait->first_frame){
        pause_present();   /* The writer finished between begin and finish. */
        if(!pause_ready_visible()){return false;}
        wait->first_frame=svcGetSystemTick();
    }
    /* Draw with cached rows before the SD probes, then refresh before taking input. */
    if(!undo_checked){undo_delete=bb_save_deleted(false);undo_checked=true;}
    slots_scan();rows_build();
    pause_point=bb_save_pause_outcome();
    log_printf("pause: card open, %d rows, linear free %uK, heap free %uK\n",nitems,(unsigned)(linearSpaceFree()/1024),(unsigned)(bb_heap_available()/1024));
    if(saving) {
        /* The card as ready, once; the poll after it is not taken as a press: a key or touch from the wait's last instant
         * was aimed at the "Saving..." card (with or without page turns). Nothing held through the wait acts either. */
        if(!aptMainLoop() || !gspHasGpuRight()){return false;}
        pause_present();
        if(!pause_ready_visible()){return false;}
        input_poll();
        *opening_keys=input_keys_held() & (KEY_X|KEY_TOUCH|KEY_A|KEY_B);
    }
    log_printf("pause: from its start: card visible %u ms, battery write done %u ms, card takes input %u ms\n",
        pause_ms(wait->entered,wait->first_frame),pause_ms(wait->entered,written),pause_ms(wait->entered,svcGetSystemTick()));
    return true;
}

static BB_MENU_CODE bool undo_saved_card(void)
{
 if(!bb_save_undo_card(undo_card.file_plus_one-1,undo_card.crc,undo_card.saved))return false;
 undo_card.file_plus_one=0;
 undo_ready=false;
 return true;
}
static BB_MENU_CODE bool pause_reset_game(void)
{
 if(!save_state(BB_SLOT_UNDO)){message(quick_failed);return false;}
 undo_card.file_plus_one=0;
 undo_delete=false;undo_ready=true;bb_save_pause_over();
 bb_undo_mark();
 if(config.reset)config.reset();
 return true;
}

BB_MENU_CODE bool bb_pause_run(void)
{
    pause_wait wait={.entered=svcGetSystemTick()};
    paused=true;
    notice_until=0;
    u32 opening_keys=input_keys_held() & (KEY_X|KEY_TOUCH|KEY_A|KEY_B), pending_keys=0;

    config.pause(true);
    /* Capture this moment before opening the card. The first frame passes
     * the snapshot to the writer. The previous point stays valid until commit.
     * A battery write still under way (seconds on a slow SD card) is waited for behind the open card instead. */
    bool saving=bb_save_pause_flush_begin();
    bool continue_waiting=false;
    pause_point=BB_PAUSE_POINT_NONE;
    bool quit=false,remote_exit=false,leaving=false;
    slots_now.saved_card=-1;
    bb_pause_scene_set(menu_title,config.system->picture_box,config.draw_game?game_in_glass:NULL);
    bb_pause_rows_open();
    if(!pause_open_and_save(saving,&wait,&continue_waiting,&opening_keys)){quit=true;goto done;}
    bool first_frame=ui_page_turns();
    while(true) {
        if(!aptMainLoop()) {quit=true;break;}
        if(dev_tick(true))remote_exit=true;
        input_poll();
        // Latch every edge while the card opens, including X/A/B/touch. Only the
        // initiating hold is suppressed; dispatch touch now while its position is current.
        opening_keys &= input_keys_held();
        pending_keys |= input_keys_down() & ~opening_keys;
        if(first_frame) {pending_keys&=~KEY_TOUCH;goto draw;}   /* paint the card before its first dispatch */
        bool remote_resume=dev_ui_pending()==DEV_UI_RESUME;
        if(remote_resume)dev_ui_take();
        bool rail_direct=false;
#ifdef __3DS__
        u32 k=pause_r15_touch(pending_keys,&rail_direct);
#else
        u32 k=ui_bar_input(pause_bar,PAUSE_BAR,pending_keys);
#endif
        if(remote_resume)k|=KEY_B;
        k=ui_swap_pause_keys(k);
        if(remote_exit && !quit) {k|=UI_SWAP_REMOTE;quit=true;}
        pending_keys=0;
        int row=menu_row;
        if(!bb_pause_closing(&row,&k) && !rail_direct) {
            if((k&KEY_Y) && !(k&UI_SWAP_REMOTE)) {   /* the Load tab and physical Y */
                for(int i=0;i<nitems;i++)if(items[i].kind==K_LOAD){row=i;k=KEY_A;break;}
            } else k=ui_card_input(&menu_list,pause_count(),&row,k);
            if(row!=(int)menu_row && items[row].kind==K_QUIT)k&=~KEY_A;   /* select Quit before activating it */
        }
        menu_row=row;
        u32 swaps=KEY_B|UI_SWAP_REMOTE;   /* back to the game, or out of it; every other row opens a menu at once */
        pause_item selected=items[menu_row];
        /* Undo loads before the card fades (below): the load can wait on the SD card behind the pause's Continue write, and a
         * faded card would leave both screens dark for that long (White preview 5). */
        if(selected.kind==K_RESUME || selected.kind==K_QUIT || (selected.kind==K_UNDO && undo_delete))swaps|=KEY_A;
        k=bb_pause_swap_keys(menu_row,k,swaps);
        if(k&UI_SWAP_REMOTE){leaving=quit;goto done;}
        if(k&KEY_B) break;
        if(k&KEY_X) {folder_wait(K_SAVE);int r=save_now();if(r==2){quit=true;goto done;}if(r==1)goto done;}
        pause_item it=items[menu_row];
        if(it.kind==K_SYSTEM && (k&(KEY_LEFT|KEY_RIGHT))) {
            const bb_pause_row *extra=system_row(menu_row);
            if(extra->arrows && extra->activate) {
                folder_wait(K_SYSTEM);
                if(extra->activate(k&KEY_LEFT?-1:1)) {sfx_play(SFX_VALUE);pending_keys|=KEY_B;continue;}
            }
        }
        if(k&KEY_A) {
            folder_wait(it.kind);
            switch(it.kind) {
            case K_RESUME: goto done;
            case K_UNDO:
                if(undo_delete){
                    pause_notice_buf[0]=0;
                    if(bb_save_deleted(true)){undo_delete=bb_save_deleted(false);rows_build();slots_scan();}
                    else if(pause_notice_buf[0]){ui_confirm_ok(UI_PC_RESTORE_TITLE,UI_PC_CHECK_SD,true);pause_notice_buf[0]=0;}
                    break;
                }
                if(undo_ready && undo_card.file_plus_one) {
                    if(undo_saved_card()){pending_keys|=KEY_B;continue;}
                    else ui_confirm_ok(UI_PC_RESTORE_TITLE,UI_PC_CHECK_SD,true);
                    break;
                }
                if(undo_ready && load_state(11)) {undo_ready=false;pending_keys|=KEY_B;continue;} else if(!undo_ready || !bb_save_refusal()) message("Nothing to undo yet."); break;
            case K_SAVE: case K_LOAD: {
                int result=slots_run(it.kind==K_SAVE);
                if(result==SLOTS_QUIT){quit=true;goto done;}
                if(result>=0)goto done;
                if(result==SLOTS_BACK)slots_scan();
                break;
            }
            case K_SETTINGS: if(settings_run()){quit=true;goto done;} break;
            case K_RESET: if(bb_pause_confirm(UI_RESTART_GAME_ASK,"Start again from the beginning? Undo in the menu can restore this moment.",UI_RESTART)) {
                if(!pause_reset_game())break;
                message(UI_GAME_RESET_DONE);goto done;
            } break;
            case K_QUIT: ui_swap_cover();quit=leaving=true;goto done;   // the pause's Continue point is the last one (no second)
            case K_CONTROLS: if(bb_controls_ui(&bb_active_controls,true)){quit=true;goto done;} break;
            case K_CHEATS: if(bb_cheats_ui(config.system->cheats,true)){quit=true;goto done;} break;
            case K_SYSTEM: {
                const bb_pause_row *extra=system_row(menu_row);
                if(extra->activate && extra->activate(1)) {pending_keys|=KEY_B;continue;}
                sfx_cancel();   // a row that cannot act now: the press did nothing
                break;
            }
            }
        }
    draw:
        if(!gspHasGpuRight()){quit=true;goto done;}
        if(pause_point==BB_PAUSE_POINT_PENDING && !continue_waiting)pause_point=bb_save_pause_outcome();
        pause_present();
        if(continue_waiting){continue_waiting=false;log_printf("pause: first frame up, Continue point to the SD card\n");bb_save_pause_put();}
        first_frame=false;
        if(sw_framelog)log_printf("frame: pause t=%ums row=%u hl=%.3f lift=%.3f rows=%d\n",(unsigned)(svcGetSystemTick()/(SYSCLOCK_ARM11/1000)),
            menu_row,menu_list.hl,menu_row<FLIST_MAX?menu_list.lift[menu_row]:0.0f,nitems);   /* dev: what each presented card showed */
    }
done:
    ui_page_navigate(PAGE_GAME_RESUME);
    if(continue_waiting)bb_save_pause_put();   /* left before the first frame */
    bb_pause_scene_set(NULL,NULL,NULL);
    log_printf("pause: card closed, linear free %uK, heap free %uK\n",(unsigned)(linearSpaceFree()/1024),(unsigned)(bb_heap_available()/1024));
    if(quit) {
        // the game's own picture for the room's TV and its Continue card (bb_pause_last_picture): the top screen
        // holds the dimmed pause scene now (deep UI test Old F1: a black TV after quitting a GBA game)
        if(leaving){quit_picture_take();bb_pause_quit_mark();}
        ui_pause_close();
    }
    else if(ui_pause_close()) {
        config.pause(false);bb_save_pause_over();   // the game runs again: its end makes a new Continue point
        // the held game picture goes up now: the dim lifts from this frame, not after the next one has been emulated
        if(config.draw_game){ui_begin();video_present_vsync(false,config.draw_game,ui_game_blank,NULL);}
    } else quit=true;
    ui_pause_motion(1);

    paused=false;menu_row=0;   // the card opens on Resume next time
    return quit;
}

#ifndef BB_HOME_IMAGE_BUILD
static bool quit_chosen BB_LATE_BSS;   /* the player chose Quit on this game's pause card */
bool bb_pause_quit_chosen(void){return quit_chosen;}
void bb_pause_quit_mark(void){quit_chosen=true;}
void bb_pause_quit_clear(void){quit_chosen=false;}

void bb_pause_begin(const bb_pause_config *c)
{
 quit_picture_drop();
 undo_card.file_plus_one=0;
 config=*c;menu_row=state_slot=0;paused=undo_ready=false;undo_delete=undo_checked=false;menu_list.init=false;notice_until=0;
}
void bb_pause_notice(const char *s){snprintf(notice,sizeof(notice),"%s",s);notice_until=svcGetSystemTick()+3ULL*SYSCLOCK_ARM11;}
#endif
/* Present the game and a single notice before any synchronous Quick I/O.
 * The video backend draws its own game when show_game is set. */
static BB_MENU_CODE void quick_notice(void *text){ui_game_notice(text,false);}
static BB_MENU_CODE void quick_cart_notice(void *text){game_in_glass(NULL);quick_notice(text);}
BB_MENU_CODE void bb_quick_wait(bool save,bool show_game)
{
 static const char loading[] BB_MENU_CONST="Loading...";
 ui_begin();
 video_present_vsync(show_game,show_game?quick_notice:quick_cart_notice,NULL,(void *)(save?saving_postcard:loading));
}
bool bb_pause_quick(bool save)
{
 bb_quick_wait(save,false);
 if(!save && !bb_save_exists(BB_SLOT_QUICK)){bb_save_notice(quick_missing);return false;}
 config.pause(true);
 bool ok;
 if(save)ok=save_state(BB_SLOT_QUICK);
 else {
  undo_card.file_plus_one=0;
  undo_ready=save_state(BB_SLOT_UNDO);
  if(undo_ready)bb_undo_mark();
  ok=undo_ready && load_state(BB_SLOT_QUICK);
  if(ok){undo_checked=true;undo_delete=false;}
 }
 if(config.rebase)config.rebase();
 config.pause(false);
 if(ok)bb_save_notice(save?quick_saved:quick_loaded);
 else if(save || !bb_save_refusal()) bb_save_notice(quick_failed);   /* a refusal said why already */
 return ok;
}
#ifndef BB_HOME_IMAGE_BUILD
bool bb_pause_active(void){return paused;}
void bb_pause_reset(void){bb_save_pause_over();if(config.reset)config.reset();}
bool bb_pause_suspend(bool make_continue)
{config.pause(true);return bb_save_checkpoint(make_continue);}
void bb_pause_restore(void)
{if(config.rebase)config.rebase();if(!paused)config.pause(false);}
#endif
#ifdef __3DS__
/* Name the existing callback for comparison without changing presenter order. */
__asm__(".global bb_pause_shared_game\n.set bb_pause_shared_game, game_in_glass");
BB_MENU_TAIL u32 bb_pause_card_input(const ui_button_t *bar, int nbar, u32 keys)
{
    (void)bar;
    (void)nbar;
    return keys;   /* The Pause rail and list are dispatched together after the closing guard. */
}
#endif
#include "components/bb_pause.inc"
