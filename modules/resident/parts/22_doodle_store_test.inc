static const char *mock_ds_root(void) { return "/nonexistent-doodles"; }
static bool mock_ds_blocked(bool w) { (void)w; return false; }
static void *mock_ds_dir_open(const char *p) { (void)p; errno = ENOENT; return NULL; }
static const char *mock_ds_dir_next(void *d) { (void)d; return NULL; }
static int mock_ds_dir_close(void *d) { (void)d; return 0; }
static safe_outcome_t mock_ds_result;
static safe_name_t mock_ds_candidates(const char *p, unsigned *present)
{ (void)p; *present = 0; return SAFE_NAME_ABSENT; }
static void *mock_ds_load(const char *p, const safe_format_t *f, unsigned s, safe_info_t *i)
{ (void)p; (void)f; (void)s; *i = (safe_info_t){ .outcome = mock_ds_result }; return NULL; }
static bool mock_ds_write(const char *p, const safe_format_t *f, const void *d, bool k)
{ (void)p; (void)f; (void)d; (void)k; return false; }
static void mock_ds_remove(const char *p) { (void)p; }
static safe_name_t mock_ds_name(const char *p, long *o) { (void)p; (void)o; return SAFE_NAME_ABSENT; }
static void mock_ds_release(void *p) { free(p); }

static void test_part_doodle_store(const bb_resident_exports *exp)
{
 static const bb_doodle_store_io dsio = {
  .root_dir = mock_ds_root, .family_blocked = mock_ds_blocked,
  .dir_open = mock_ds_dir_open, .dir_next = mock_ds_dir_next, .dir_close = mock_ds_dir_close,
  .safe_load = mock_ds_load, .safe_write = mock_ds_write, .safe_remove = mock_ds_remove,
  .safe_name = mock_ds_name, .safe_release = mock_ds_release, .candidates = mock_ds_candidates,
 };
 exp->doodle_store->bind(&dsio);
 exp->doodle_store->set_memory(NULL, NULL);
 void *blk = exp->doodle_store->alloc(16);
 assert(blk != NULL);
 exp->doodle_store->release_block(blk);
 doodle_t d;
 exp->doodle->init(&d, "test-page");
 char dp[SAFE_PATH_CAP];
 assert(exp->doodle_store->path(dp, sizeof(dp), "test-page"));
 mock_ds_result = SAFE_UNREADABLE;
 assert(!exp->doodle_store->load(&d, "test-page") && d.blocked);
 assert(!exp->doodle_store->save(&d));
 mock_ds_result = SAFE_ABSENT;
 assert(!exp->doodle_store->load(&d, "test-page"));
 assert(exp->doodle_store->save(&d));
 exp->doodle_store->index_scan();
 assert(exp->doodle_store->index_count() == 0);
 assert(!exp->doodle_store->index_maybe("test-page"));
 exp->doodle_store->index_note("test-page", true);
 assert(exp->doodle_store->index_maybe("test-page"));
 assert(exp->doodle_store->clear_all() == 0);
 exp->doodle_store->index_free();
}
