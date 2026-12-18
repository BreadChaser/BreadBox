static bool mock_ta_gpu_right(void) { return true; }
static const char *mock_ta_model(void) { return "new3ds"; }
static const char *mock_ta_font_id(void) { return "clean"; }
static const char *mock_ta_icon_id(void) { return "sd:Missing"; }

static void test_part_theme_assets(const bb_resident_exports *exp)
{
 static const bb_theme_assets_io io = {
  .fopen = fopen, .fread = fread, .fseek = fseek, .ftell = ftell, .fclose = fclose,
  .malloc = malloc, .free = free,
  .gsp_has_gpu_right = mock_ta_gpu_right, .detect_model = mock_ta_model,
  .ui_font_id = mock_ta_font_id, .icon_pack_id = mock_ta_icon_id,   /* the appended hooks; the rest stay NULL */
 };
 exp->theme_assets->bind(&io);
 assert(!strcmp(exp->theme_assets->model_name(BB_CONSOLE_MODEL_NEW3DS), "new3ds"));
 const bb_theme_pack *day = exp->theme_pack->get(BB_THEME_BASE_ROOM_DAY);
 assert(exp->theme_assets->sync_active());
 exp->theme_assets->notify_theme_change();
 assert(exp->theme_assets->sync_active());
 exp->theme_assets->release_top();
 exp->theme_assets->restore_top();
 assert(!exp->theme_assets->load_preview(day));
 exp->theme_assets->release_preview();
 bb_theme_img img;
 assert(!exp->theme_assets->image(BB_THEME_TEX_BORDER, &img));
 assert(exp->theme_assets->body_font() == NULL);
 (void)exp->theme_assets->font_gen();
 exp->theme_assets->shutdown();
}
