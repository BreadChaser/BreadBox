static void *mock_tp_dir_open(const char *p) { (void)p; return NULL; }
static const char *mock_tp_dir_next(void *d) { (void)d; return NULL; }
static void mock_tp_dir_close(void *d) { (void)d; }
static long mock_tp_reg_size(const char *p) { (void)p; return -1L; }
static bool mock_tp_is_dir(const char *p) { (void)p; return false; }
static int mock_tp_active_idx(void) { return BB_THEME_BASE_ROOM_DAY; }
static int mock_tp_paper_style(void) { return -1; }

static void test_part_theme_pack(const bb_resident_exports *exp)
{
 static const bb_theme_pack_io io = {
  .fopen = fopen, .fread = fread, .fclose = fclose,
  .malloc = malloc, .free = free, .snprintf = snprintf,
  .dir_open = mock_tp_dir_open, .dir_next = mock_tp_dir_next, .dir_close = mock_tp_dir_close,
  .reg_size = mock_tp_reg_size, .is_dir = mock_tp_is_dir, .active_index = mock_tp_active_idx,
  .paper_style = mock_tp_paper_style,
 };
 exp->theme_pack->bind(&io);
 (void)exp->theme_pack->load_builtins();
 const bb_theme_pack *day = exp->theme_pack->get(BB_THEME_BASE_ROOM_DAY);
 assert(day && !strcmp(day->id, "room-day"));
 assert(!strcmp(exp->theme_pack->room_style_id(day), "day"));
 char pbuf[BB_THEME_PATH_MAX];
 assert(exp->theme_pack->room_path(day, pbuf, sizeof(pbuf)) && !strcmp(pbuf, "romfs:/room/room.bbr"));
 assert(exp->theme_pack->props_path(day, pbuf, sizeof(pbuf)) && !strcmp(pbuf, "romfs:/room/props.bbr"));
 assert(!exp->theme_pack->poster_path(day, pbuf, sizeof(pbuf)));
 assert(!exp->theme_pack->font_path(day, pbuf, sizeof(pbuf)));
 assert(exp->theme_pack->scan_sd() == 0);
 exp->theme_pack->registry_clear();
 assert(exp->theme_pack->sd_count() == 0);
 (void)exp->theme_pack->sd_generation();
 assert(exp->theme_pack->sd_get(0) == NULL);
 assert(exp->theme_pack->sd_find("sd:none") == -1);
 assert(exp->theme_pack->active() == day);
 /* standalone Fonts/ and Icons/ drop-ins: the mock folders are empty, so nothing is listed or resolvable */
 assert(exp->theme_pack->scan_extras("sdmc:/Fonts", "sdmc:/Icons") == 0);
 assert(exp->theme_pack->sd_font_count() == 0 && exp->theme_pack->sd_font_name(0) == NULL);
 assert(exp->theme_pack->sd_icons_count() == 0 && exp->theme_pack->sd_icons_name(0) == NULL);
 assert(!exp->theme_pack->sd_font_path("none", pbuf, sizeof(pbuf)));
 assert(!exp->theme_pack->sd_icon_path("none", "open", pbuf, sizeof(pbuf)));
}
