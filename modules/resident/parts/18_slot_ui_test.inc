static bool mock_su_apt_false(void) { return false; }
static void mock_su_input_poll(void) {}
static uint32_t mock_su_keys_down(void) { return R15_KEY_B; }
static bool mock_su_path_exists(const char *p) { (void)p; return false; }
static int mock_su_game_path(char *out, size_t cap, int k, const char *s, const char *g)
{ (void)out; (void)cap; (void)k; (void)s; (void)g; return 0; }
static bool mock_su_confirm(const char *t, const char *m, const char *y, bool sg)
{ (void)t; (void)m; (void)y; (void)sg; return false; }

static void test_part_slot_ui(const bb_resident_exports *exp)
{
 static const bb_slot_ui_io io = {
  .snprintf = snprintf, .path_exists = mock_su_path_exists, .game_path = mock_su_game_path,
  .apt_main_loop = mock_su_apt_false, .input_poll = mock_su_input_poll,
  .input_keys_down = mock_su_keys_down, .confirm_destructive = mock_su_confirm,
 };
 exp->slot_ui->bind(&io);
 bool occ[BB_SLOT_UI_COUNT];
 exp->slot_ui->probe_cached("ps1", "demo", occ);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 assert(exp->slot_ui->open_game("ps1", "", "demo", "Demo", 1, false, NULL, NULL) == BB_SLOT_UI_READ_FAILED);
 assert(strstr(exp->slot_ui->failure(-1), "SD card"));   /* the screen's own words, exported for the launch */
#else
 assert(exp->slot_ui->open_game("ps1", "", "demo", "Demo", 1, false, NULL, NULL) == BB_SLOT_UI_UNCHANGED);
#endif
}
