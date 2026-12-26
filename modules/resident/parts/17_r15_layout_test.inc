static unsigned mock_r15_rects, mock_r15_texts, mock_r15_body_font_uses;
static unsigned mock_r15_fit_calls, mock_r15_fit_ex_calls, mock_r15_fit_ex_body_uses;
static unsigned mock_r15_draw_seq, mock_r15_last_photo_seq, mock_r15_first_tape_seq, mock_r15_photo_images;
static float mock_r15_max_sz;
static bool mock_r15_use_body_font = true;
static const int mock_r15_body_font_sentinel = 1;
static float mock_r15_last_depth;
static void mock_r15_record_z(float z, bool is_image)
{
 mock_r15_last_depth=z;
 unsigned seq = ++mock_r15_draw_seq;
 if (z > R15_SCR_Z_PHOTO - 0.005f && z < R15_SCR_Z_PHOTO + 0.005f) {
  mock_r15_last_photo_seq = seq;
  if (is_image) mock_r15_photo_images++;
 }
 if (z > R15_SCR_Z_TAPE - 0.005f && z < R15_SCR_Z_TAPE + 0.005f && !mock_r15_first_tape_seq)
  mock_r15_first_tape_seq = seq;
}
static void mock_r15_draw_rect(float x, float y, float z, float w, float h, uint32_t c)
{ (void)x; (void)y; (void)w; (void)h; (void)c; mock_r15_rects++; mock_r15_record_z(z, false); }
static void mock_r15_draw_circle(float x, float y, float z, float r, uint32_t c)
{ (void)x; (void)y; (void)z; (void)r; (void)c; }
static void mock_r15_draw_image(const void *img, float x, float y, float z, const bb_r15_tint *t, float sx, float sy)
{ (void)img; (void)x; (void)y; (void)t; (void)sx; (void)sy; mock_r15_record_z(z, true); }
#define MOCK_R15_SEEN 64
static char mock_r15_seen[MOCK_R15_SEEN][96];   /* the text of every draw, in order: what the screen shows */
static unsigned mock_r15_seen_n;
static void mock_r15_text_ex(const void *f, float x, float y, float sz, uint32_t c, uint32_t fl, const char *s)
{ (void)x; (void)y; (void)c; (void)fl;
  if (s && mock_r15_seen_n < MOCK_R15_SEEN) { strncpy(mock_r15_seen[mock_r15_seen_n], s, sizeof(mock_r15_seen[0]) - 1); mock_r15_seen[mock_r15_seen_n][sizeof(mock_r15_seen[0]) - 1] = 0; mock_r15_seen_n++; }
  mock_r15_texts++; if (sz > mock_r15_max_sz) mock_r15_max_sz = sz; if (f == &mock_r15_body_font_sentinel) mock_r15_body_font_uses++; }
static float mock_r15_text_width(const void *f, float sz, const char *s)
{ (void)f; return s ? (float)strlen(s) * sz * 12.0f : 0.0f; }
static const char *mock_r15_fit(const char *s, float sz, float w)
{ (void)sz; (void)w; mock_r15_fit_calls++; return s ? s : ""; }
static const char *mock_r15_fit_ex(const void *f, const char *s, float sz, float mn, float w, float *os)
{ (void)mn; (void)w; mock_r15_fit_ex_calls++; if (f == &mock_r15_body_font_sentinel) mock_r15_fit_ex_body_uses++; if (os) *os = sz; return s ? s : ""; }
static void mock_r15_icon_draw(int id, float cx, float cy, float sz, uint32_t fg, uint32_t bg)
{ (void)id; (void)cx; (void)cy; (void)sz; (void)fg; (void)bg; }
static int mock_r15_icon_to_ui(int icon) { return icon; }
static float mock_r15_baseline(int face) { (void)face; return 20.2f; }
static const void *mock_r15_title_font(void) { return NULL; }
static const void *mock_r15_body_font(void) { return mock_r15_use_body_font ? &mock_r15_body_font_sentinel : NULL; }
static float mock_r15_body_scale(void) { return mock_r15_use_body_font ? 1.46f : 1.0f; }
static int mock_r15_rail_side(void) { return -1; }
static int mock_r15_rail_labels(void) { return -1; }
static bool mock_r15_doodle_shown;
static int mock_r15_doodle_pencil_shown(void) { return mock_r15_doodle_shown ? 1 : 0; }

static void mock_r15_row_cb(int index, void *ud, r15_row_view *out)
{ *out = ((const r15_row_view *)ud)[index]; }

/* A row callback in the style of the PlayStation Backups lists: every row's label and age are written into
 * the same two buffers and the returned pointers are the buffers themselves. */
#define MOCK_ROWS_N 5
static const char *const mock_rows_label[MOCK_ROWS_N] = { "Card A - Auto", "Card B - Manual", "Card C - Auto", "Card D - Manual", "Card E - Auto" };
static const char *const mock_rows_age[MOCK_ROWS_N] = { "2 min ago", "3 h ago", "yesterday", "4 days ago", "last month" };
static int mock_rows_asked[MOCK_ROWS_N];
static void mock_r15_shared_buffer_row(int index, void *ud, r15_row_view *out)
{
 static char label[40], when[24];
 (void)ud;
 assert(index >= 0 && index < MOCK_ROWS_N);
 mock_rows_asked[index]++;
 snprintf(label, sizeof(label), "%s", mock_rows_label[index]);
 snprintf(when, sizeof(when), "%s", mock_rows_age[index]);
 out->label = label;
 out->value = when;
}

/* Each drawn row shows its own age and label (a row draws its age, then its label), in row order. */
static void check_shared_buffer_rows(const char *what, int shown_rows)
{
 const char *want[2 * MOCK_ROWS_N];
 unsigned n = 0, got = 0;
 for (int i = 0; i < shown_rows; i++) { want[n++] = mock_rows_age[i]; want[n++] = mock_rows_label[i]; }
 for (unsigned i = 0; i < mock_r15_seen_n; i++) {
  int known = 0;
  for (int j = 0; j < MOCK_ROWS_N; j++) known |= !strcmp(mock_r15_seen[i], mock_rows_age[j]) || !strcmp(mock_r15_seen[i], mock_rows_label[j]);
  if (!known) continue;
  if (got >= n || strcmp(mock_r15_seen[i], want[got])) {
   fprintf(stderr, "%s: text %u is \"%s\", row text should be \"%s\"\n", what, got, mock_r15_seen[i], got < n ? want[got] : "(none)");
   assert(!"each row is drawn with its own text");
  }
  got++;
 }
 assert(got == n);
}

static const bb_resident_exports *mock_r15_exp;
static void exp_draw_rows(const r15_row_view *rows, const r15_bar_button *bar)
{
 mock_r15_exp->r15_ui->draw_bar_card_screen("Collection", "EMPTY", NULL, rows, NULL, NULL, 4, 0, -1, 0, bar, 3);
}

/* The empty Collection's notice rows: the instructions are whole, the folder keeps its END (and whole UTF-8 characters). */
static bool mock_r15_utf8_ok(const char *s)
{
 for (const unsigned char *p = (const unsigned char *)s; *p;) {
  int n = *p < 0x80 ? 1 : (*p >> 5) == 6 ? 2 : (*p >> 4) == 14 ? 3 : (*p >> 3) == 30 ? 4 : 0;
  if (!n) return false;
  for (int i = 1; i < n; i++) if ((p[i] & 0xc0) != 0x80) return false;
  p += n;
 }
 return true;
}
static void check_path_row(const char *path, const char *end)
{
 const r15_bar_button bar[3] = { { R15_KEY_B, "Menu", 0, false }, { R15_KEY_Y, "Folders", 0, false }, { R15_KEY_SELECT, "Rescan", 0, false } };
 /* the notice row, then the page's own help rows: all of them, once each, whatever the path */
 const r15_row_view rows[4] = {
  { "Can't read", path, false, false, R15_VALUE_PATH },
  { "Copy games to SD card", NULL, false, false, false },
  { "Press Rescan to search", NULL, false, false, false },
  { "Or press Folders to pick one", NULL, false, false, false } };
 mock_r15_seen_n = 0;
 exp_draw_rows(rows, bar);
 int path_at = -1, help[3] = {0, 0, 0}, label = 0;
 for (unsigned i = 0; i < mock_r15_seen_n; i++) {
  const char *t = mock_r15_seen[i];
  for (int h = 0; h < 3; h++) help[h] += !strcmp(t, rows[h + 1].label);
  label += !strcmp(t, "Can't read");
  if (strstr(t, "...") == t || !strcmp(t, path)) path_at = (int)i;
 }
 assert(help[0] == 1 && help[1] == 1 && help[2] == 1 && label == 1 && path_at >= 0);
 const char *shown = mock_r15_seen[path_at];
 assert(mock_r15_utf8_ok(shown) && strlen(shown) >= 4);
 assert(!strcmp(shown, path) || (!strncmp(shown, "...", 3) && !strcmp(path + strlen(path) - (strlen(shown) - 3), shown + 3)));
 assert(!strcmp(shown, path) || strlen(shown) < strlen(path));
 assert(strstr(shown, end));   /* the end of the path is what stays */
}

static void test_shared_buffer_rows(const bb_resident_exports *exp)
{
 mock_r15_exp = exp;
 const r15_bar_button bar[1] = { { R15_KEY_B, "Back", 0, false } };
 memset(mock_rows_asked, 0, sizeof(mock_rows_asked));
 mock_r15_seen_n = 0;
 exp->r15_ui->draw_bar_card_screen("Memory cards", "BACKUPS", NULL, NULL, mock_r15_shared_buffer_row, NULL, MOCK_ROWS_N, 0, 2, 0, bar, 1);
 check_shared_buffer_rows("bar card", MOCK_ROWS_N);
 mock_r15_seen_n = 0;
 exp->r15_ui->draw_pause_screen("Game", NULL, true, true, false, true, mock_r15_shared_buffer_row, NULL, MOCK_ROWS_N, 0, 1);
 check_shared_buffer_rows("pause card", MOCK_ROWS_N);
 mock_r15_seen_n = 0;
 exp->r15_ui->draw_shelf_screen("PlayStation", "1", R15_ART_SKETCH, NULL, 0, "Game", "10 min", true, false, true, true, 1, 0x3u, NULL, mock_r15_shared_buffer_row, NULL, MOCK_ROWS_N, 3);
 check_shared_buffer_rows("shelf", 4);   /* 4 visible shelf rows at 26 px row pitch (lines 4..7) */
 /* a long accented path and a long Japanese one, no spaces to break at: shortened from the front, whole characters */
 check_path_row("sdmc:/roms/J\xc3\xa9r\xc3\xb4me/\xc3\x89t\xc3\xa9/PlayStation/Pok\xc3\xa9mon-Colosseum-Les-Jeux-Pr\xc3\xa9" "f\xc3\xa9r\xc3\xa9s-de-l-\xc3\x89t\xc3\xa9-\xc3\x89t\xc3\xa9", "\xc3\x89t\xc3\xa9");
 check_path_row("sdmc:/roms/\xe3\x82\xb2\xe3\x83\xbc\xe3\x83\xa0/\xe3\x83\x97\xe3\x83\xac\xe3\x82\xa4\xe3\x82\xb9\xe3\x83\x86\xe3\x83\xbc\xe3\x82\xb7\xe3\x83\xa7\xe3\x83\xb3/\xe5\x86\x92\xe9\x99\xba\xe3\x81\xa8\xe9\x9f\xb3\xe6\xa5\xbd\xe3\x82\xb2\xe3\x83\xbc\xe3\x83\xa0\xe3\x81\xae\xe6\x9c\xac\xe6\xa3\x9a", "\xe6\x9c\xac\xe6\xa3\x9a");
}

static void test_part_r15_layout(const bb_resident_exports *exp)
{
 static const bb_r15_ui_io io = {
  .draw_rect = mock_r15_draw_rect, .draw_circle = mock_r15_draw_circle,
  .draw_image = mock_r15_draw_image, .text_ex = mock_r15_text_ex,
  .text_width = mock_r15_text_width, .fit = mock_r15_fit, .fit_ex = mock_r15_fit_ex,
  .icon_draw = mock_r15_icon_draw, .icon_to_ui = mock_r15_icon_to_ui,
  .face_baseline = mock_r15_baseline, .title_font = mock_r15_title_font,
  .body_font = mock_r15_body_font, .body_scale = mock_r15_body_scale,
  .rail_side = mock_r15_rail_side, .rail_labels = mock_r15_rail_labels,
  .doodle_pencil_shown = mock_r15_doodle_pencil_shown,
 };
 exp->r15_ui->bind(&io);
 /* The diagram draws over a cap, above the normal list depth. */
 {
  const bb_theme_pack paper={.bottom.highlight_style=BB_THEME_HL_MARKER};
  const r15_rect cap={20,30,16,14};
  exp->r15_ui->highlight_at(&paper,&cap,0.58f);
  assert(mock_r15_last_depth==0.58f);
 }
 r15_frame_geo frame;
 exp->r15_ui->frame_active(&frame);
 assert(exp->r15_ui->rect_contains(&frame.outer, 10.0f, 10.0f));
 r15_rect canvas;
 exp->r15_ui->canvas_layout(&frame, &canvas);
 assert(canvas.w > 0.0f && canvas.h > 0.0f);

 int rhit = -1, pill = -1, azl = -1, pidx = -1; bool chit = false;
 r15_play_panel pp = { .ncells = 3, .cells = { { "pause", 0, "Pause", false }, { "ff", 0, "Faster", false }, { "rewind", 0, "Rewind", false } },
                       .pad = R15_PP_PAD_STICK, .shown = 15u, .stick = true };
 float pdx = 0.0f, pdy = 0.0f;
 (void)exp->r15_ui->home_touch_dispatch(R15_HOME_TAB_CONTINUE, true, R15_KEY_X, 10.0f, 10.0f, &rhit, &chit);
 (void)exp->r15_ui->continue_touch_dispatch(true, 10.0f, 10.0f, &pill, &rhit);
 (void)exp->r15_ui->shelf_touch_dispatch(true, false, true, true, 1, 0x3u, 1, 0, 10.0f, 10.0f, &azl, &chit, &rhit);
 (void)exp->r15_ui->game_card_touch_dispatch(false, 10.0f, 10.0f, &pill, &rhit);
 (void)exp->r15_ui->pause_touch_dispatch(true, true, false, true, 10.0f, 10.0f, &pidx, &rhit);
 (void)exp->r15_ui->settings_touch_dispatch("Open", false, NULL, false, 10.0f, 10.0f, &rhit);
 (void)exp->r15_ui->doodle_touch_dispatch(0, true, true, false, 10.0f, 10.0f);
 r15_play_panel_geo pg;
 exp->r15_ui->play_panel_geometry(&pp, &pg);
 assert(r15_play_panel_hit(&pp, &pg, 10.0f, 10.0f, &pdx, &pdy) == R15_PP_HIT_CELL);
 assert(r15_play_panel_hit(&pp, &pg, 192.0f, 120.0f, &pdx, &pdy) == R15_PP_HIT_STICK);
 r15_play_panel_tilt(&pg, 192.0f + 70.0f, 120.0f, &pdx, &pdy);
 assert(pdx > 0.999f && pdx < 1.001f && pdy == 0.0f);

 /* The page's pencil (doodle.h): while it shows, the slot pills stand clear of it — they shift left by
    R15_SCR_DOODLE_RESERVE, and the dispatch answers for the pills where they are drawn (same layout). Without
    per-game folders there are no pills (R15_SAVE_SLOTS 0): nothing answers there. */
#if R15_SAVE_SLOTS
 {
  r15_frame_geo fr;
  exp->r15_ui->frame_active(&fr);
  const float py = fr.content.y + 11.0f;   /* through the pill band: it starts at content.y + 4, 12..16 tall */
  int hit_plain = -1, hit_pencil = -1;
  mock_r15_doodle_shown = false;
  for (float x = fr.content.x + fr.content.w - 80.0f; x <= fr.content.x + fr.content.w - 2.0f; x += 1.0f) {
   int p = -1, r = -1;
   (void)exp->r15_ui->continue_touch_dispatch(true, x, py, &p, &r);
   if (p == R15_SLOT_PILL_COUNT) hit_plain = (int)x;
  }
  mock_r15_doodle_shown = true;
  for (float x = fr.content.x + fr.content.w - 80.0f; x <= fr.content.x + fr.content.w - 2.0f; x += 1.0f) {
   int p = -1, r = -1;
   (void)exp->r15_ui->continue_touch_dispatch(true, x, py, &p, &r);
   if (p == R15_SLOT_PILL_COUNT) hit_pencil = (int)x;
  }
  mock_r15_doodle_shown = false;
#if R15_SAVE_SLOTS
  assert(hit_plain > 0 && hit_pencil > 0);
  assert(hit_plain - hit_pencil == (int)R15_SCR_DOODLE_RESERVE);
#else
  assert(hit_plain < 0 && hit_pencil < 0);   /* without per-game folders there are no slot pills to hit */
#endif
 }
#else
 {
  r15_frame_geo fr;
  exp->r15_ui->frame_active(&fr);
  for (float x = fr.content.x + fr.content.w - 80.0f; x <= fr.content.x + fr.content.w - 2.0f; x += 1.0f) {
   int p = -1, r = -1;
   (void)exp->r15_ui->continue_touch_dispatch(true, x, fr.content.y + 11.0f, &p, &r);
   assert(p <= 0);
  }
 }
#endif

 mock_r15_rects = 0; mock_r15_texts = 0; mock_r15_body_font_uses = 0;
 mock_r15_fit_calls = 0; mock_r15_fit_ex_calls = 0; mock_r15_fit_ex_body_uses = 0;
 mock_r15_max_sz = 0.0f; mock_r15_use_body_font = true;
 const r15_row_view rows[1] = {{ "Item", "Val", false, false, false }};
 const bool occ[R15_SLOT_PILL_COUNT] = { true, false, false };
 r15_home_page_view hv;
 memset(&hv, 0, sizeof(hv));
 hv.active_tab = R15_HOME_TAB_COLLECTION;
 hv.heading = "Collection";
 hv.right_meta = "12 games";
 hv.rows[0] = rows[0];
 hv.row_count = 1;
 hv.row_start_line = 1;
 hv.primary_action = "Browse shelf";
 hv.secondary_badge = "Y";
 hv.secondary_action = "Rescan";
 hv.secondary_key = R15_KEY_Y;
 exp->r15_ui->draw_home_screen(&hv);
 exp->r15_ui->draw_continue_screen("Continue", NULL, 1, occ, rows, 1, 0);
 /* Frameless art draws cleanly at R15_SCR_Z_PHOTO with zero polaroid frame/tape at R15_SCR_Z_TAPE. */
 {
  static const int fake_tex_sentinel = 1;
  bb_theme_subtex fake_sub = { 64, 48, 0.0f, 0.0f, 1.0f, 1.0f };
  bb_theme_img fake_cover = { (void *)&fake_tex_sentinel, &fake_sub };
  mock_r15_draw_seq = 0; mock_r15_last_photo_seq = 0; mock_r15_first_tape_seq = 0; mock_r15_photo_images = 0;
  exp->r15_ui->draw_shelf_screen("PlayStation", "1", R15_ART_COVER, &fake_cover, 0, "Game", "10 min", true, false, true, true, 1, 0x3u, rows, NULL, NULL, 1, 0);
  assert(mock_r15_photo_images == 1 && mock_r15_last_photo_seq > 0 && mock_r15_first_tape_seq == 0);
 }
 exp->r15_ui->draw_shelf_screen("PlayStation", "1", R15_ART_SKETCH, NULL, 0, "Game", "10 min", true, false, true, true, 1, 0x3u, rows, NULL, NULL, 1, 0);
 exp->r15_ui->draw_game_card_screen("Game", R15_ART_SKETCH, NULL, 1, occ, false, rows, 1, 0);
 exp->r15_ui->draw_pause_screen("Game", NULL, true, true, false, true, mock_r15_row_cb, (void *)rows, 1, 0, 0);
 exp->r15_ui->draw_settings_screen("Settings", "SETTINGS", "Open", false, NULL, false, rows, 1, 0, 0);
 exp->r15_ui->draw_doodle_screen(0, true, true, false);
 exp->r15_ui->play_panel_draw(&pp);
 const r15_bar_button bar[2] = { { R15_KEY_B, "Back", 0, false }, { R15_KEY_A, "Select", 0, false } };
 int bsel = 0;
 (void)exp->r15_ui->bar_card_touch_dispatch(bar, 2, false, 1, &bsel, 0, 10.0f, 10.0f);
 exp->r15_ui->draw_bar_card_screen("Modal", "TEST", "Notice", rows, NULL, NULL, 1, 0, 0, 0, bar, 2);
 exp->r15_ui->draw_progress_screen("Working", "Please wait...", 50, true);
 /* Simulated UI clock, including wrap, a nested prompt and a retry. */
 {

  unsigned text_before = mock_r15_texts, body_before = mock_r15_body_font_uses;
  unsigned fit_before = mock_r15_fit_ex_calls, fit_body_before = mock_r15_fit_ex_body_uses;
  unsigned now = ~100u;
  assert(exp->r15_ui->loading(R15_LOAD_BEGIN, "Game", now, 0, 0, 0) == 30);
  unsigned before = mock_r15_rects;
  now += 999;
  assert(!exp->r15_ui->loading(R15_LOAD_DUE, NULL, now, 0, 0, 0));
  assert(exp->r15_ui->loading(R15_LOAD_DRAW, NULL, now, 1, 0, 0) == 30 && mock_r15_rects == before);
  assert(!exp->r15_ui->loading(R15_LOAD_HOLD, NULL, now, 0, 0, 0));
  exp->r15_ui->loading(R15_LOAD_PAUSE, NULL, now, 0, 0, 0);
  exp->r15_ui->loading(R15_LOAD_RESUME, NULL, now += 30000, 0, 0, 0);
  assert(!exp->r15_ui->loading(R15_LOAD_DUE, NULL, now, 0, 0, 0));
  assert(exp->r15_ui->loading(R15_LOAD_DUE, NULL, ++now, 0, 0, 0));
  exp->r15_ui->loading(R15_LOAD_DRAW, NULL, now, 1, 0, 0);
  for (unsigned ms = 0; ms < 100; ++ms)
   assert(!exp->r15_ui->loading(R15_LOAD_DUE, NULL, now + ms, 1, 0, 0));
  assert(exp->r15_ui->loading(R15_LOAD_DUE, NULL, now + 100, 1, 0, 0));
  assert(exp->r15_ui->loading(R15_LOAD_DUE, NULL, now + 1, 0, 0, 0));
  assert(mock_r15_rects > before && exp->r15_ui->loading(R15_LOAD_HOLD, NULL, now, 0, 0, 0) == 180);
  assert(mock_r15_texts > text_before && mock_r15_body_font_uses > body_before);
  unsigned v = exp->r15_ui->loading(R15_LOAD_DRAW, NULL, now += 200, 1, 0, 0);
  assert(!exp->r15_ui->loading(R15_LOAD_HOLD, NULL, now, 0, 0, 0));
  assert(v > 30 && v < 70);
  assert(exp->r15_ui->loading(R15_LOAD_BEGIN, "Other", now, 0, 0, 0) == v);
  for (int i = 0; i < 2; i++) exp->r15_ui->loading(R15_LOAD_PAUSE, NULL, now, 0, 0, 0);
  unsigned frames = mock_r15_rects;
  exp->r15_ui->loading(R15_LOAD_RESUME, NULL, now += 65000, 0, 0, 0);
  assert(!exp->r15_ui->loading(R15_LOAD_DRAW, NULL, now, 0, 0, 0) && mock_r15_rects == frames);
  assert(exp->r15_ui->loading(R15_LOAD_RESUME, NULL, now, 0, 0, 0) == v);
  assert(exp->r15_ui->loading(R15_LOAD_DUE, NULL, now, 1, 0, 0));
  for (unsigned i = 0; i < 500; i++) {
   exp->r15_ui->loading(R15_LOAD_REPORT, NULL, now, 220, 960, 2000);
   unsigned next = exp->r15_ui->loading(R15_LOAD_DRAW, NULL, now += 100, 0, 0, 0);
   assert(next >= v && next < 960);
   v = next;
  }
  assert(v > 800 && exp->r15_ui->loading(R15_LOAD_REPORT, NULL, now, 100, 100, 0) == v);
  assert(exp->r15_ui->loading(R15_LOAD_REPORT, NULL, now, ~0u, ~0u, 0) == 960);
  assert(!exp->r15_ui->loading(R15_LOAD_END, NULL, now, 0, 0, 0));
  assert(mock_r15_body_font_uses - body_before == mock_r15_texts - text_before);
  assert(mock_r15_fit_ex_calls > fit_before);
  assert(mock_r15_fit_ex_body_uses - fit_body_before == mock_r15_fit_ex_calls - fit_before);
  assert(!exp->r15_ui->loading(R15_LOAD_REPORT, NULL, now, 800, 900, 0));
  assert(exp->r15_ui->loading(R15_LOAD_BEGIN, "Again", now, 0, 0, 0) == 30);
  exp->r15_ui->loading(R15_LOAD_END, NULL, now, 0, 0, 0);
 }
 test_shared_buffer_rows(exp);
 assert(mock_r15_rects > 0 && mock_r15_texts > 0 && mock_r15_body_font_uses == mock_r15_texts);
 assert(mock_r15_fit_calls == 0 && mock_r15_fit_ex_calls > 0 && mock_r15_fit_ex_body_uses == mock_r15_fit_ex_calls);
 assert(mock_r15_max_sz > 0.70f);
 /* When body font is NULL (Clean or a system-face theme), keep unscaled system sizes. */
 mock_r15_use_body_font = false;
 mock_r15_max_sz = 0.0f; mock_r15_texts = 0; mock_r15_body_font_uses = 0;
 exp->r15_ui->draw_pause_screen("Game", NULL, true, true, false, true, mock_r15_row_cb, (void *)rows, 1, 0, 0);
 assert(mock_r15_texts > 0 && mock_r15_body_font_uses == 0 && mock_r15_max_sz <= R15_SCR_TITLE_FONT + 0.01f);
 mock_r15_use_body_font = true;
 assert(exp->r15_ui->confirm_popup_hit(80.0f, 150.0f) == 0);
 assert(exp->r15_ui->confirm_popup_hit(200.0f, 150.0f) == 1);
 assert(exp->r15_ui->confirm_popup_hit(5.0f, 5.0f) == -1);
 exp->r15_ui->draw_confirm_popup("Quit BreadBox?", "Return to HOME Menu?", "Quit", "Cancel", 1, true);
}
