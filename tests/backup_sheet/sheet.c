/* Call the real overlay entry with the app's typed import table. Capture the
 * words, rail actions and focus rectangle sent to the bottom-screen presenter. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "backup_overlay.h"
#include "r15_screens.h"
#include "rows.h"

extern unsigned backup_entry(const bb_overlay_imports *, void *);

enum { LEFT = 84, PAPER_GLOW = 19, MAX_FRAMES = 400 };
typedef struct { const char *group; size_t game_bytes; bool ps1; } test_game;
static const test_game games[] = {
 {"ps1-slot-1", 128 * 1024, true}, {"gba-slot-1", 128 * 1024, false},
 {"gb-slot-1", 8 * 1024, false}, {"nes-slot-1", 8 * 1024, false}
};
static const test_game *active_game;
typedef struct { u32 down, held; touchPosition touch; } input_frame;
typedef struct {
 char words[600];
 u32 keys;
 int focus_y;
 uint32_t preview_date;
} frame;
static input_frame script[MAX_FRAMES];
static frame trace[MAX_FRAMES];
static size_t length, tick;
static int points, copies;
static unsigned suspended;
static int exits, turn_back;

int config_rail_side(void) { return -1; }
int config_rail_labels(void) { return 1; }

static bool poll(u32 *down, u32 *held)
{
 assert(tick < length);
 *down = script[tick].down;
 *held = script[tick++].held;
 return true;
}

void hidTouchRead(touchPosition *touch)
{
 assert(tick && tick <= length);
 *touch = script[tick - 1].touch;
}

u32 ui_moved(u32 keys) { return keys; }
static u32 swap(u32 keys, u32 mask) { (void)mask; return keys; }

static u32 rail_touch(const ui_button_t *bar, int count, int x, int y)
{
 r15_bar_button buttons[R15_BAR_MAX_BUTTONS];
 assert(count <= R15_BAR_MAX_BUTTONS);
 for (int i = 0; i < count; i++)
  buttons[i] = (r15_bar_button){bar[i].key, bar[i].label, bar[i].icon, bar[i].on};
 return r15_bar_card_touch_dispatch(buttons, count, false, 0, NULL, 0, x, y);
}

static u32 rail_keys(const pc_view *view, u32 keys)
{
 if (keys & KEY_TOUCH) {
  touchPosition touch;
  hidTouchRead(&touch);
  u32 action = rail_touch(view->bar, view->nbar, touch.px, touch.py);
  if (action) return (keys & ~KEY_TOUCH) | action;
 }
 return keys;
}

static hist_entry_t fixture(int i, bool game)
{
 hist_entry_t row = {.seq = (unsigned)i + 1, .when = !game && i == 1 ? 946684800 : 1797344160 - i, /* Dec 15  14:16 */
   .kind = game ? HIST_CARD_PIN : i == 0 ? HIST_PAUSE : HIST_LOAD,
   .size = game ? (long)active_game->game_bytes : 0};
 snprintf(row.path, sizeof row.path, "%s-%d", game ? "game" : "state", i);
 return row;
}

static int states(const char *group, const char *current, hist_entry_t *rows, int max, hist_probe probe)
{
 assert(!strcmp(group, active_game->group) && !strcmp(current, "continue") && !probe && points <= max);
 for (int i = 0; i < points; i++) rows[i] = fixture(i, false);
 return points;
}

static int batteries(const char *group, const char *ext, hist_entry_t *rows, int max)
{
 assert(!strcmp(group, active_game->group) && !strcmp(ext, ".sav") && copies <= max);
 for (int i = 0; i < copies; i++) rows[i] = fixture(i, true);
 return copies;
}

static card_list_result cards(card_copy_t **rows, int *count)
{
 *rows = calloc((size_t)copies, sizeof **rows);
 assert(*rows || !copies);
 for (int i = 0; i < copies; i++) (*rows)[i] = (card_copy_t){.e = fixture(i, true), .label = "Memory card"};
 *count = copies;
 return CARD_LIST_READY;
}

static void init(pc_view *view, bool save, bool has_continue, const char *game, const char *stamp)
{
 assert(!save && !has_continue && !game && !stamp);
 memset(view, 0, sizeof *view);
}

static void finish(pc_view *view) { (void)view; exits++; }
static void clear(pc_card *card) { memset(card, 0, sizeof *card); }

static bool navigate(page_route direction)
{
 if (direction == PAGE_POSTCARDS_PREV) turn_back++;
 else assert(direction == PAGE_POSTCARDS_NEXT);
 return true;
}

static int paper(pc_view *view, pc_palette *palette)
{
 (void)view;
 *palette = (pc_palette){.glow = PAPER_GLOW};
 return LEFT;
}

static float baseline(int face) { (void)face; return 24; }

static const char *fit(const char *s, float size, float width)
{
 (void)size;
 assert(width > 0);
 return s;
}

static void rect(float x, float y, float w, float h, u32 color)
{
 assert(x >= 0 && y >= 0 && x + w <= 320 && y + h <= 240);
 if (color == PAPER_GLOW) {
  assert(trace[tick].focus_y == -1);
  trace[tick].focus_y = (int)(y + h / 2);
 }
}

static void append(frame *frame, const char *word)
{
 size_t used = strlen(frame->words);
 assert(snprintf(frame->words + used, sizeof frame->words - used, "%s|", word)
    < (int)(sizeof frame->words - used));
}

static void text(C2D_Font font, float x, float y, float size, u32 color, u32 align, const char *word)
{
 (void)font; (void)color; (void)align;
 assert(x >= 0 && x < 320 && y >= 0 && y + size <= 240);
 append(&trace[tick], word);
}

static void present(pc_view *view, void (*draw)(void *))
{
 assert(tick < length && view->nbar == (points + copies ? 3 : 2));
 trace[tick].focus_y = -1;
 trace[tick].preview_date = view->card[0].saved;
 for (int i = 0; i < view->nbar; i++) {
  trace[tick].keys |= view->bar[i].key;
  append(&trace[tick], view->bar[i].label);
 }
 assert(trace[tick].keys == (KEY_B | KEY_L | (points + copies ? KEY_A : 0)));
 draw(view);
 assert((trace[tick].focus_y >= 0) == (points + copies > 0));
 if (trace[tick].focus_y >= 0)
  assert(rail_touch(view->bar, view->nbar, LEFT, trace[tick].focus_y) == 0);
}

static backup_result visit(const test_game *game, const input_frame *input, size_t count, hist_entry_t *choice)
{
 const backup_io io = {
  .reader = {states, batteries, cards, free}, .allocate = malloc,
  .open = fopen, .read = fread, .close = fclose, .seek = fseek, .get_byte = fgetc,
  .read_error = ferror, .format = snprintf, .age = history_age_text,
  .tag = history_ring_tag, .kind = history_card_kind, .why = history_ring_why,
  .init = init, .finish = finish, .clear = clear, .keys = rail_keys,
  .baseline = baseline, .text = text,
  .fit = fit, .rect = rect, .navigate = navigate, .swap = swap, .poll = poll,
  .touch = hidTouchRead, .present = present, .paper = paper
 };
 const bb_overlay_imports imports = {.abi = BACKUP_ABI, .size = sizeof io, .table = &io};
 backup_request request = {.group = game->group, .current = "continue", .ps1 = game->ps1,
  .choice = choice, .suspended = &suspended, .battery_bytes = game->game_bytes};
 active_game = game;
 assert(count <= MAX_FRAMES);
 memcpy(script, input, count * sizeof *input);
 memset(trace, 0, sizeof trace);
 tick = 0;
 length = count;
 int before = exits;
 backup_result result = backup_entry(&imports, &request);
 assert(tick == length && exits == before + 1);
 return result;
}

static void scripted_equivalence(void)
{
 static frame ps1_trace[MAX_FRAMES];
 input_frame keys[MAX_FRAMES] = {0};
 hist_entry_t choice;
 points = copies = 0;
 const input_frame empty[] = {{.down = KEY_DOWN}, {.down = KEY_A}, {.down = KEY_L}};
 for (size_t system = 0; system < sizeof games / sizeof *games; system++) {
  choice = (hist_entry_t){.seq = 123};
  int previous = turn_back;
  assert(visit(&games[system], empty, sizeof empty / sizeof *empty, &choice) == BACKUP_POSTCARDS);
  assert(choice.seq == 123 && turn_back == previous + 1);
  assert(!strcmp(trace[0].words, "Back|Postcards|Auto-saves|None yet|Game saves|None yet|"));
  for (size_t i = 0; i < tick; i++) assert(trace[i].focus_y == -1);
 }
 points = 9;
 copies = 3;
 size_t frames = 0;
 keys[frames++] = (input_frame){.down = KEY_UP};
 keys[frames++] = (input_frame){.down = KEY_DOWN, .held = KEY_DOWN};
 for (unsigned i = 0; i < 110; i++) keys[frames++] = (input_frame){.held = KEY_DOWN};
 keys[frames++] = (input_frame){.down = KEY_A};
 for (size_t system = 0; system < sizeof games / sizeof *games; system++) {
  assert(visit(&games[system], keys, frames, &choice) == BACKUP_GAME);
  assert(strstr(trace[0].words, "|Dec 15|") && strstr(trace[frames - 1].words, "|Dec 15|"));
  assert(choice.seq == 3 && choice.kind == HIST_CARD_PIN && !strcmp(choice.path, "game-2"));
  assert(trace[0].focus_y == trace[1].focus_y);
  assert(trace[2].focus_y > trace[1].focus_y);
  assert(trace[2].focus_y == trace[21].focus_y);
  assert(trace[24].focus_y > trace[21].focus_y);
  assert(strstr(trace[frames - 1].words, "Restore|") && strstr(trace[frames - 1].words, "Game saves|"));
  assert(!memcmp(trace + frames - 2, trace + frames - 1, sizeof *trace));
  if (!system) memcpy(ps1_trace, trace, frames * sizeof *trace);
  else assert(!memcmp(ps1_trace, trace, frames * sizeof *trace));
 }
 /* Repeat in the other direction and clamp on the first record. */
 frames--;
 keys[frames++] = (input_frame){.down = KEY_UP, .held = KEY_UP};
 for (unsigned i = 0; i < 110; i++) keys[frames++] = (input_frame){.held = KEY_UP};
 keys[frames++] = (input_frame){.down = KEY_A};
 for (size_t system = 0; system < sizeof games / sizeof *games; system++) {
  assert(visit(&games[system], keys, frames, &choice) == BACKUP_STATE);
  assert(choice.seq == 1 && choice.kind == HIST_PAUSE && !strcmp(choice.path, "state-0"));
 }
}

static void touch_equivalence(void)
{
 hist_entry_t choice;
 points = 2;
 copies = 1;
 const input_frame tap_row[] = {
  {.down = KEY_TOUCH, .touch = {LEFT + 20, SHEET_FIRST + SHEET_STEP}},
  {.down = KEY_TOUCH, .touch = {LEFT + 20, SHEET_FIRST + SHEET_STEP}}
 };
 const input_frame press[] = {{.down = KEY_DOWN}, {.down = KEY_A}};
 for (size_t system = 0; system < sizeof games / sizeof *games; system++) {
  assert(visit(&games[system], tap_row, 2, &choice) == BACKUP_STATE);
  assert(choice.seq == 2 && !strcmp(choice.path, "state-1"));
  assert(choice.when == 946684800 && trace[0].preview_date == 1797344160 && !trace[1].preview_date);
  assert(strstr(trace[1].words, "|-|") && !strstr(trace[1].words, "Jan 01"));
  assert(visit(&games[system], press, 2, &choice) == BACKUP_STATE);
  assert(choice.seq == 2 && !strcmp(choice.path, "state-1"));
 }
 const ui_button_t bar[] = {
  {.key = KEY_B, .label = "Back"}, {.key = KEY_L, .label = "Postcards"}, {.key = KEY_A, .label = "Load"}
 };
 const u32 actions[] = {KEY_B, KEY_L, KEY_A};
 const backup_result results[] = {BACKUP_BACK, BACKUP_POSTCARDS, BACKUP_STATE};
 for (unsigned i = 0; i < sizeof actions / sizeof *actions; i++) {
  int x0 = 320, x1 = -1, y0 = 240, y1 = -1;
  for (int y = 0; y < 240; y++) for (int x = 0; x < 320; x++) {
   if (rail_touch(bar, 3, x, y) != actions[i]) continue;
   if (x < x0) x0 = x;
   if (x > x1) x1 = x;
   if (y < y0) y0 = y;
   if (y > y1) y1 = y;
   assert(x < LEFT || x >= LEFT + SHEET_WIDTH);
  }
  assert(x1 - x0 + 1 >= 32 && y1 - y0 + 1 >= 32);
  input_frame touch = {.down = KEY_TOUCH, .touch = {(x0 + x1) / 2, (y0 + y1) / 2}};
  input_frame key = {.down = actions[i]};
  for (size_t system = 0; system < sizeof games / sizeof *games; system++) {
   assert(visit(&games[system], &touch, 1, &choice) == results[i]);
   assert(visit(&games[system], &key, 1, &choice) == results[i]);
  }
 }
 sheet_cursor c = {.points = points, .copies = copies};
 int end = -100;
 for (int row = 0; row < points + copies; row++) {
  int start = 240, last = -1;
  for (int y = 0; y < 240; y++) {
   if (sheet_hit(&c, SHEET_WIDTH / 2, y) != row) continue;
   if (y < start) start = y;
   last = y;
  }
  assert(last - start + 1 >= 32 && start - end - 1 >= 4);
  end = last;
 }
}

static void preflight(void)
{
 /* Successful image validation runs the entry with a NULL request. It must
  * return before calling any imports, including the inventory readers. */
 const backup_io io = {0};
 bb_overlay_imports imports = {.abi = BACKUP_ABI, .size = sizeof io, .table = &io};
 assert(backup_entry(&imports, NULL) == BACKUP_READY);
 assert(backup_entry(NULL, NULL) == BACKUP_UNAVAILABLE);
 imports.size--;
 assert(backup_entry(&imports, NULL) == BACKUP_UNAVAILABLE);
}

int main(void)
{
 preflight();
 scripted_equivalence();
 touch_equivalence();
 puts("Backups overlay: words, rail actions, empty focus, repeat, clamping and touch PASS");
}
