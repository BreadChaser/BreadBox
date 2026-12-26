// The Room game card: which letters its tabs show, where each tab is, what a touch in the tab column opens,
// and the selected game's two facts. components/shelf_card.inc draws them and the row's bars
// from the same geometry. Only letters that have games get a tab, so every tab goes somewhere.
#include <math.h>
#include <string.h>
#include <time.h>
#include "playlog.h"
#include <citro2d.h>
#include "shelf.h"
#include "collection_search.h"
#include "ui.h"
#include "libui.h"
#include "ui_style.h"
#include "ui_format.h"
#include "ui_card_internal.h"
#include "library_model.h"
#include "cold_code.h"
#include "theme.h"
#include "r15_screens.h"
#include "shelf_card_selection.h"
#include "bb_forwarder_ui.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_progress_owner.h"
#include "bb_slot_store.h"
#endif
#include "covers.h"
#include "uisound.h"
#include "ui_marquee.h"
#include "ui_pause.h"

PSX3D_COLD bool shelf_card_letters_on(const shelf_view *v)
{
 bool out=v->pto==1 || v->pull>UI_LOOK_OUT_THRESHOLD;
 return v->level==SHELF_ONE && !out && v->sort==SHELF_SORT_AZ && v->rows[v->row].n>0;
}

static PSX3D_COLD void letters_of(const shelf_view *v, shelf_card_letters_t *l)
{
 const shelf_row *row=&v->rows[v->row];
 int first[BB_LETTERS],current=bb_library_letter(row->box[v->sel[v->row]].title);
 bb_library_letters(row,first);
 l->n=l->cur=0;
 for(int i=0;i<BB_LETTERS;i++) {
  if(first[i]<0)continue;
  if(i==current)l->cur=l->n;
  l->letter[l->n]=i;l->game[l->n++]=first[i];
 }
 l->shown=l->n<UI_LETTERS_SHOWN?l->n:UI_LETTERS_SHOWN;
 int from=l->cur-l->shown/2;
 l->from=from<0?0:from>l->n-l->shown?l->n-l->shown:from;
}

static PSX3D_COLD void letter_name(int letter, char name[2])
{
 name[0]=letter==BB_LETTER_OTHER?'#':(char)('A'+letter-1);
 name[1]=0;
}

// The i-th tab as drawn (card coordinates): the current letter's tab starts UI_ROOM_TAB_RAISE further left.
static PSX3D_COLD void letter_cell(int i, bool current, float *x, float *y, float *w, float *h)
{
 *x=current?UI_ROOM_TAB_LEFT:UI_ROOM_TAB_X;*y=UI_ROOM_TAB_Y+i*UI_ROOM_TAB_H+UI_ROOM_TAB_GAP;   // the cut above it is not the tab
 *w=UI_CARD_X+UI_CARD_W-*x;*h=UI_ROOM_TAB_H-UI_ROOM_TAB_GAP;
}

// "Played 12 h 30 min" and "Last played Nov 18" (a year when not this one), or "Not played yet": lines written.
// Play time shows whenever there is some, with or without a day; a day from before the 3DS (a console whose
// clock was never set) is not written.
PSX3D_COLD int shelf_card_facts(const shelf_box *b, time_t now, char lines[2][UI_ROOM_FACTS_MAX])
{
 const bool day=b->last>=UI_CLOCK_EARLIEST;
 lines[0][0]=lines[1][0]=0;
 if(!b->seconds && !day){snprintf(lines[0],UI_ROOM_FACTS_MAX,"Not played yet");return 1;}
 int n=0;
 char t[32];
 if(b->seconds || b->last){ui_format_time(t,sizeof(t),b->seconds);snprintf(lines[n++],UI_ROOM_FACTS_MAX,"Played %s",t);}
 if(day){ui_format_day(t,sizeof(t),(time_t)b->last,now>=UI_CLOCK_EARLIEST?now:0);snprintf(lines[n++],UI_ROOM_FACTS_MAX,"Last played %s",t);}
 return n;
}

// The facts as the card shows them: formatted again only when the play time, the day or today changes (not per
// frame; the Old formats nothing while the selection rests).
PSX3D_COLD int shelf_card_facts_shown(const shelf_box *b, time_t now, const char **one, const char **two)
{
 static struct { long long seconds, last, today; int n; bool set; char lines[2][UI_ROOM_FACTS_MAX]; } c;
 const long long today=(long long)PLAYLOG_DAY(now);
 if(!c.set || c.seconds!=(long long)b->seconds || c.last!=(long long)b->last || c.today!=today) {
  c.n=shelf_card_facts(b,now,c.lines);
  c.seconds=(long long)b->seconds;c.last=(long long)b->last;c.today=today;c.set=true;
 }
 *one=c.lines[0];*two=c.lines[1];
 return c.n;
}

// The selected game's title line: one line, its own size down to the title floor, and scrolling sideways inside
// its box when even that does not fit (ui_marquee.h). Measured when the game or its title changes, never per frame.
static ui_marquee_t title_line;
PSX3D_COLD const ui_marquee_t *shelf_card_title(const shelf_view *v)
{
 const shelf_row *row=&v->rows[v->row];
 const shelf_box *b=v->level==SHELF_ONE && row->n?&row->box[v->sel[v->row]]:NULL;
 char who[UI_MARQUEE_KEY];
 snprintf(who,sizeof(who),"%.16s:%d:%.200s",b && b->system?b->system->id:"",b?b->row:0,b?b->key:"");   /* the row: two discs share a key */
 ui_marquee_set(&title_line,who,libui_font(),b?b->title:"",UI_CARD_TITLE_SIZE,UI_CARD_TITLE_MIN,UI_ROOM_TITLE_W1,v->t);
 return &title_line;
}

#ifdef __3DS__
#include "bb_card_postcards.h"
static bool postcard_press BB_MENU_BSS;
static shelf_card_selection shelf_slots BB_MENU_DATA = {.displayed = 1};
static int shelf_game_card_row BB_MENU_DATA = 0;
// How many rows the card shows: the shortcut row only where the shortcut screen is built in.
static BB_MENU_CODE int shelf_card_rows(void) { return bb_forwarder_ui_open ? R15_GC_ROWS_MAX : R15_GC_ROWS_SHOWN; }

#if R15_SAVE_SLOTS
/* The slot a launch from this card plays: the chosen pill, else 0 for the Active slot. */
BB_MENU_CODE unsigned shelf_card_slot(void) { return shelf_card_launch_slot(&shelf_slots); }
/* The card's pills: the slots the game's Slots.ini holds and the Active slot, where they start (until the player
 * picks one), read once per game (bb_save_slots_active; 0 while not known: no pill lit). */
static BB_MENU_CODE void shelf_card_slots(const shelf_box *b, bool occ[R15_SLOT_PILL_COUNT])
{
 bb_catalog_item item;
 const char *path = (b && bb_library_resolve(b, &item) >= 0) ? item.path : NULL;
 int active = bb_save_slots_active(b ? b->system : NULL, path, path ? item.key : NULL, occ);   /* 0: not known (yet): no slot lit */
 shelf_card_answer(&shelf_slots, active);
}
#endif

// The Collection wall's rail: Open, Sort, Rescan and Back (the rail builder locks Back to its last slot).
static const ui_button_t shelf_wall_bar[] = {
 { KEY_A, "Open", UI_ICON_OPEN, false },
 { KEY_X, "Sort", UI_ICON_SORT, false },
 { KEY_Y, "Hold Y", UI_ICON_RESCAN, false },
 { KEY_B, "Back", UI_ICON_BACK, false },
};
#define SHELF_WALL_BUTTONS ((int)(sizeof(shelf_wall_bar) / sizeof(shelf_wall_bar[0])))

// One wall row per shelf: the shelf's name and its game count, dimmed when it holds none.
typedef struct {
 const shelf_view *v;
 char val[R15_LIST_MAX_VISIBLE][24];
} shelf_wall_ctx;

static void shelf_wall_row(int index, void *ud, r15_row_view *out)
{
 shelf_wall_ctx *ctx = (shelf_wall_ctx *)ud;
 if (ctx->v->total >= SEARCH_MIN_GAMES && index-- == 0) {
  *out = (r15_row_view){search_label(), "", false, false, false};
  return;
 }
 const shelf_row *row = &ctx->v->rows[index];
 char *val = ctx->val[index % R15_LIST_MAX_VISIBLE];
 if (row->n > 0) snprintf(val, sizeof(ctx->val[0]), "%d >", row->n);
 else snprintf(val, sizeof(ctx->val[0]), "Empty");
 out->label = row->name;
 out->value = val;
 out->heading = false;
 out->dim = row->n == 0;
 out->accent_value = false;
}

// One open shelf's list row per game: its title, a star for its favourite in the accent ink.
static void shelf_one_row(int index, void *ud, r15_row_view *out)
{
 const shelf_row *row = (const shelf_row *)ud;
 const shelf_box *b = &row->box[index];
 out->label = b->title;
 out->value = b->fav ? "*" : "";
 out->heading = false;
 out->dim = false;
 out->accent_value = b->fav;
}
#endif

#include "components/shelf_card.inc"

// A touch (card coordinates) on a tab as drawn: that tab's letter's first game. Anywhere else in the tab column, from
// a raised tab's edge rightwards and from the first tab's top down to the action bar, off the sheet's edge too (a
// cut between tabs, under the last one, beyond the paper): LETTER_STRIP_EMPTY, so it never opens the game.
// Elsewhere: -1.
PSX3D_COLD int shelf_card_letter_hit(const shelf_view *v, float x, float y)
{
 if(!shelf_card_letters_on(v) || x<UI_ROOM_TAB_LEFT || y<UI_ROOM_TAB_Y)return -1;
 shelf_card_letters_t l;
 letters_of(v,&l);
 for(int i=0;i<l.shown;i++) {
  float cx,cy,w,h;
  letter_cell(i,l.from+i==l.cur,&cx,&cy,&w,&h);
  if(x>=cx && x<cx+w && y>=cy && y<cy+h)return l.game[l.from+i];
 }
 return LETTER_STRIP_EMPTY;
}

// The game card's rows (R15_GC_ROW_*): 1 moved, 3 Save slots, 4 Import save, 5 A kept for the lift,
// 6 Home Menu shortcut, 7 Play from postcard. rows: how many the card shows (the shortcut row only where its screen exists).
// L and R pass through to the box on every row.
BB_MENU_CODE int shelf_game_card_step(int *row, u32 *kp, u32 *heldp, bool ready_for_a, int rows)
{
 u32 k = *kp, held = *heldp;
 const u32 up = KEY_DUP | KEY_CPAD_UP, down = KEY_DDOWN | KEY_CPAD_DOWN;
 const u32 vert = up | down;
 if (*row < 0 || *row >= rows) *row = 0;
 if (k & vert) {
  if (k & up) *row = (*row + rows - 1) % rows;
  else *row = (*row + 1) % rows;
  *kp = (k & ~vert) & ~KEY_A;
  *heldp = held & ~vert;
  return 1;
 }
 *heldp = held & ~vert;
 if ((k & KEY_A) && *row == R15_GC_ROW_POSTCARD) {
  *kp = k & ~KEY_A;
  return ready_for_a ? 7 : 5;
 }
 if ((k & KEY_A) && (*row == R15_GC_ROW_SLOTS || *row == R15_GC_ROW_IMPORT)) {
  *kp = k & ~KEY_A;
  return ready_for_a ? ((*row == R15_GC_ROW_IMPORT) ? 4 : 3) : 5;
 }
 if ((k & KEY_A) && *row == R15_GC_ROW_SHORTCUT && rows > R15_GC_ROW_SHORTCUT) {
  *kp = k & ~KEY_A;
  return ready_for_a ? 6 : 5;
 }
 return 0;
}

#ifdef __3DS__
// The Home Menu shortcut screen for the card's game: a progress card at once, then the screen; Back comes here.
typedef struct { const shelf_box *b; void (*draw_top)(void *); } shortcut_call;
static BB_MENU_CODE void shortcut_open(void *ud)
{
 const shortcut_call *c = ud;
 bb_catalog_item item;
 const char *path = bb_library_resolve(c->b, &item) >= 0 ? item.path : "";   // an entry gone says so in the opener
 bb_forwarder_ui_open(c->b->system, path, c->b->key, c->b->title, c->draw_top, NULL);
}
static BB_MENU_CODE void shelf_card_open_shortcut(const shelf_box *b, void (*draw_top)(void *))
{
 if (!b || !b->system || !bb_forwarder_ui_open) return;
 shortcut_call c = { b, draw_top };
 shelf_borrow_rows(shortcut_open, &c);
}

static BB_MENU_CODE void shelf_card_open_slots(const shelf_box *b, bool start_on_import, void (*draw_top)(void *))
{
#if !R15_SAVE_SLOTS
 (void)b; (void)start_on_import; (void)draw_top;   /* no Save slots or Import row without folders */
#else
 bb_card_postcards_drain("Save slots", draw_top);
 if (!b || !b->system) return;
 bb_catalog_item item;
 const char *path = bb_library_resolve(b, &item) >= 0 ? item.path : "";
 /* A picked pill sets the initial slot. Otherwise the screen reads the game's Active slot. */
 shelf_card_slots_result(&shelf_slots, bb_save_slots_open(b->system, path, b->key, b->title,
                                                        shelf_card_slot(), start_on_import, draw_top));
#endif
}
#endif

BB_MENU_CODE int shelf_r15_card_keys(shelf_view *v, u32 *kp, u32 *heldp, void (*draw_top)(void *))
{
#ifdef __3DS__
 if (!v || !kp || !heldp) return 0;
 const bool card_out = v->level == SHELF_ONE && v->pto == 1 && v->pull > UI_LOOK_OUT_THRESHOLD;
 if (!card_out) {
  shelf_game_card_row = 0;
  postcard_press=false;
  bb_card_postcards_leave();
#if R15_SAVE_SLOTS
  shelf_slots.chosen = false;
#endif
  return 0;
 }
 const shelf_row *row = &v->rows[v->row];
 const shelf_box *b = row->n ? &row->box[v->sel[v->row]] : NULL;
 int act = shelf_game_card_step(&shelf_game_card_row, kp, heldp, v->pull > 0.98f, shelf_card_rows());
 if (act == 1) { sfx_play(SFX_MOVE); *kp = ui_moved(*kp); }
 else if (act == 3 || act == 4) {
  shelf_card_open_slots(b, act == 4, draw_top);
  return 2;
 }
 else if (act == 6) {
  shelf_card_open_shortcut(b, draw_top);
  return 2;
 }
 if(v->pull>.98f) {
  if(shelf_game_card_row!=R15_GC_ROW_POSTCARD || (*kp&KEY_B))postcard_press=false;
  else if(act==7)postcard_press=true;
  int postcard=bb_card_postcards_step(b,shelf_card_launch_slot(&shelf_slots),&postcard_press);
  if(postcard)return postcard;
 }
 return (act == 1 || act == 5 || shelf_game_card_row > R15_GC_ROW_POSTCARD) ? 1 : 0;
#else
 (void)v; (void)kp; (void)heldp; (void)draw_top;
 return 0;
#endif
}

BB_MENU_CODE u32 shelf_r15_touch(shelf_view *v, u32 k, void (*draw_top)(void *))
{
#ifdef __3DS__
 if (!v || !(k & KEY_TOUCH)) return k;
 touchPosition tp;
 hidTouchRead(&tp);
 const bool card_out = v->level == SHELF_ONE && (v->pto == 1 || v->pull > UI_LOOK_OUT_THRESHOLD);
 if (card_out) {
  const shelf_row *row = &v->rows[v->row];
  const shelf_box *b = row->n ? &row->box[v->sel[v->row]] : NULL;
  int pill = -1, rhit = -1;
  u32 rk = r15_game_card_touch_dispatch(b && b->fav, (float)tp.px, (float)tp.py, &pill, &rhit);
#if R15_SAVE_SLOTS
  if (pill > 0) { shelf_card_slots_result(&shelf_slots, (bb_slot_ui_result)pill); sfx_play(SFX_TAB); return k & ~KEY_TOUCH; }
#endif
  if (rk) {
   if (rk & KEY_A) shelf_game_card_row = 0;
   return (k & ~KEY_TOUCH) | rk;
  }
  if (rhit >= 0 && rhit < shelf_card_rows()) {
   shelf_game_card_row = rhit;
   if (rhit == R15_GC_ROW_SHORTCUT) {
    shelf_card_open_shortcut(b, draw_top);
    return k & ~KEY_TOUCH;
   }
   if (rhit == R15_GC_ROW_SLOTS || rhit == R15_GC_ROW_IMPORT) {
    shelf_card_open_slots(b, rhit == R15_GC_ROW_IMPORT, draw_top);
    return k & ~KEY_TOUCH;
   }
   return (k & ~KEY_TOUCH) | KEY_A;
  }
  return k & ~KEY_TOUCH;
 }
 if (v->level == SHELF_ALL) {
  // The wall: the rail's buttons and the shelves' rows. A held finger never lands here - only the
  // tap edge does - so focusing a row on touch happens once, and a held touch counts for Rescan only.
  bool fresh = v->notice && v->notice[0] && v->t - v->notice_t < UI_LOOK_NOTICE_TIME;
  int before = search_wall_index(v), index = before;
  u32 rk = r15_bar_card_touch(shelf_wall_bar, SHELF_WALL_BUTTONS, fresh,
                              v->nrows + (v->total >= SEARCH_MIN_GAMES), &index, k);
  search_wall_focus(v, index);
  if (index != before) sfx_play(SFX_MOVE);
  return rk;
 }
 const shelf_row *row = &v->rows[v->row];
 const shelf_box *b = row->n ? &row->box[v->sel[v->row]] : NULL;
 uint32_t mask = 0;
 int active_letter = -1;
 bool has_az = shelf_card_letters_on(v);
 if (has_az && row->n > 0) {
  int first[BB_LETTERS];
  bb_library_letters(row, first);
  for (int i = 0; i < BB_LETTERS && i < R15_AZ_COUNT; i++) {
   if (first[i] >= 0) mask |= ((uint32_t)1 << i);
  }
  active_letter = b ? bb_library_letter(b->title) : -1;
 }
 int az = -1, rhit = -1; bool chit = false;
 u32 rk = r15_shelf_touch_dispatch(row->n > 0, b && b->fav, true, has_az, active_letter, mask,
                                   row->n, row->n > 0 ? v->sel[v->row] : -1,
                                   (float)tp.px, (float)tp.py, &az, &chit, &rhit);
 if (az >= 0 && row->n > 0) {
  int first[BB_LETTERS];
  bb_library_letters(row, first);
  if (az < BB_LETTERS && first[az] >= 0) {
   v->sel[v->row] = first[az];
   v->last_move = v->t;
   v->arm = true;
   sfx_play(SFX_JUMP);
  }
  return k & ~KEY_TOUCH;
 }
 if (rhit >= 0 && rhit != v->sel[v->row]) {
  v->sel[v->row] = rhit;
  v->last_move = v->t;
  v->arm = true;
  sfx_play(SFX_MOVE);
  return k & ~KEY_TOUCH;
 }
 if (rk) return (k & ~KEY_TOUCH) | rk;
 return k & ~KEY_TOUCH;
#else
 (void)v; (void)draw_top;
 return k;
#endif
}

// A touch held on the wall: only its rail buttons are asked about, with no rows and no selection to
// change - a held finger can never re-focus a row or play a sound while the hold counts toward Rescan.
BB_MENU_CODE bool shelf_r15_rescan_held(const shelf_view *v)
{
#ifdef __3DS__
 if (!v || v->level != SHELF_ALL) return false;
 touchPosition tp;
 hidTouchRead(&tp);
 return (r15_bar_card_touch_rail(shelf_wall_bar, SHELF_WALL_BUTTONS,
                                 (float)tp.px, (float)tp.py) & KEY_Y) != 0;
#else
 (void)v;
 return false;
#endif
}
