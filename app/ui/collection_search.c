#include "collection_search.h"
#include "shelf_input.h"
#include "cold_code.h"
#include "app_log.h"
#include "ui_format.h"
#include "uisound.h"
#include "r15_screens.h"
#include "devtools.h"
#include "app_input.h"
#include "bb_text.h"
#include <stdlib.h>
#include <string.h>

BB_MENU_OBJECT;
static collection_search page;
static shelf_repeat arrows, shoulders;


static struct {
 int sel[sizeof(((shelf_view *)0)->sel) / sizeof(int)];
 int row, hsel, prow, pidx;
 float cur, hcur, hcv;
} wall;

static void remember_wall(const shelf_view *v)
{
 memcpy(wall.sel, v->sel, sizeof(wall.sel));
 wall.row = v->row; wall.hsel = v->hsel; wall.prow = v->prow; wall.pidx = v->pidx;
 wall.cur = v->cur; wall.hcur = v->hcur; wall.hcv = v->hcv;
}

// Return the real shelf choices before the catalog captures them for a rebuild.
void search_restore(shelf_view *v)
{
 if (!page.results && !page.card) return;
collection_search preview = {0};
 search_focus(&preview, v, 0);
 memcpy(v->sel, wall.sel, sizeof(wall.sel));
 v->row = wall.row; v->hsel = wall.hsel; v->prow = wall.prow; v->pidx = wall.pidx;
 v->cur = wall.cur; v->hcur = wall.hcur; v->hcv = wall.hcv;
}

static const char *label, *empty;
const char *search_label(void) { return label ? label : "Search"; }
void search_labels(void)
{
#ifdef __3DS__
 bb_text_open();
 label = bb_text("label.search");
 empty = bb_text("label.search_empty");
#endif
}
void search_close(void)
{
 label = empty = NULL;
#ifdef __3DS__
 bb_text_close();
#endif
 search_reset();
}

bool search_results(void) { return page.results; }
bool search_card(void) { return page.card; }

void search_reset(void)
{
 free(page.hit);
 page = (collection_search){0};
 arrows = shoulders = (shelf_repeat){0};
}

int search_wall_index(const shelf_view *v)
{
 return v->total < SEARCH_MIN_GAMES ? v->hsel : page.wall ? 0 : v->hsel + 1;
}

void search_wall_focus(shelf_view *v, int index)
{
 int offset = v->total >= SEARCH_MIN_GAMES;
 page.wall = index < offset;
 if (!page.wall) v->hsel = index - offset;
}

void search_rebuilt(shelf_view *v)
{
 if (v->total < SEARCH_MIN_GAMES) page.wall = false;
 if (!page.results && !page.card) return;
 remember_wall(v);
 bool card = page.card;
 char old[sizeof(page.key)];
 strcpy(old, page.key);
 if (!search_collect(&page, v, page.query, true)) {
  search_restore(v);
  search_reset();
  return;
 }
 search_focus(&page, v, page.focus);
 page.card = card && !strcmp(old, page.key);
 page.results = !page.card;
}

#if BB_DEV_REMOTE
extern const char *dev_search_text(void) __attribute__((weak));
#endif

static bool keyboard(char *text)
{
#if BB_DEV_REMOTE
 const char *remote = dev_search_text ? dev_search_text() : NULL;
 if (remote) {
  if (!strcmp(remote, "!cancel")) return false;
  snprintf(text, SEARCH_QUERY, "%s", remote);
  return true;
 }
#endif
#ifdef __3DS__
 SwkbdState kb;
 swkbdInit(&kb, SWKBD_TYPE_NORMAL, 2, (SEARCH_QUERY - 1) / 3);
 swkbdSetHintText(&kb, search_label());
 swkbdSetInitialText(&kb, page.query);
 bool ok = swkbdInputText(&kb, text, SEARCH_QUERY) == SWKBD_BUTTON_CONFIRM;
 input_poll();
 return ok;
#else
 (void)text;
 return false;
#endif
}

static void edit(shelf_view *v)
{
 char text[SEARCH_QUERY] = {0};
 bool accepted = keyboard(text);
 if (!aptMainLoop() || !gspHasGpuRight() || !accepted) return;
 // Treat the Japanese keyboard's ideographic space as a word separator.
 for (char *p=text; *p; p++)
  if ((unsigned char)p[0]==0xe3 && (unsigned char)p[1]==0x80 && (unsigned char)p[2]==0x80) { *p=' '; memmove(p+1,p+3,strlen(p+3)+1); }
 char *first = text;
 while (*first == ' ') first++;
 size_t length = strlen(first);
 while (length && first[length - 1] == ' ') length--;
 if (!length) return;
 memmove(text, first, length);
 text[length] = 0;
 if (!page.results) remember_wall(v);
 u64 start = svcGetSystemTick();
 if (!search_collect(&page, v, text, false)) { sfx_cancel(); return; }
 search_focus(&page, v, page.focus);
 log_printf("search: %d of %d in %.2f ms\n", page.count, v->total,
            (svcGetSystemTick() - start) * 1000.0 / SYSCLOCK_ARM11);
}

// Return true when this press belongs to Search. Leave ordinary wall and card controls alone.
bool search_keys(shelf_view *v, u32 *keys, u32 held)
{
 u32 k = *keys;
 if (page.card) {
  if (!(k & KEY_B)) {
   *keys &= ~(KEY_LEFT | KEY_RIGHT | KEY_CPAD_LEFT | KEY_CPAD_RIGHT);
   return false;
  }
  if (shelf_r15_card_keys) {
   shelf_view closed = *v;
   closed.level = SHELF_ALL;
   shelf_r15_card_keys(&closed, &k, &held, NULL);
  }
  page.card = false;
  page.results = true;
  search_focus(&page, v, page.focus);
  sfx_play(SFX_BACK);
  return true;
 }
 if (!page.results) {
  if (v->level != SHELF_ALL || v->total < SEARCH_MIN_GAMES) return false;
  if ((k & (KEY_UP | KEY_LEFT | KEY_CPAD_UP | KEY_CPAD_LEFT)) && (page.wall || !v->hsel)) {
   if (page.wall) return true;
   page.wall = true;
   sfx_play(SFX_MOVE);
   return true;
  }
  if (!page.wall) return false;
  if (k & (KEY_DOWN | KEY_RIGHT | KEY_CPAD_DOWN | KEY_CPAD_RIGHT)) {
   search_wall_focus(v, 1);
   sfx_play(SFX_MOVE);
   return true;
  }
  if (!(k & KEY_A)) return false;
  edit(v);
  return true;
 }
 int delta = shelf_browse_step(&arrows, k, held, v->t);
 unsigned lr = shelf_shoulder_step(&shoulders, k, held, v->t);
 if (lr) delta = lr == KEY_L ? -UI_SHELF_PAGE : UI_SHELF_PAGE;
 if (k & KEY_B) {
  search_restore(v);
  search_reset();
  page.wall = v->total >= SEARCH_MIN_GAMES;
  sfx_play(SFX_BACK);
 } else if (delta) {
  search_focus(&page, v, page.focus + delta);
  sfx_play(lr ? SFX_JUMP : SFX_MOVE);
 } else if (k & KEY_A) {
  if (!page.focus) edit(v);
  else {
   bb_catalog_item item;
   const shelf_box *b = &v->rows[v->row].box[v->sel[v->row]];
   if (strcmp(b->key, page.key) || bb_library_resolve(b, &item) < 0) { sfx_cancel(); return true; }
   page.results = false;
   page.card = true;
   sfx_play(SFX_SELECT);
  }
 }
 return true;
}

#ifdef __3DS__
static bool mark_visible;
static const ui_button_t *buttons(void)
{
 static const ui_button_t open[] = {{KEY_A,"Open",UI_ICON_OPEN,0},{KEY_B,"Back",UI_ICON_BACK,0}};
 static ui_button_t edit[] = {{KEY_A,NULL,UI_ICON_SEARCH,0},{KEY_B,"Back",UI_ICON_BACK,0}};
 edit[0].label = search_label();
 return page.focus ? open : edit;
}

u32 search_touch(shelf_view *v, u32 keys)
{
 int focus = page.focus;
 u32 k = r15_bar_card_touch(buttons(), 2, false, page.count + 1, &focus, keys);
 if (focus != page.focus) {
  search_focus(&page, v, focus);
  sfx_play(SFX_MOVE);
 }
 return k;
}

static void result_row(int index, void *ud, r15_row_view *out)
{
 const shelf_view *v = ud;
 if (!index) {
  static char label[SEARCH_QUERY + 5];
  snprintf(label, sizeof(label), "   %s", page.query);
  *out = (r15_row_view){label, "", false, false, false};
  mark_visible = true;
  return;
 }
 const search_hit *h = &page.hit[index - 1];
 const shelf_box *b = &v->rows[h->row].box[h->at];
 *out = (r15_row_view){b->title, b->system->short_name, false, false, false};
}

bool search_draw(const shelf_view *v)
{
 if (!page.results) return false;
 char count[32];
 ui_format_games(count, sizeof(count), page.count);
 mark_visible = false;
 r15_bar_card_draw_cb(NULL, search_label(), page.count ? count : empty ? empty : "No games", NULL,
                      page.count + 1, page.focus, result_row, (void *)v, buttons(), 2);
 if (mark_visible) search_mark(false);
 return true;
}
#else
u32 search_touch(shelf_view *v, u32 keys) { (void)v; return keys; }
#endif
