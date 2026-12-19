/* Shared ruled notebook cards for Room and the list themes. */
#include "cold_code.h"
#include "ui.h"
#include "ui_card_internal.h"
#include "ui_card_slide.h"
#include "ui_fit.h"
#include "ui_mark.h"
#include "ui_motion.h"
#include "ui_trace_card.h"
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include "look_style.h"
#include "theme.h"
#include "theme_pack.h"
#include "uisound.h"
#include "ui_prose.h"
#include "ui_marquee.h"
#include "doodle.h"

static void card_update_flat(flist_t *f, int sel, int n)
{
	float dt = ui_card_frame_step(f);
	float lift_step = 1 - expf(-UI_MOTION_SETTLE_RATE * dt);
	if (!f->init) {
		f->hl = sel;
		f->init = true;
	}
	int top = (int)(f->scroll_target + 0.5f);
	if (sel < top)
		top = sel;
	if (sel > top + UI_CARD_ROWS - 1)
		top = sel - UI_CARD_ROWS + 1;
	if (top > n - UI_CARD_ROWS)
		top = n - UI_CARD_ROWS;
	if (top < 0)
		top = 0;
	f->scroll_target = top;
	ui_motion_settle(&f->hl, &f->hl_v, sel, UI_MOTION_SETTLE_RATE, dt);
	ui_motion_settle(&f->scroll, &f->scroll_v, top, UI_MOTION_SETTLE_RATE, dt);
	for (int i = 0; i < FLIST_MAX && i < n; i++)
		f->lift[i] += ((i == sel ? 1.0f : 0.0f) - f->lift[i]) * lift_step;
}

/* The notice strip the last frame drew over the sheet's rows (screen rows, card coordinates); none: top > bottom. */
static float notice_top = UI_LOOK_ONE, notice_bottom = UI_LOOK_ZERO;

/* ui_list_input, plus: a fresh press at an end goes to the other end (a held direction stops there, as the plain list's
 * repeat only ever moves within the list). Lives here, not in ui.c, so the text helpers' data stays where it is. */
BB_MENU_CODE u32 ui_list_input_wrap(const flist_t *f, int n, int *sel, u32 keys, bool horizontal)
{
	const int before = *sel;
	const u32 asked = keys & ~KEY_TOUCH;   /* the fresh presses; the plain list adds the repeat */
	u32 up = KEY_UP | KEY_CPAD_UP, down = KEY_DOWN | KEY_CPAD_DOWN;
	if (horizontal) { up |= KEY_LEFT | KEY_CPAD_LEFT; down |= KEY_RIGHT | KEY_CPAD_RIGHT; }
	keys = ui_list_input(f, n, sel, keys, horizontal);
	if (n > UI_LOOK_ZERO && *sel == before) {
		if ((asked & up) && before == UI_LOOK_ZERO) *sel = n - UI_LOOK_ONE;
		else if ((asked & down) && before == n - UI_LOOK_ONE) *sel = UI_LOOK_ZERO;
		if (*sel != before) { sfx_now(SFX_MOVE); keys = ui_moved(keys); }
	}
	return keys;
}

BB_MENU_CODE static u32 card_input_flat(const flist_t *f, int n, int first, int *sel, u32 keys, bool wrap)
{
	u32 touch = keys & KEY_TOUCH;
	const int before = *sel;   /* the row the last drawn frame lit */
	int at = *sel - first;   /* the keys (a held one's repeat too) move among the rows from first on */
	keys = wrap ? ui_list_input_wrap(f, n - first, &at, keys & ~KEY_TOUCH, false) : ui_list_input(f, n - first, &at, keys & ~KEY_TOUCH, false);
	*sel = at + first;
	if (touch && n > 0) {
		touchPosition t;
		ui_card_touch(&t);
		int row = (int)floorf(f->scroll + (t.py - UI_CARD_ROWS_Y) / (float)UI_CARD_ROW);
		float row_top = UI_CARD_ROWS_Y + (row - f->scroll) * UI_CARD_ROW;
		bool hidden = row != before && row_top + UI_CARD_ROW > notice_top && row_top < notice_bottom;
		if (t.px >= UI_CARD_X && t.px < UI_CARD_X + UI_CARD_W && t.py >= UI_CARD_ROWS_Y && t.py < UI_CARD_ROWS_Y + UI_CARD_ROWS * UI_CARD_ROW
		    && row >= 0 && row < n && !hidden) {
			if (row == before && *sel == before)
				keys |= KEY_A;   /* the lit row tapped again, nothing moved this poll */
			else {
				if (row != *sel)
					sfx_now(SFX_MOVE);   /* the tap moves further; a Down that reached this row already sounded */
				keys = ui_moved(keys);   /* a tap on another row, with A: the move only */
			}
			*sel = row;
		} else
			keys |= touch;
	}
	return keys;
}

/* The common notebook renderer and input behavior. ui.c supplies the shared
 * paper, fitting, pause reveal and glyph primitives. */
static float card_reveal_offset(void)
{
 return (1.0f - ui_card_progress()) * UI_MOTION_CARD_TRAVEL;
}

static float room_card_view_scroll(const flist_t *f)
{
 return f->scroll - card_reveal_offset() / UI_CARD_ROW;
}


void ui_card_update_body(flist_t *f, int sel, int n)
{
 if (!theme_is_room()) {
  card_update_flat(f, sel, n);
  return;
 }
 float dt = ui_card_frame_step(f);
 int first, last;
 ui_room_card_visible(f->scroll, n, &first, &last);
 if (sel < first - UI_LOOK_ONE || sel > last + UI_LOOK_ONE) f->init = false;   /* a jump (a wrap, a page): the sheet is there at once */
 ui_room_card_follow(f, sel, n, dt);
 f->init = true;
 f->hl = sel;   /* the lit row is always the selected one */
 float step = 1 - expf(-UI_MOTION_SETTLE_RATE * dt);
 for (int i = 0; i < FLIST_MAX && i < n; i++)
  f->lift[i] += ((i == f->hl ? 1.0f : 0.0f) - f->lift[i]) * step;
}

/* A list replaced under the cursor (a folder's parent, a new page): no motion from the old list's offset.
 * The Room sheet starts at this list's own target for sel, its row in view and lit; the list looks centre it. */
void ui_card_snap(flist_t *f, int sel, int n)
{
 flist_snap(f, sel, n, UI_LIST_ROWS);
 if (!theme_is_room()) return;
 f->scroll = f->scroll_target = f->hl_v = ui_room_card_target(sel, n);   /* the slide is over: no motion from 0 */
 f->scroll_v = UI_MOTION_UI_S;
 f->hl = sel;
}

void ui_card_readonly_scroll(flist_t *f, float top, int rows, bool dragging)
{
 if (theme_is_room()) {
  float dt = ui_card_frame_step(f);
  ui_room_card_slide(f, top, dragging ? UI_MOTION_UI_S : dt);
  f->init = true;
 } else {
  f->scroll_target = top;
  card_update_flat(f, (int)top, rows);
  /* This card has no selected row and therefore no selection lift. */
  if (top < FLIST_MAX) f->lift[(int)top] = 0;
  if (fabsf(f->scroll - top) < 0.002f) { f->scroll = top; f->scroll_v = 0; }
 }
}

/* Undo the exact transform used to draw the paper. Keep floats for touches
 * near the visible edge, where transformed coordinates can be negative. */
static bool room_card_touch(const flist_t *f, float *x, float *y)
{
 touchPosition t;
 hidTouchRead(&t);
 if (t.py >= BAR_TOP) return false;
 *x=t.px; *y=t.py-card_reveal_offset();
 ui_room_card_unturn(x,y);
 *y+=f->scroll*UI_CARD_ROW;
 return *x >= UI_CARD_X && *x < UI_CARD_X + UI_CARD_W;
}

bool ui_card_title_hit(const flist_t *f)
{
 if (theme_is_room()) {
  float x, y;
  return room_card_touch(f, &x, &y) && y >= UI_CARD_Y && y < UI_ROOM_CARD_ROWS_Y;
 }
 touchPosition t;
 ui_card_touch(&t);
 return t.px >= UI_CARD_X && t.px < UI_CARD_X + UI_CARD_W && t.py >= UI_CARD_Y && t.py < UI_CARD_ROWS_Y;
}

/* What the last drawn frame showed of a Room list: which list, the row it lit and whether that row was whole on the
 * screen above the action bar (its real geometry: the slide-in and the card's turn). A acts only on that. */
static struct { const flist_t *list; int n, row; bool whole; } drawn;   /* none yet: no list */
static void room_card_drawn(const flist_t *f, int n, int sel)
{
 drawn.list = f;
 drawn.n = n;
 drawn.row = sel;
 drawn.whole = sel >= UI_LOOK_ZERO && ui_room_card_row_whole(f->scroll, card_reveal_offset(), sel);
}

BB_MENU_CODE void ui_card_mark_drawn(const flist_t *f, int n, int focus)
{
 if (!f || n <= UI_LOOK_ZERO) { drawn.list = NULL; return; }
 if (theme_is_room()) room_card_drawn(f, n, focus);
}

BB_MENU_CODE static u32 room_card_input(const flist_t *f, int n, int first, int *sel, u32 keys, bool horizontal, bool wrap)
{
 if (*sel < 0 || *sel >= n) *sel = 0;
 const u32 touch = keys & KEY_TOUCH;
 const int before = *sel;
 const u32 asked = keys & ~KEY_TOUCH;   /* the fresh presses: a held direction's repeat stops at the ends */
 keys = ui_list_input(f, -1, sel, asked, horizontal);
 u32 up = KEY_UP | KEY_CPAD_UP, down = KEY_DOWN | KEY_CPAD_DOWN;
 if (horizontal) { up |= KEY_LEFT | KEY_CPAD_LEFT; down |= KEY_RIGHT | KEY_CPAD_RIGHT; }
 const int last = n - 1;
 if (keys & up) { if (*sel > first) --*sel; else if (wrap && (asked & up)) *sel = last; }
 if (keys & down) { if (*sel < last) ++*sel; else if (wrap && (asked & down)) *sel = 0; }
 /* A and (in a list of values) Left / Right act on the row the last drawn frame lit and showed whole: a press that
  * comes with a move is the move only, and nothing acts on a row the player has not seen lit. X is not a row's
  * (the pause card's quick save works from any row) and is never held back. */
 u32 acts = KEY_A;
 if (!horizontal) acts |= KEY_LEFT | KEY_RIGHT | KEY_CPAD_LEFT | KEY_CPAD_RIGHT;
 /* that list as it is now: one (re)opened since (its state reset, so not yet drawn) or with other contents has no
  * drawn row yet, even at the same address */
 const bool shown = f->init && drawn.list == f && drawn.n == n && drawn.row == before && drawn.whole && before < n;
 if (*sel != before || !shown) keys &= ~acts;
 if (touch) {
  float x, y;
  if (room_card_touch(f, &x, &y) && y >= UI_ROOM_CARD_ROWS_Y) {
   int row = (int)floorf((y - UI_ROOM_CARD_ROWS_Y) / UI_CARD_ROW);
   const float row_top = UI_ROOM_CARD_ROWS_Y + (row - f->scroll) * UI_CARD_ROW;   /* on screen, as the card draws it */
   const bool hidden = notice_top < notice_bottom && row_top + UI_CARD_ROW > notice_top && row_top < notice_bottom;
   /* the lit row is the one selected before this frame's D-pad move: a tap on it is A; a row the notice hides is
    * no target */
   if (row != before && hidden) {}
   else if (row < n) {
    if (row == before) keys |= KEY_A;
    *sel = row;
   } else keys |= touch;
  } else keys |= touch;
 }
 if (*sel != before) { sfx_now(SFX_MOVE); keys = ui_moved(keys); }   /* moved (also by a tap): the move only */
 return keys;
}

static u32 card_input(const flist_t *f, int n, int first, int *sel, u32 keys, bool wrap)
{
 if (!theme_is_room() || n <= 0) return card_input_flat(f, n, first, sel, keys, wrap);
 return room_card_input(f, n, first, sel, keys, false, wrap);
}

u32 ui_card_input_body(const flist_t *f, int n, int *sel, u32 keys)
{
 return card_input(f, n, UI_LOOK_ZERO, sel, keys, true);
}

/* The same, stopping at the first and last rows (lists whose ends stopped before the paper, e.g. Auto-saves). */
u32 ui_card_input_ends(const flist_t *f, int n, int *sel, u32 keys)
{
 return card_input(f, n, UI_LOOK_ZERO, sel, keys, false);
}

/* A tap on one of the rows before `first`, as the card in this look lays its rows out */
static bool card_touch_before(const flist_t *f, int n, int first)
{
 float row;
 if (theme_is_room() && n > UI_LOOK_ZERO) {
  float x, y;
  if (!room_card_touch(f, &x, &y) || y < UI_ROOM_CARD_ROWS_Y) return false;
  row = (y - UI_ROOM_CARD_ROWS_Y) / UI_CARD_ROW;
 } else {
  touchPosition t;
  ui_card_touch(&t);
  if (t.py < UI_CARD_ROWS_Y) return false;
  row = f->scroll + (t.py - UI_CARD_ROWS_Y) / (float)UI_CARD_ROW;
 }
 return row < first;
}
/* ui_card_input_ends for a card whose rows before `first` are read, never chosen (a question's body): Up, pressed or
 * held, stops at `first` and a tap on those rows does nothing (both silent) */
u32 ui_card_input_from(const flist_t *f, int n, int first, int *sel, u32 keys)
{
 if ((keys & KEY_TOUCH) && card_touch_before(f, n, first)) keys &= ~KEY_TOUCH;
 return card_input(f, n, first, sel, keys, false);
}

u32 ui_room_card_browser_input(const flist_t *f, int n, int *sel, u32 keys)
{
 return room_card_input(f, n, UI_LOOK_ZERO, sel, keys, true, false);
}

static void card_clip(bool on)
{
#ifdef __3DS__
 /* The bottom target is rotated. Its X axis is 240 minus screen Y. */
 C2D_Flush();
 C3D_SetScissor(on ? GPU_SCISSOR_NORMAL : GPU_SCISSOR_DISABLE,
    UI_SCREEN_HEIGHT - BAR_TOP, 0, UI_SCREEN_HEIGHT, UI_BOTTOM_SCREEN_WIDTH);
#else
 (void)on;
#endif
}

/* a colour a part of the way (t, 0..1) from a to b, channel by channel */
static BB_MENU_CODE u32 paper_mix(u32 a,u32 b,float t)
{
 u32 out=UI_LOOK_ZERO;
 for(int shift=UI_LOOK_ZERO;shift<UI_COLOR_BITS;shift+=UI_COLOR_CHANNEL_BITS){
  const int from=(a>>shift)&UI_COLOR_CHANNEL_MAX,to=(b>>shift)&UI_COLOR_CHANNEL_MAX;
  out|=(u32)(from+(to-from)*t+UI_LOOK_HALF)<<shift;
 }
 return out;
}
static __attribute__((noinline,section(".bb_menu.text.setup_room_sheet")))
void room_sheet_with_look(C3D_Mtx *saved, const paper_t *paper, float height, float scroll, float reveal,
                          const char *title, const char *scope, const theme_t *look)
{
 const float x=UI_CARD_X, y=UI_CARD_Y, w=UI_CARD_W, rule=UI_ROOM_CARD_RULE_Y;
 const float offset=scroll*UI_CARD_ROW;
 C2D_DrawRectSolid(0,0,UI_Z_BACKDROP,UI_BOTTOM_SCREEN_WIDTH,UI_SCREEN_HEIGHT,look->surface);
 card_clip(true);
 C2D_ViewSave(saved);
 C2D_ViewTranslate(0,(1-reveal)*UI_MOTION_CARD_TRAVEL);
 const float cx=x+UI_CARD_HALF_W,cy=y+UI_CARD_HALF_H;
 C2D_ViewTranslate(cx,cy);
 C2D_ViewRotate(look->look==BB_LOOK_ROOM?UI_CARD_TILT:UI_PC_STRAIGHT);
 C2D_ViewTranslate(-cx,-cy);
 C2D_ViewTranslate(0,-offset);
 C2D_DrawRectSolid(x+UI_CARD_SHADOW,y+UI_CARD_SHADOW,UI_CARD_Z_SHADOW,w,height,
                   theme_alpha(look->shadow,(int)(UI_CRT_SHADOW_ALPHA*reveal)));
 /* One paper for every page: the paper darkens toward the card's lower left over the card window (UI_CARD_H), whatever the
    sheet's height or scroll. A tall sheet used to stretch the whole gradient over all its rows, so the same paper looked
    lighter on a long page than on a short one, and darker at the end of a scrolled list than at its top. */
 const float top=fmaxf(offset,UI_LOOK_ZERO),bottom=fminf(height,offset+BAR_TOP-y);
 C2D_DrawRectangle(x,y+top,UI_CARD_Z_PAPER,w,bottom-top,paper->paper,paper->paper,
                   paper_mix(paper->paper,paper->edge,fminf((bottom-top)/UI_CARD_H,UI_LOOK_ONE)),paper->paper);
 const int first=(int)floorf((offset-rule)/UI_CARD_ROW);
 const int last=(int)ceilf((offset+BAR_TOP-rule)/UI_CARD_ROW);
 for(int i=first>1?first:1;i<=last && rule+i*UI_CARD_ROW<y+height;i++)
  C2D_DrawRectSolid(x,rule+i*UI_CARD_ROW,UI_CARD_Z_RULE,w,UI_PAPER_RULE_PX,paper->lines);
 C2D_DrawRectSolid(x,rule,UI_CARD_Z_RULE,w,UI_PAPER_RULE_PX,paper->rule);
 C2D_DrawRectSolid(UI_CARD_MARGIN_X,rule,UI_CARD_Z_RULE,UI_PAPER_RULE_PX,y+height-rule,paper->rule);
 if(title)ui_card_header(ui_text_ex,UI_CARD_TEXT_X,x+w-UI_CARD_RIGHT,rule,title,scope,paper->ink,paper->stamp);
}

static __attribute__((noinline))
void room_sheet_begin(C3D_Mtx *saved,const paper_t *paper,float height,float scroll,float reveal,
                      const char *title,const char *scope)
{
 room_sheet_with_look(saved,paper,height,scroll,reveal,title,scope,theme());
}

static void room_sheet_end(const C3D_Mtx *saved)
{
 C2D_ViewRestore(saved);
 card_clip(false);
}

/* A scrolling line's box on the sheet (ui_marquee.h): only the columns [x0, x1) of the sheet show while it draws;
 * ui_card_clip_sheet puts the whole sheet's clip back. The host renderer can follow the box (ui_card_host_clip). */
void ui_card_host_clip(float x0, float x1, bool on) __attribute__((weak));
void ui_card_clip_columns(float x0, float x1)
{
#ifdef __3DS__
 C2D_Flush();
 /* The bottom target is rotated: its Y axis is 320 minus screen X, so the sheet's columns [x0, x1) are the target's rows
  * [320 - x1, 320 - x0). */
 C3D_SetScissor(GPU_SCISSOR_NORMAL, UI_SCREEN_HEIGHT - BAR_TOP,
    (u32)fmaxf(UI_BOTTOM_SCREEN_WIDTH - fminf(x1, UI_BOTTOM_SCREEN_WIDTH), UI_LOOK_ZERO), UI_SCREEN_HEIGHT,
    (u32)fminf(UI_BOTTOM_SCREEN_WIDTH - fmaxf(x0, UI_LOOK_ZERO), UI_BOTTOM_SCREEN_WIDTH));
#else
 if (ui_card_host_clip) ui_card_host_clip(x0, x1, true);
#endif
}
void ui_card_clip_sheet(void)
{
#ifdef __3DS__
 card_clip(true);
#else
 if (ui_card_host_clip) ui_card_host_clip(UI_LOOK_ZERO, UI_BOTTOM_SCREEN_WIDTH, false);
#endif
}

void ui_room_card_art(const char *title,void (*draw)(void *),void *ud)
{
 paper_t paper;
 C3D_Mtx saved;
 ui_card_paper(&paper);
 room_sheet_begin(&saved,&paper,UI_CARD_H,0,1,title,NULL);
 doodle_layer(UI_CARD_Z_DOODLE);
 draw(ud);
 room_sheet_end(&saved);
}

static int room_card_wrap(const char *text,int first,int count,u32 color)
{
 const float rule=UI_ROOM_CARD_RULE_Y+(first+1)*UI_CARD_ROW,width=UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT-UI_CARD_TEXT_X;
 const ui_prose_t *prose=ui_prose_layout(text,width);
 if (!prose)   /* longer than the cache: wrapped as it is drawn */
  return ui_wrap_lines(text?text:"",width,UI_CARD_TEXT_X,UI_PAPER_TOP(rule,UI_TEXT_FLOOR),UI_CARD_ROW,first,count,color);
 char line[UI_ROOM_PROSE_LINE];
 for (int i = first; i < first + count && i < prose->n; i++) {
  ui_prose_line(prose, i, line, sizeof(line));
  ui_text_ex(NULL, UI_CARD_TEXT_X, UI_PAPER_TOP(rule, UI_TEXT_FLOOR) + (i - first) * UI_CARD_ROW, UI_TEXT_FLOOR, color, 0, line);
 }
 return prose->n;
}

int ui_room_card_text_lines(const char *text)
{
 return room_card_wrap(text,0,0,0);
}

/* A dialog or prose card opening (ui_room_card_text_open): its sheet starts at its page, never sliding from
 * where the last one was left, however soon it opens again. */
static bool prose_opening;
void ui_room_card_text_open(void) { prose_opening = true; }

/* Has the prose sheet arrived at the page it was last asked for? (A on a dialog's last page waits for it.) */
static flist_t prose_sheet;
bool ui_room_card_text_settled(void)
{
 return !theme_is_room() || !prose_sheet.init || fabsf(prose_sheet.scroll - prose_sheet.scroll_target) < UI_MOTION_EPSILON;
}

void ui_room_card_text(const char *title,const char *scope,const char *text,int page)
{
 flist_t *const sheet_p = &prose_sheet;
#define sheet (*sheet_p)
 static const char *last_body;
 const int lines=ui_room_card_text_lines(text);
 const float target=fminf(page*UI_ROOM_CARD_ROWS,ui_room_card_scroll_limit(lines));
 if(text!=last_body || prose_opening)sheet.init=false;
 prose_opening=false;
 last_body=text;
 ui_room_card_slide(&sheet,target,ui_card_frame_step(&sheet));
 sheet.init=true;
 paper_t paper;
 C3D_Mtx saved;
 ui_card_paper(&paper);
 room_sheet_begin(&saved,&paper,ui_room_card_height(lines),sheet.scroll,1,title,scope);
 int first,last;
 ui_room_card_visible(sheet.scroll,lines,&first,&last);
 if(first>0)--first;
 room_card_wrap(text,first,last-first+2,paper.ink);
 room_sheet_end(&saved);
#undef sheet
}

void ui_room_card_message(const char *title,const char *scope,const char *text)
{
 ui_room_card_text(title,scope,text,0);
}

static u32 card_fade(u32 color, float reveal, bool flat)
{
 const unsigned opacity = flat ? UI_ALPHA_OPAQUE : color >> UI_ALPHA_SHIFT;
 return theme_alpha(color, (int)(opacity * reveal));
}

/* A row's name is never cut with "...": the selected row scrolls its whole name inside the row (ui_marquee.h, as the
 * Room card's title does); the other rows show the longest start that fits, ending at the row's edge. A name that
 * fits is drawn as it always was. */
static ui_marquee_t *row_name BB_LATE_BSS;   /* made when the first long name needs to scroll (400 B of heap, not of the zeroed-state pool) */
/* The longest run of whole UTF-8 characters of full, from byte `from`, that is no wider than `limit`: copied to out
 * (UI_CARD_ROW_NAME_BYTES + 1 bytes); returns the byte after it. */
static BB_MENU_CODE size_t row_run(char *out, const char *full, size_t from, float limit)
{
	size_t lo = from, hi = strlen(full);
	if (hi > from + UI_CARD_ROW_NAME_BYTES) hi = from + UI_CARD_ROW_NAME_BYTES;
	while (lo < hi) {
		size_t mid = (lo + hi + UI_LOOK_ONE) / UI_LOOK_TWO;
		while (mid > lo && (full[mid] & UI_TEXT_UTF8_MASK) == UI_TEXT_UTF8_CONT)
			mid--;
		if (mid == lo)
			break;
		memcpy(out, full + from, mid - from);
		out[mid - from] = UI_LOOK_ZERO;
		if (ui_text_width(NULL, UI_CARD_ROW_SIZE, out) <= limit) lo = mid;
		else hi = mid - UI_LOOK_ONE;
	}
	memcpy(out, full + from, lo - from);
	out[lo - from] = UI_LOOK_ZERO;
	return lo;
}
/* The start of a name that does not fit, for a row that is not selected: ends at a word (the selected row shows it whole). */
static BB_MENU_CODE void row_prefix(char *out, const char *full, float room)
{
	size_t lo = row_run(out, full, UI_LOOK_ZERO, room);
	if (full[lo] && full[lo] != ' ') {
		size_t word = lo;
		while (word > UI_LOOK_ZERO && full[word - UI_LOOK_ONE] != ' ') word--;
		if (word > UI_LOOK_ZERO) lo = word - UI_LOOK_ONE;
	}
	memcpy(out, full, lo);
	out[lo] = UI_LOOK_ZERO;
}
/* The end of a name, from a word start, that fits `room`: a row whose start reads the same as the row above shows this. */
static BB_MENU_CODE void row_tail(char *out, const char *full, float room)
{
	for (size_t at = UI_LOOK_ZERO; full[at]; at++) {
		if (at && full[at - UI_LOOK_ONE] != ' ') continue;
		if (ui_text_width(NULL, UI_CARD_ROW_SIZE, full + at) <= room) {
			snprintf(out, UI_CARD_ROW_NAME_BYTES + UI_LOOK_ONE, "%s", full + at);
			return;
		}
	}
	out[UI_LOOK_ZERO] = UI_LOOK_ZERO;
}
static uint32_t row_start_hash BB_LATE_BSS;   // of the last unselected cut row drawn this frame (0: none)
static BB_MENU_CODE uint32_t row_hash(const char *text)
{
	uint32_t h = UI_ROW_HASH_SEED;
	while (*text) h = (h ^ (unsigned char)*text++) * UI_ROW_HASH_PRIME;
	return h | UI_LOOK_ONE;
}
/* The part of a scrolling name that shows: the characters from the scroll offset to the edge, so nothing is drawn
 * past `stop` whatever the scissor does. x: where the first of them is drawn (it may hang a little left of lx). */
static BB_MENU_CODE void row_window(char *out, const char *full, float lx, float offset, float stop, float *x)
{
	char gone[UI_CARD_ROW_NAME_BYTES + UI_LOOK_ONE];
	const size_t from = row_run(gone, full, UI_LOOK_ZERO, offset);
	const float shift = ui_text_width(NULL, UI_CARD_ROW_SIZE, gone);
	*x = lx - (offset - shift);
	row_run(out, full, from, stop - *x);
}
static BB_MENU_CODE void card_row_label(const card_fit_t *fit, bool selected, float right, float line,
	u32 ink, bool flat)
{
	const char *full = fit->full;
	// the left arrow of a value sits just before it: the name stops short of it (scrolling text must never run under it)
	const float stop = fit->value[0] ? fit->vx - fit->vw - UI_CARD_VALUE_GAP - UI_CARD_ARROW * UI_LOOK_TWO * UI_LOOK_TWO : right,
		room = stop - fmaxf(fit->lx, UI_CARD_TEXT_X + UI_CARD_NUDGE);   // the selected row's text drifts right in the list looks
	if (!full || ui_text_width(NULL, UI_CARD_ROW_SIZE, full) <= room) {
		ui_text_ex(NULL, fit->lx, UI_PAPER_TOP(line, fit->lsize), fit->lsize, ink, UI_TEXT_ALIGN_LEFT, fit->label);
		return;
	}
	if (selected && !row_name && (row_name = malloc(sizeof(*row_name))))
		memset(row_name, UI_LOOK_ZERO, sizeof(*row_name));
	if (!selected || !row_name) {   // no memory for the scroll: the name is clipped like the others
		char start[UI_CARD_ROW_NAME_BYTES + UI_LOOK_ONE];
		row_prefix(start, full, room);
		const uint32_t same = row_hash(start);
		if (same == row_start_hash) row_tail(start, full, room);   // two rows that start alike: the second shows its end
		row_start_hash = same;
		ui_text_ex(NULL, fit->lx, UI_PAPER_TOP(line, UI_CARD_ROW_SIZE), UI_CARD_ROW_SIZE, ink, UI_TEXT_ALIGN_LEFT, start);
		return;
	}
	const float now = (float)((double)svcGetSystemTick() / SYSCLOCK_ARM11);
	ui_marquee_set(row_name, "card-row", NULL, full, UI_CARD_ROW_SIZE, UI_CARD_ROW_SIZE, room, now);
	char shown[UI_CARD_ROW_NAME_BYTES + UI_LOOK_ONE];
	float x;
	row_window(shown, full, fit->lx, ui_marquee_offset(row_name, now), stop, &x);
	ui_card_clip_columns(fit->lx - UI_CARD_NUDGE, stop);
	ui_text_ex(NULL, x, UI_PAPER_TOP(line, UI_CARD_ROW_SIZE), UI_CARD_ROW_SIZE, ink, UI_TEXT_ALIGN_LEFT, shown);
	if (flat) card_clip(false);
	else ui_card_clip_sheet();
}

/* This cold renderer stays compact so adding card layout cannot shift the GBA data page. */
__attribute__((optimize("Os")))
void ui_card_draw_body(const flist_t *f, int n, int sel, void (*row)(int, void *, ui_card_row_t *), void *ud, const ui_card_t *card)
{
	const bool calm = ui_card_take_notice_calm();
	row_start_hash = UI_LOOK_ZERO;
	const float pause_progress = ui_card_progress();
	paper_t p;
	ui_card_paper(&p);
	const theme_t *th = theme();
	const bool flat = !theme_is_room();   // the list looks: the same rows, painted as a PSX3D list
	const float cx = UI_CARD_X, cy = UI_CARD_Y, cw = UI_CARD_W, right = cx + cw - UI_CARD_RIGHT;
	const float ch = flat ? UI_CARD_H : ui_room_card_height(n);
	const float rule = flat ? UI_CARD_RULE_Y : UI_ROOM_CARD_RULE_Y, rows_y = rule + 1;
	const int focus = sel;   /* the lit row: the selected one, in every look */
	ui_fit_line notice[UI_CARD_NOTICE_LINES];
	float notice_size = UI_CARD_NOTICE_SIZE;
	const float notice_x = flat ? UI_LOOK_TILE_INSET : UI_CARD_TEXT_X;
	const float notice_w = flat ? UI_BOTTOM_SCREEN_WIDTH - UI_LOOK_TWO * UI_LOOK_TILE_INSET : right - notice_x;
	const int notice_lines = card->notice && card->notice[0] ?
		ui_fit_lines(NULL, card->notice, notice_size, UI_TEXT_FLOOR, notice_w, UI_CARD_NOTICE_LINES, notice, &notice_size) : UI_LOOK_ZERO;
	const float scroll = f->scroll * UI_CARD_ROW;
	const float notice_h = notice_lines * UI_CARD_NOTICE_H;
	const float foot = (flat ? BAR_TOP : cy + UI_CARD_H) - notice_h;
	const bool at_title = notice_lines && focus >= 0 && rows_y + (focus + 1) * UI_CARD_ROW - scroll > foot;
	const float notice_band = at_title ? cy : foot;
	notice_top = notice_lines ? notice_band : UI_LOOK_ONE;
	notice_bottom = notice_lines ? notice_band + notice_h : UI_LOOK_ZERO;
	ui_trace_card(f,n,sel,row,ud,card,flat ? f->scroll : room_card_view_scroll(f),!flat);
	if (!flat) room_card_drawn(f, n, focus);
	C3D_Mtx motion_saved;
	p.paper = card_fade(p.paper, pause_progress, flat);
	p.edge = card_fade(p.edge, pause_progress, flat);
	p.ink = card_fade(p.ink, pause_progress, flat);
	p.soft = card_fade(p.soft, pause_progress, flat);
	p.rule = card_fade(p.rule, pause_progress, flat);
	p.lines = card_fade(p.lines, pause_progress, flat);
	p.stamp = card_fade(p.stamp, pause_progress, flat);
	p.focus_icon = card_fade(p.focus_icon, pause_progress, flat);
	if (flat) {   // no paper: the title over its four-color rule, as every list look's screen
		C2D_DrawRectSolid(0, 0, UI_CARD_Z_SHADOW - 0.01f, UI_BOTTOM_SCREEN_WIDTH, UI_SCREEN_HEIGHT, th->surface);
		C2D_ViewSave(&motion_saved);
		C2D_ViewTranslate(0, card_reveal_offset());
		if (!at_title) ui_card_header(ui_text_ex, UI_HEADER_LEFT, right, UI_HEADER_RULE_Y - UI_LOOK_HEAD_GAP, card->title, card->eyebrow_right, p.ink, th->heading_scope);
		look_rule(UI_HEADER_LEFT, UI_HEADER_RULE_Y, right, UI_LOOK_HEAD_STROKE, UI_LOOK_HEAD_RULE_H);
	} else room_sheet_begin(&motion_saved,&p,ch,f->scroll,pause_progress,at_title?NULL:card->title,card->eyebrow_right);
	// The selection: the highlighter's stroke behind the selected row's text (ui_mark.h), drawn out as it arrives.
	const float row_scroll = flat ? f->scroll : 0;
	const float sy = rows_y + (focus - row_scroll) * UI_CARD_ROW;
	if (focus >= 0 && focus < n && (!flat || (sy > rows_y - UI_CARD_ROW / 2 && sy < rows_y + (UI_CARD_ROWS - 0.5f) * UI_CARD_ROW))) {
		ui_card_row_t r = { 0 };
		row(focus, ud, &r);
		if (!r.heading) {
			float lift = focus < FLIST_MAX ? f->lift[focus] : 1.0f;
			card_fit_t fit;
			ui_card_fit(&r, lift, &fit);
			float x1 = fit.value[0] ? (r.arrows ? right : fit.vx) : fit.lx + ui_text_width(NULL, fit.lsize, fit.label);
			if (flat) look_select(cx, sy, cw, UI_CARD_ROW, UI_CARD_Z_SELECT);
			else ui_mark_row(fit.lx, x1, sy + UI_CARD_ROW - 1, focus, ui_mark_progress_from_lift(lift), pause_progress, UI_CARD_Z_SELECT);
		}
	}
	// Ink writes color only. Finish the whole marker first, including its soft edge.
	if (!flat) C2D_ViewTranslate(UI_LOOK_ZERO, scroll);
	doodle_layer(UI_CARD_Z_DOODLE);
	if (!flat) C2D_ViewTranslate(UI_LOOK_ZERO, -scroll);
	int first = (int)floorf(f->scroll), last = first + UI_CARD_ROWS;
	if (!flat) {
		ui_room_card_visible(room_card_view_scroll(f), n, &first, &last);
		--first;
		++last;   // partial rows move through the scissor at either end
	}
	for (int i = first < 0 ? 0 : first; i < n && i <= last; i++) {
		float ry = rows_y + (i - row_scroll) * UI_CARD_ROW, edge = 1.0f;
		const float visible_y = flat ? ry : ry - scroll;
		if (notice_lines && i != focus && visible_y + UI_CARD_ROW > notice_top && visible_y < notice_bottom)
			continue;
		const float line = ry + UI_CARD_ROW - 1, mark = UI_PAPER_MARK_Y(line);   // the row's text sits on this ruled line
		if (flat && ry < UI_CARD_ROWS_Y)
			edge = 1.0f - (UI_CARD_ROWS_Y - ry) / UI_CARD_ROW;
		if (flat && ry + UI_CARD_ROW > UI_CARD_ROWS_Y + UI_CARD_ROWS * UI_CARD_ROW)
			edge = 1.0f - (ry + UI_CARD_ROW - (UI_CARD_ROWS_Y + UI_CARD_ROWS * UI_CARD_ROW)) / UI_CARD_ROW;
		if (edge <= 0.02f)
			continue;
		ui_card_row_t r = { 0 };
		row(i, ud, &r);
		float lift = i < FLIST_MAX ? f->lift[i] : (i == focus);
		int a = (int)(UI_ALPHA_OPAQUE * (pause_progress * edge * (r.dim && !r.heading ? p.dim_opacity : 1.0f)));
		u32 ink = theme_alpha(r.heading ? p.rule : p.ink, a), soft = theme_alpha(r.icon && lift > 0.5f ? p.focus_icon : p.soft, a);   // headings in the margin's red
		if(r.source!=BB_SOURCE_NONE)ui_source_mark(r.source,UI_CARD_ICON_X,mark,soft,p.paper);
  else ui_card_icon(r.icon, UI_CARD_ICON_X, mark, soft, p.paper);
		card_fit_t fit;
		ui_card_fit(&r, lift, &fit);
		if (fit.value[0]) {
			u32 vc = theme_alpha(ui_card_tone(&p, r.tone), a);
			float vx = fit.vx;
			if (r.arrows) {
				C2D_DrawTriangle(right, mark, vc, right - UI_CARD_ARROW * 2, mark - UI_CARD_ARROW, vc,
					right - UI_CARD_ARROW * 2, mark + UI_CARD_ARROW, vc, 0.65f);
				C2D_DrawTriangle(vx - fit.vw - 4 - UI_CARD_ARROW * 2, mark, vc, vx - fit.vw - 4, mark - UI_CARD_ARROW, vc,
					vx - fit.vw - 4, mark + UI_CARD_ARROW, vc, 0.65f);
			}
			ui_text_ex(NULL, vx, UI_PAPER_TOP(line, fit.vsize), fit.vsize, vc, C2D_AlignRight, fit.value);
		}
		card_row_label(&fit, i == focus, right, line, ink, flat);
	}
	if (flat && n > UI_CARD_ROWS)
		C2D_DrawRectSolid(cx + cw - UI_CARD_SCROLLBAR_W - 1, UI_CARD_ROWS_Y + UI_CARD_ROWS * UI_CARD_ROW * f->scroll / n, UI_CARD_Z_SELECT + 0.01f,
			UI_CARD_SCROLLBAR_W, UI_CARD_ROWS * UI_CARD_ROW * UI_CARD_ROWS / (float)n, theme_alpha(th->scrollbar, (int)(UI_ALPHA_OPAQUE * pause_progress)));
	C2D_ViewRestore(&motion_saved);
	if (notice_lines) {
		C2D_ViewTranslate(0, card_reveal_offset());
		if (flat)
			C2D_DrawRectSolid(UI_LOOK_ZERO, notice_band, UI_CARD_Z_NOTICE_LINE, UI_BOTTOM_SCREEN_WIDTH, notice_h, th->card_top);
		else {
			ui_card_turn(cx + cw / 2, cy + UI_CARD_H / 2);
			ui_card_notice_strip(UI_CARD_X + 1, notice_band, UI_CARD_Z_SELECT + 0.02f, UI_CARD_W - 2,
				notice_h - 1, p.edge, p.lines);
		}
		for (int i = UI_LOOK_ZERO; i < notice_lines; i++) {
			float baseline = notice_band + (i + UI_LOOK_ONE) * UI_CARD_NOTICE_H - UI_CARD_FOOT_MARGIN;
			ui_text_ex(NULL, notice_x, UI_PAPER_TOP(baseline, notice_size), notice_size,
				calm ? p.ink : p.stamp, UI_TEXT_ALIGN_LEFT, notice[i]);
		}
		C2D_ViewRestore(&motion_saved);
	}
	if (!flat) card_clip(false);
}

BB_MENU_CODE void ui_card_paper_chosen(paper_t *p)
{
	const bb_theme_colors *c = theme_paper_chosen();
	if (!c) return;
	p->paper = c->surface; p->edge = c->surface_alt; p->ink = c->ink; p->soft = c->ink_muted;
	p->rule = c->margin_line; p->lines = c->rule_line; p->stamp = c->danger; p->blue = c->accent_4;
	p->green = c->accent_3; p->focus_icon = c->accent; p->dark = c->frame_outer;
}
