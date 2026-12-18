static bb_index_status_t mock_setup_scan(char *path, size_t cap, unsigned *found, bool *cache)
{
 assert(cap > 0);
 path[0] = 0;
 *found = 0;
 *cache = false;
 return BB_INDEX_SCANNING;
}
static int mock_setup_count(void) { return 0; }
static uint64_t mock_setup_time(void) { return 0; }
static void mock_setup_saves(bb_setup_save_progress *saves) { *saves = (bb_setup_save_progress){0}; }
static bool mock_setup_room(void) { return true; }
static unsigned setup_sheets;
static void mock_setup_sheet(const char *title, void (*draw)(void *), void *context)
{
 assert(strcmp(title, "Setup") == 0 && draw && context);
 setup_sheets++;
}
static bool mock_setup_transfers(bb_art_transfer *art) { (void)art; return false; }
static bool mock_setup_totals(bb_cover_totals *totals) { (void)totals; return false; }
static void mock_setup_text(float x, float y, float size, uint32_t color, bool bold, const char *text)
{ (void)x; (void)y; (void)size; (void)color; (void)bold; (void)text; }
static float mock_setup_width(float size, const char *text) { (void)size; return strlen(text); }
static const char *mock_setup_fit(const char *text, float width, float size)
{ (void)width; (void)size; return text; }
static uint32_t mock_setup_ink(bool room) { (void)room; return 0; }
static float mock_setup_top(float baseline, float size) { return baseline - size; }
static dp_check_state mock_setup_datapack(void) { return DP_CHECK_DONE; }
static void mock_setup_backdrop(void) { }
static void mock_setup_header(const char *a, const char *b) { (void)a; (void)b; }
static void mock_setup_bar(const ui_button_t *back, int count) { (void)back; (void)count; }
static void test_part_setup_view(const bb_resident_exports *exp)
{
 const bb_setup_view_io io = {
  .snprintf = snprintf, .bb_index_scan_progress = mock_setup_scan,
  .bb_system_total = mock_setup_count, .time_ms = mock_setup_time,
  .bb_setup_read_saves = mock_setup_saves, .theme_is_room = mock_setup_room,
  .ui_room_card_art = mock_setup_sheet, .covers_transfers = mock_setup_transfers,
  .covers_collection_progress = mock_setup_totals, .covers_spine_progress = mock_setup_totals,
  .text = mock_setup_text, .text_width = mock_setup_width, .ui_fit = mock_setup_fit,
  .ink = mock_setup_ink, .paper_top = mock_setup_top, .datapack_check_status = mock_setup_datapack,
  .ui_menu_backdrop = mock_setup_backdrop, .ui_menu_header = mock_setup_header,
  .ui_bar_draw = mock_setup_bar,
 };
 bb_setup_view_io incomplete = io;
 incomplete.bb_index_scan_progress = NULL;
 exp->setup_view->draw(NULL, BB_SETUP_VIEW_HELD, NULL);
 exp->setup_view->draw(&incomplete, BB_SETUP_VIEW_HELD, NULL);
 assert(!setup_sheets);
 exp->setup_view->draw(&io, BB_SETUP_VIEW_HELD, NULL);
 assert(setup_sheets == 1);
}
