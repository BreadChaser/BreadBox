static uint8_t mock_doodle_buf[DOODLE_W * DOODLE_H];
static uint8_t mock_doodle_get(void *ctx, int x, int y)
{
 (void)ctx;
 return (x >= 0 && x < DOODLE_W && y >= 0 && y < DOODLE_H) ? mock_doodle_buf[y * DOODLE_W + x] : 0u;
}
static void mock_doodle_set(void *ctx, int x, int y, uint8_t v)
{
 (void)ctx;
 if (x >= 0 && x < DOODLE_W && y >= 0 && y < DOODLE_H)
  mock_doodle_buf[y * DOODLE_W + x] = v;
}

static void test_part_doodle(const bb_resident_exports *exp)
{
 assert(exp->doodle != NULL);
 char norm[DOODLE_KEY_MAX];
 assert(strcmp(exp->doodle->key_norm("test-page", norm), "test-page") == 0);

 doodle_t d;
 doodle_seg seg;
 exp->doodle->init(&d, "test-page");
 assert(exp->doodle->valid(d.file, DOODLE_FILE_BYTES));
 assert(exp->doodle->pen(&d, DOODLE_SOFT, 10.0f, 12.0f, true, &seg));
 assert(exp->doodle->pen(&d, DOODLE_SOFT, 20.0f, 22.0f, false, &seg));
 assert(d.open != 0u);
 exp->doodle->seal(&d);
 assert(d.open != 0u && exp->doodle->valid(d.file, DOODLE_FILE_BYTES));
 exp->doodle->pen_up(&d);
 assert(d.open == 0u && exp->doodle->valid(d.file, DOODLE_FILE_BYTES));

 memset(mock_doodle_buf, 0, sizeof(mock_doodle_buf));
 doodle_raster r = { .get = mock_doodle_get, .set = mock_doodle_set, .x0 = DOODLE_W, .y0 = DOODLE_H, .x1 = -1, .y1 = -1 };
 exp->doodle->stamp(&r, &seg);
 assert(r.visited > 0u);

 memset(mock_doodle_buf, 0, sizeof(mock_doodle_buf));
 r.visited = 0u;
 exp->doodle->render(&r, &d);
 assert(r.visited > 0u);

 doodle_editor ed = { .tool = DOODLE_SOFT, .armed = true };
 const doodle_keys dk = { .touch = 1u, .b = 2u, .y = 4u, .l = 8u, .r = 16u };
 bool first = false;
 assert(exp->doodle->editor_step(&ed, &dk, dk.touch, dk.touch, 30, 30, &first) == DOODLE_DO_DRAW);
 assert(first);

 /* Distinguish same-signature void(doodle_t *) methods: pen_up vs seal vs clear */
 assert(d.strokes == 1);
 assert(exp->doodle->undo(&d));
 assert(d.strokes == 0);
 assert(exp->doodle->pen(&d, DOODLE_SOFT, 15.0f, 15.0f, true, &seg));
 exp->doodle->pen_up(&d);
 assert(d.strokes == 1);
 exp->doodle->clear(&d);
 assert(d.strokes == 0 && exp->doodle->valid(d.file, DOODLE_FILE_BYTES));
}
