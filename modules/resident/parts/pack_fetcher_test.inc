#include "datapack_module.h"

static unsigned mock_pack_checks;
static unsigned mock_pack_defaults;
static void mock_pack_set_packs(unsigned current, unsigned previous) { assert(!current && !previous); }

static bool no_pack_space(unsigned *cluster, unsigned long long *bytes)
{
 (void)cluster; (void)bytes;
 mock_pack_checks++;
 return false;
}

static int mock_pack_dir(const char *path, mode_t mode) { (void)path; (void)mode; return 0; }
static int mock_pack_unlink(const char *path) { (void)path; return 0; }
static int mock_pack_stat(const char *path, struct stat *out) { (void)path; (void)out; return 0; }
static FILE *mock_pack_open(const char *path, const char *mode) { (void)path; (void)mode; return NULL; }
static FILE *mock_pack_save(const char *path) { (void)path; return NULL; }
static bool mock_pack_clear(const char *path, bool (*stop)(void)) { (void)path; (void)stop; return true; }
static bool mock_pack_read(const char *path, dp_manifest *out) { (void)path; (void)out; return false; }
static void mock_pack_discard(game_preset_pack *pack) { assert(!pack); }
static void mock_pack_log(const char *fmt, ...) { (void)fmt; }
static long long mock_pack_millis(void) { return 1000; }
static time_t mock_pack_time(time_t *out) { assert(!out); return 1; }
static unsigned mock_pack_version(void) { return 1; }
static void mock_pack_init_presets(const char *builtin, const char *sd)
{
 assert(builtin && sd);
 mock_pack_defaults++;
}

static void test_part_pack_fetcher(const bb_resident_exports *exp)
{
 static const struct bb_datapack_io io = {
  .error = m_errno, .card_space = no_pack_space, .now_ms = mock_pack_millis,
  .time = mock_pack_time, .malloc = malloc, .calloc = calloc, .free = free, .log_printf = mock_pack_log,
  .fopen = mock_pack_open, .stat = mock_pack_stat, .mkdir = mock_pack_dir, .unlink = mock_pack_unlink,
  .bb_app_data_version = mock_pack_version, .safe_recover = m_recover, .safe_begin = mock_pack_save,
  .dp_clear = mock_pack_clear, .dp_read = mock_pack_read, .bb_cheatdb_set_packs = mock_pack_set_packs,
  .game_presets_init = mock_pack_init_presets, .game_presets_discard = mock_pack_discard,
 };
 exp->datapack->init(&io, false);
 assert(exp->datapack->check_status() == DP_CHECK_WAITING);
 assert(mock_pack_defaults == 1 && exp->datapack->due());
 exp->datapack->work(NULL, NULL);
 assert(mock_pack_checks == 1 && !exp->datapack->due());
 exp->datapack->poll();
 exp->datapack->pause_validation();
 assert(!exp->datapack->due());
}
