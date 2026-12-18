static unsigned mock_curl_fans, mock_curl_solid, mock_curl_image, mock_curl_text, mock_curl_opaque_on, mock_curl_opaque_off;
static void mock_curl_fan(void *tex, uint32_t mode, int n, const float pos[][2], const float uv[][2], const uint32_t *colour)
{
 (void)tex; (void)pos; (void)uv; (void)colour;
 assert(n >= 0 && n <= PAGE_CURL_MAX);
 if (n >= 3) {
  mock_curl_fans++;
  if (mode == 1u) mock_curl_solid++;
  else if (mode == 2u) mock_curl_image++;
  else if (mode == 3u) mock_curl_text++;
 }
}
static void mock_curl_opaque(bool on) { if (on) mock_curl_opaque_on++; else mock_curl_opaque_off++; }

static void test_part_page_turn(const bb_resident_exports *exp)
{
 assert(exp->page_turn != NULL);
 page_turn_state st = { .armed = true, .armed_dir = 1 };
 assert(exp->page_turn->turn_open(&st) == 0.0f);
 assert(exp->page_turn->turn_frame(&st, 0.016f));
 assert(exp->page_turn->turn_open(&st) > 0.0f);

 page_curl g;
 exp->page_turn->curl_setup(&g, 320.0f, 240.0f, 24.0f, 30.0f);
 assert(g.len > 300.0f);

 float pt_out[2] = { 0 }, bend = -1.0f;
 assert(exp->page_turn->curl_map(&g, 80.0f, 315.0f, 235.0f, pt_out, &bend));
 assert(bend > 0.0f);

 const float sq[4][2] = { { 0.0f, 0.0f }, { 100.0f, 0.0f }, { 100.0f, 100.0f }, { 0.0f, 100.0f } };
 float clipped[PAGE_CURL_MAX][2];
 assert(exp->page_turn->curl_clip(sq, 4, 1.0f, 0.0f, -50.0f, clipped) == 4);

 float band[PAGE_CURL_MAX][2];
 assert(exp->page_turn->curl_band(&g, 320.0f, 240.0f, 40.0f, 90.0f, band) >= 3);

 /* Distinguish same-signature float(float) methods: shade(0) == 1.0 vs shadow(0) == 0.0 */
 assert(exp->page_turn->curl_shade(0.0f) > 0.99f);
 assert(exp->page_turn->curl_shadow(0.0f) < 0.01f);
 assert(exp->page_turn->curl_shadow(0.5f) > 0.99f);

 uint32_t seed = 12345u;
 int pick = exp->page_turn->back_pick(&seed, 2, 2, 0);
 assert(pick >= 1 && pick <= 4);

 mock_curl_fans = mock_curl_solid = mock_curl_image = mock_curl_text = mock_curl_opaque_on = mock_curl_opaque_off = 0;
 int dummy_pic = 1, dummy_art = 2;
 bb_page_curl_desc cd = {
  .x0 = 9.0f, .y0 = 4.0f, .w = 302.0f, .h = 191.0f, .tilt = 0.01f,
  .radius = 22.0f, .back = 0xffe8e4d8u, .back_solid = 0u,
  .rule = 0x608899aau, .margin = 0x804455ccu, .rule_y0 = 24.0f, .rule_step = 18.0f,
  .margin_x = 34.0f, .shadow = 0x00101020u, .ink = 0x78202020u,
  .art_tex = &dummy_art, .art_left = 0.0f, .art_top = 0.0f, .art_right = 1.0f, .art_bottom = 1.0f,
  .mode_solid = 1u, .mode_image = 2u, .mode_text = 3u,
 };
 bb_page_curl_sink cs = { .fan = mock_curl_fan, .opaque = mock_curl_opaque };
 exp->page_turn->curl_draw(&dummy_pic, 0.45f, &cd, &cs);
 assert(mock_curl_fans > 10u && mock_curl_solid > 0u && mock_curl_image > 0u && mock_curl_text > 0u);
 assert(mock_curl_opaque_on == 2u && mock_curl_opaque_off == 2u);
}
