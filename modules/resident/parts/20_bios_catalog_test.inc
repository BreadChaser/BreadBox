static void *mock_bios_dir_open(const char *p) { (void)p; errno = ENOENT; return NULL; }
static const char *mock_bios_dir_next(void *d, int *e) { (void)d; *e = 0; return NULL; }
static int mock_bios_dir_close(void *d) { (void)d; return 0; }
static int mock_bios_stat(const char *p, uint32_t *s, uint32_t *m) { (void)p; (void)s; (void)m; return 0; }
static int mock_bios_scope(const char *p, bool (*fn)(FILE *, void *), void *d)
{ (void)p; (void)fn; (void)d; return 0; }
static uint64_t mock_bios_ms(void) { return 100; }
static unsigned mock_bios_gba_sz(const char *n, uint32_t s) { (void)n; (void)s; return 0; }
static bool mock_bios_gba_cls(const uint8_t *h, size_t hl, uint32_t c, bb_bios_entry *o)
{ (void)h; (void)hl; (void)c; (void)o; return false; }

static void test_part_bios_catalog(const bb_resident_exports *exp)
{
 static const bb_bios_io io = {
  .dir_open = mock_bios_dir_open, .dir_next = mock_bios_dir_next, .dir_close = mock_bios_dir_close,
  .stat_reg = mock_bios_stat, .scope_read_file = mock_bios_scope, .scan_ms = mock_bios_ms,
  .io_gba_image_size = mock_bios_gba_sz, .io_gba_classify = mock_bios_gba_cls,
 };
 exp->bios_catalog->bind(&io);
 exp->bios_catalog->settings_begin();
 exp->bios_catalog->refresh(NULL);
 assert(!strcmp(exp->bios_catalog->label(BB_BIOS_PS1, BB_BIOS_AUTOMATIC), "Automatic"));
 unsigned cursor = 0; bool incomplete;
 assert(!exp->bios_catalog->next(BB_BIOS_PS1, &cursor, &incomplete) && !incomplete);
 int v = -1;
 assert(exp->bios_catalog->from_text("auto", &v) && v == BB_BIOS_AUTOMATIC);
 char hex[9];
 assert(!strcmp(exp->bios_catalog->to_text(BB_BIOS_BUILTIN, hex), "HLE"));
 assert(exp->bios_catalog->resolve(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, BB_BIOS_REGION_US) == NULL);
 assert(exp->bios_catalog->resolve_other(BB_BIOS_PS1, BB_BIOS_AUTOMATIC, BB_BIOS_REGION_US, NULL) == NULL);
 exp->bios_catalog->recheck_file(0x12345678u);
 exp->bios_catalog->validate_gba("gba_bios.bin");
 assert(exp->bios_catalog->prepare_launch(BB_BIOS_PS1, BB_BIOS_AUTOMATIC));
 exp->bios_catalog->forget();
}
