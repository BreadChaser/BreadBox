static float mock_sf_measure(void *ctx, const char *text, float px)
{
 (void)ctx;
 return (float)strlen(text) * px * 0.55f;
}

static float mock_sf_step_measure(void *ctx, const char *text, int size)
{
 (void)ctx;
 return (float)strlen(text) * (float)(8 + size * 2);
}

static void test_part_shelf_frame(const bb_resident_exports *exp)
{
 char name[64] = "Legend of Zelda, The (USA) (Rev 1).gba";
 const char *types[] = { ".gba", NULL };
 assert(exp->shelf_frame != NULL);
 exp->shelf_frame->title(name, sizeof(name), types);
 assert(strcmp(name, "The Legend of Zelda") == 0);

 const float box[3] = { 24.0f, 125.0f, 125.0f }, clip[3] = { 240.0f, 200.0f, 200.0f };
 float sc = exp->shelf_frame->scale(box, clip);
 assert(sc > 0.0f && sc <= 2.0f);

 float cam[6] = { 0 };
 const float pivot[3] = { 10.0f, 20.0f, 30.0f };
 exp->shelf_frame->rig(cam, pivot, 0.5f);
 assert(cam[0] != 0.0f || cam[1] != 0.0f || cam[2] != 0.0f);

 float rect[4] = { 0.0f, 0.0f, 1.0f, 1.0f };
 exp->shelf_frame->cover(rect, 200.0f, 100.0f, 100.0f, 100.0f);
 assert(rect[0] > 0.24f && rect[0] < 0.26f && rect[2] > 0.74f && rect[2] < 0.76f);

 int cells = exp->shelf_frame->cells(6, 12.0f, 240.0f, 16);
 assert(cells >= 6 && cells <= 16);

 shelf_frame_set out1 = { 0 }, out2 = { 0 }, out3 = { 0 };
 assert(exp->shelf_frame->title_set("Advance Wars", 50.0f, 10.0f, 120.0f, 18.0f, 14.0f,
                                    mock_sf_measure, NULL, &out1) >= 1);
 assert(out1.lines >= 1 && out1.line[0].text[0] != '\0');

 assert(exp->shelf_frame->jewel_title_set("Crash Team Racing", 50.0f, 10.0f, 120.0f, 18.0f,
                                          14.0f, 8.0f, 0.8f, 1.0f, mock_sf_measure, NULL, &out2) >= 1);
 assert(out2.lines >= 1 && out2.line[0].text[0] != '\0');

 assert(exp->shelf_frame->jewel_steps_set("Ridge Racer", 50.0f, 10.0f, 120.0f, 4,
                                          mock_sf_step_measure, NULL, &out3) >= 1);
 assert(out3.lines >= 1 && out3.line[0].text[0] != '\0');
}
