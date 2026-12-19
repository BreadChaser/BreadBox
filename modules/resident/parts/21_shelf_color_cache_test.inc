static bool mock_scc_cancelled(void) { return true; }
static bool mock_scc_defer(void (*fn)(void *), void *arg) { (void)fn; (void)arg; return false; }
static unsigned mock_scc_sys_count(void) { return 0; }
static const void *mock_scc_sys_at(unsigned i) { (void)i; return NULL; }
static const char *mock_scc_sys_id(const void *s) { (void)s; return ""; }
static void mock_scc_box_info(const void *boxes, int i, bb_shelf_box_info *out)
{
 const bb_shelf_box_info *arr = (const bb_shelf_box_info *)boxes;
 *out = arr[i];
}

static void test_part_shelf_color_cache(const bb_resident_exports *exp)
{
 static const bb_shelf_color_cache_io io = {
  .linear_alloc = malloc, .linear_free = free,
  .index_cancelled = mock_scc_cancelled, .index_defer_low = mock_scc_defer,
  .system_count = mock_scc_sys_count, .system_at = mock_scc_sys_at,
  .system_id = mock_scc_sys_id, .box_info = mock_scc_box_info,
 };
 exp->shelf_color_cache->bind(&io);
 bb_shelf_box_info g = { .key = "demo", .color = 0xff112233u };
 bb_shelf_box_color bc;
 assert(exp->shelf_color_cache->box_color_entry(&g, &bc));
 assert(exp->shelf_color_cache->capture(&g, 1));
 exp->shelf_color_cache->seat();
 bb_shelf_box_color *taken = NULL;
 int count = 0;
 assert(exp->shelf_color_cache->take(&taken, &count) && count == 1 && taken != NULL);
 free(taken);
 int rc = 0;
 (void)exp->shelf_color_cache->read(&rc);
 assert(!exp->shelf_color_cache->queue(&bc, 1, false));
}
