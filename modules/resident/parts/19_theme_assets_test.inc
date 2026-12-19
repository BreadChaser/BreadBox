static bool mock_ta_gpu_right(void) { return true; }
static const char *mock_ta_model(void) { return "new3ds"; }
static const char *mock_ta_choice = "clean";
static const char *mock_ta_font_id(void) { return mock_ta_choice; }
static FILE *mock_ta_open(const char *path, const char *mode)
{
 if (!strcmp(path, "romfs:/font/hand.bcfnt")) return fopen("assets/romfs/font/hand.bcfnt", mode);
 return NULL;
}
static int mock_ta_faces[3], mock_ta_loads, mock_ta_frees, mock_ta_calls;
static void *mock_ta_load(const void *data, size_t n)
{
 assert(data && n && mock_ta_loads < 2);
 return &mock_ta_faces[2 * mock_ta_loads++];
}
static void *mock_ta_reseat(void *face)
{
 assert(face == &mock_ta_faces[mock_ta_calls ? 1 : 0]);
 switch (mock_ta_calls++) {
 case 0: return &mock_ta_faces[1];
 case 1: return face;
 default: return NULL;
 }
}
static void mock_ta_free(void *face)
{
 assert(mock_ta_frees < 3 && face == &mock_ta_faces[mock_ta_frees]);
 mock_ta_frees++;
}
static const char *mock_ta_icon_id(void) { return "sd:Missing"; }

static void test_part_theme_assets(const bb_resident_exports *exp)
{
 static const bb_theme_assets_io io = {
  .fopen = mock_ta_open, .fread = fread, .fseek = fseek, .ftell = ftell, .fclose = fclose,
  .malloc = malloc, .free = free,
  .font_load = mock_ta_load, .font_free = mock_ta_free, .font_reseat = mock_ta_reseat,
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
 mock_ta_choice = "hand";
 assert(exp->theme_assets->sync_active());
 assert(exp->theme_assets->body_font() == &mock_ta_faces[0]);
 uint32_t gen = exp->theme_assets->font_gen();
 exp->theme_assets->release_top();
 assert(exp->theme_assets->body_font() == &mock_ta_faces[1]);
 assert(exp->theme_assets->font_gen() == gen + 1 && mock_ta_frees == 1);
 exp->theme_assets->restore_top();
 exp->theme_assets->release_top();
 assert(exp->theme_assets->body_font() == &mock_ta_faces[1]);
 assert(exp->theme_assets->font_gen() == gen + 1 && mock_ta_frees == 1);
 exp->theme_assets->restore_top();
 assert(mock_ta_loads == 1);
 exp->theme_assets->release_top();
 assert(mock_ta_calls == 3 && mock_ta_frees == 2);
 assert(exp->theme_assets->body_font() == NULL && exp->theme_assets->font_gen() == gen + 2);
 exp->theme_assets->restore_top();
 assert(exp->theme_assets->body_font() == &mock_ta_faces[2] && mock_ta_loads == 2);
 exp->theme_assets->shutdown();
 assert(mock_ta_frees == 3);
}
