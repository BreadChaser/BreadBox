static FILE *mock_boxart_open(const char *path, const char *mode) { (void)path; (void)mode; return NULL; }
static void mock_boxart_note(size_t bytes) { (void)bytes; }
static void mock_boxart_lists_full(const char *what, int cap, size_t bytes) { (void)what; (void)cap; (void)bytes; }
static void test_part_boxart(const bb_resident_exports *exp)
{
 static const bb_boxart_io io = {
  .fopen = mock_boxart_open, .safe_recover = m_recover, .snprintf = snprintf,
  .free = free, .malloc = malloc, .boot_alloc = malloc, .realloc = realloc, .lists_full = mock_boxart_lists_full, .strdup = strdup,
  .fclose = fclose, .fgetc = fgetc, .fgets = fgets, .fprintf = fprintf,
  .fread = fread, .fseek = fseek, .ftell = ftell, .strcspn = strcspn, .strtol = strtol,
  .safe_begin = m_begin, .safe_finish = m_finish, .safe_worker_note = mock_boxart_note,
 };
 const char *key = "Spyro (USA)";
 char serial[10], title[BOXART_NAME], names[BOXART_MAX_CANDIDATES][BOXART_NAME];
 uint32_t a, b;
 long size, mtime;
 exp->boxart->bind(NULL);
 assert(!exp->boxart->disc_serial("missing.bin", serial));
 const bb_boxart_io incomplete = {.fopen = mock_boxart_open};
 exp->boxart->bind(&incomplete);
 assert(!exp->boxart->misses_save("missing.txt", "fixture"));
 assert(exp->boxart->candidates("missing.txt", "missing.idx", key, NULL, names, BOXART_MAX_CANDIDATES) == 0);
 exp->boxart->bind(&io);
 assert(exp->boxart->serial_norm("SLUS-00694", serial));
 assert(exp->boxart->serial_from_cnf("BOOT = cdrom:\\SLUS_006.94;1", serial));
 assert(!exp->boxart->disc_serial("missing.bin", serial));
 exp->boxart->title_key(key, title, sizeof title);
 assert(!strcmp(title, "spyro"));
 exp->boxart->sanitize(key, title, sizeof title);
 assert(!strcmp(title, key));
 assert(!exp->boxart->name_known("missing.txt", key));
 assert(exp->boxart->candidates("missing.txt", "missing.idx", key, NULL, names, BOXART_MAX_CANDIDATES) == 1);
 exp->boxart->misses_load("missing.txt", "fixture");
 assert(exp->boxart->lists_boot());
 assert(exp->boxart->misses_save("missing.txt", "fixture"));
 exp->boxart->miss_add(key, 100);
 assert(exp->boxart->miss_known(key, 101));
 exp->boxart->miss_remove(key);
 assert(!exp->boxart->miss_known(key, 101));
 exp->boxart->misses_clear();
 exp->boxart->stat_set(key, 1, 2);
 assert(exp->boxart->stat_get(key, &a, &b) && a == 1 && b == 2);
 exp->boxart->user_set(key, 3, 4);
 assert(exp->boxart->user_get(key, &size, &mtime) && size == 3 && mtime == 4);
 exp->boxart->user_clear(key);
 exp->boxart->misses_free();
}
