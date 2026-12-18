/* Host unit tests for the boot-loaded resident module (modules/resident/menu_runtime.c)
 * and typed import/export table validation (include/breadbox/resident_module.h).
 * GPL-2.0-or-later. */
#include <assert.h>
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#include "bb_paths.h"
#include "bb_state_disk.h"
#include "resident_module.h"

extern unsigned bb_resident_module_entry(const bb_overlay_imports *imports, void *arg);

static const uint8_t MOCK_APP_ID[BB_CORE_BLOB_ID_BYTES] = {
 0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80,
 0x91, 0xa2, 0xb3, 0xc4, 0xd5, 0xe6, 0xf7, 0x08,
};

static bool mock_quarantined;
static bool mock_in_emu;
static bool mock_svchax;
static bool mock_fail_commit;
static bool mock_fail_publish;
static bool mock_fail_release;
static bool mock_nonexec_fail;
static unsigned mock_selftest_commits;
static unsigned mock_stub_calls;
static bool mock_stub_faults;
static unsigned mock_load_calls;
static unsigned mock_entry_calls;
static unsigned mock_release_calls;
static char mock_logs[16][160];
static unsigned mock_log_count;
static unsigned char mock_slot_buf[BB_OVERLAY_PAGE_BYTES];
static const char *mock_fopen_pack_path;

static void reset_mocks(void)
{
 mock_quarantined = false;
 mock_in_emu = false;
 mock_svchax = true;
 mock_fail_commit = false;
 mock_fail_publish = false;
 mock_fail_release = false;
 mock_nonexec_fail = false;
 mock_selftest_commits = 0;
 mock_stub_calls = 0;
 mock_stub_faults = false;
 mock_load_calls = 0;
 mock_entry_calls = 0;
 mock_release_calls = 0;
 mock_log_count = 0;
 mock_fopen_pack_path = NULL;
 memset(mock_logs, 0, sizeof(mock_logs));
}

static bool m_quarantined(void) { return mock_quarantined; }
static void m_quarantine(void) { mock_quarantined = true; }
static bool m_in_emu(void) { return mock_in_emu; }
static bool m_has_svchax(void) { return mock_svchax; }

static void *m_commit(uint32_t base, size_t span)
{
 (void)base; (void)span;
 mock_selftest_commits++;
 return mock_fail_commit ? NULL : mock_slot_buf;
}

/* The first-use self-test's stub call: the published page holds one ARM "bx lr" and is called once. */
bool mod_host_stub_runs(void *memory)
{
 uint32_t word;
 memcpy(&word, memory, sizeof(word));
 assert(memory == mock_slot_buf && word == 0xE12FFF1Eu);
 mock_stub_calls++;
 return !mock_stub_faults;
}

static bool m_publish(uint32_t base, size_t code_bytes)
{
 (void)base; (void)code_bytes;
 return !mock_fail_publish;
}

static bool m_release(uint32_t base, size_t span)
{
 (void)base; (void)span;
 mock_release_calls++;
 return !mock_fail_release;
}

static unsigned mock_overlay_entry(const bb_overlay_imports *imp, void *arg)
{
 (void)imp;
 mock_entry_calls++;
 unsigned *arg_val = arg;
 return arg_val ? *arg_val : 1u;
}

static bb_overlay_status m_load_path(const char *path, const bb_fixed_image_spec *spec,
                                     bb_fixed_loaded *out)
{
 mock_load_calls++;
 assert(strcmp(path, "romfs:/overlays/credits.bbo") == 0);
 assert(spec->base == BB_OVERLAY_BASE);
 assert(spec->slot_limit == BB_OVERLAY_SLOT_BYTES);
 assert(spec->app_id == MOCK_APP_ID);
 out->entry = (uintptr_t)mock_overlay_entry;
 out->slot_bytes = 2u * BB_OVERLAY_PAGE_BYTES;
 out->code_bytes = BB_OVERLAY_PAGE_BYTES;
 return BB_OVERLAY_OK;
}

static int m_query_memory(uint32_t addr, uint32_t *base, uint32_t *size,
                          uint32_t *state, uint32_t *perm)
{
 *base = addr;
 *size = 2u * BB_OVERLAY_PAGE_BYTES;
 *state = 0u; /* MEMSTATE_FREE */
 *perm = mock_nonexec_fail ? 4u : 0u;
 return 0;
}

static int m_format(char *dst, size_t cap, const char *fmt, ...)
{
 va_list ap;
 va_start(ap, fmt);
 int n = vsnprintf(dst, cap, fmt, ap);
 va_end(ap);
 return n;
}

static void m_log_line(const char *line)
{
 if(mock_log_count < 16u) {
  snprintf(mock_logs[mock_log_count], sizeof(mock_logs[0]), "%s", line);
  mock_log_count++;
 }
}

static void *m_tls(void) { return NULL; }
static void m_set_exc(void *h, void *s, uintptr_t d) { (void)h; (void)s; (void)d; }
static FILE *m_fopen(const char *p, const char *mode)
{
 if (mock_fopen_pack_path && p && strncmp(p, BBP_DATA_CURRENT_DIR "/cheats-", sizeof(BBP_DATA_CURRENT_DIR "/cheats-") - 1) == 0)
  return fopen(mock_fopen_pack_path, mode);
 return fopen(p, mode);
}
static char mock_cht_buf[4096];
static uint32_t mock_cht_len;
static bool mock_cht_exists;
static unsigned mock_cht_resets, mock_cht_sets;
static void mock_cht_reset(void) { mock_cht_resets++; }
static void mock_cht_set(unsigned idx, bool on, const char *code) { (void)idx; if (on && code && *code) mock_cht_sets++; }
static int *m_errno(void) { return &errno; }
static bool m_make_folders(bbp_kind k, const bbp_game *g, bool stop)
{
 (void)k; (void)g; (void)stop;
 return true;
}
static int m_path(char *out, size_t cap, bbp_kind k, const bbp_game *g, unsigned n, const char *arg)
{
 (void)k; (void)g; (void)n; (void)arg;
 return snprintf(out, cap, "/mock/testgame.cht");
}
static void m_recover(const char *path) { (void)path; }
static safe_text_result_t m_prepare(const char *path, size_t max)
{
 (void)path; (void)max;
 return 0;
}
static FILE *m_text_open(const char *path, size_t max)
{
 (void)path; (void)max;
 if (!mock_cht_exists) { errno = ENOENT; return NULL; }
 FILE *f = tmpfile();
 assert(f && fwrite(mock_cht_buf, 1, mock_cht_len, f) == mock_cht_len);
 rewind(f);
 return f;
}
static FILE *m_begin(const char *path) { (void)path; return tmpfile(); }
static bool m_finish(FILE *f, const char *path, bool ok)
{
 (void)path;
 if (ok) {
  rewind(f);
  mock_cht_len = (uint32_t)fread(mock_cht_buf, 1, sizeof(mock_cht_buf), f);
  mock_cht_exists = !ferror(f);
 }
 fclose(f);
 return ok && mock_cht_exists;
}
static int m_remove(const char *path)
{
 (void)path;
 mock_cht_len = 0;
 mock_cht_exists = false;
 return 0;
}
static const bb_room2_cheat_io mock_cheat_io = {
 .error = m_errno, .fopen = m_fopen, .fread = fread, .fseek = fseek,
 .ftell = ftell, .fclose = fclose, .fgetc = fgetc, .fgets = fgets,
 .ferror = ferror, .feof = feof, .toupper = toupper, .fileno = fileno, .fstat = fstat,
 .fprintf = fprintf, .fputs = fputs, .fwrite = fwrite, .mkdir = mkdir,
 .strdup = strdup, .strncpy = strncpy, .strpbrk = strpbrk, .remove = m_remove,
 .bsearch = bsearch, .qsort = qsort, .snprintf = snprintf, .sscanf = sscanf,
 .crc32 = crc32, .uncompress = uncompress, .bbp_make_folders = m_make_folders,
 .bbp_path = m_path, .safe_begin = m_begin, .safe_finish = m_finish,
 .safe_recover = m_recover, .safe_text_open = m_text_open, .safe_text_recover_prepare = m_prepare,
};

static struct {
 bb_state_header header;
 unsigned char image[16];
} pin_state;
static unsigned char pin_ram[sizeof(pin_state.image)], pin_backup[sizeof(pin_state.image)];
static const bb_save_ops *pin_session;
static uint32_t pin_durable;
static unsigned pin_flushes, pin_ring_writes;
static bool pin_can_flush, pin_can_write, pin_exists, pin_accept_state;

static void *m_pin_safe_load(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info)
{
 assert(!strcmp(path, "/mock/old.state") && fmt && skip == 0);
 info->bytes = sizeof(pin_state);
 return &pin_state.header;
}

static bool m_pin_history_add(const char *key, hist_kind_t kind, const char *ext, const void *data, size_t n)
{
 assert(!strcmp(key, "game") && !strcmp(ext, ".sav") && n == sizeof(pin_backup));
 if (kind == HIST_CARD_PIN) {
  if (!pin_can_write) return false;
  memcpy(pin_backup, data, n);
  pin_exists = true;
 } else {
  assert(kind == HIST_SAVE);
  pin_ring_writes++;
 }
 return true;
}

static bool m_pin_has_pin(const char *key, const void *data, size_t n)
{
 assert(!strcmp(key, "game") && n == sizeof(pin_backup));
 return pin_exists && !memcmp(pin_backup, data, n);
}

static bool m_pin_flush(void)
{
 pin_flushes++;
 if (!pin_can_flush) return false;
 pin_durable = (uint32_t)crc32(0, pin_ram, sizeof(pin_ram));
 return true;
}

static uint32_t m_pin_durable(void) { return pin_durable; }
static const bb_save_ops *m_pin_session(void) { return pin_session; }
static void m_pin_set_session(const bb_save_ops *ops) { pin_session = ops; }
static bool m_pin_battery(void **p, size_t *n) { *p = pin_ram; *n = sizeof(pin_ram); return true; }
static bb_state_result m_pin_load(const void *p, size_t n, bool keep)
{
 assert(p == pin_state.image && n == 0 && !keep);
 return pin_accept_state ? BB_STATE_OK : BB_STATE_OTHER;
}

static bb_resident_imports make_imports(uint32_t flags)
{
 bb_resident_imports t = {
  .abi = BB_RESIDENT_MODULE_ABI,
  .size = sizeof(t),
  .app_id = MOCK_APP_ID,
  .write_data_to_stack = 1u,
  .loader_quarantined = m_quarantined,
  .loader_quarantine = m_quarantine,
  .loader_in_emulator = m_in_emu,
  .has_svchax = m_has_svchax,
  .slot_commit = m_commit,
  .slot_publish = m_publish,
  .slot_release = m_release,
  .image_load_path = m_load_path,
  .query_memory = m_query_memory,
  .alloc = malloc,
  .realloc_fn = realloc,
  .dealloc = free,
  .format = m_format,
  .log_line = m_log_line,
  .tls_ptr = m_tls,
  .set_exception_handler = m_set_exc,
  .cosf_fn = cosf,
  .sinf_fn = sinf,
  .expf_fn = expf,
  .room2_cheat_io = &mock_cheat_io,
  .pin_safe_load = m_pin_safe_load,
  .pin_history_add = m_pin_history_add,
  .pin_history_has_pin = m_pin_has_pin,
  .pin_save_flush = m_pin_flush,
  .pin_durable_crc = m_pin_durable,
  .pin_session_ops = m_pin_session,
  .pin_set_session_ops = m_pin_set_session,
  .flags = flags,
 };
 return t;
}

static void fill_sim_ptrs(void *dst, size_t bytes, uintptr_t *next_addr)
{
 assert(bytes % sizeof(uintptr_t) == 0);
 unsigned char *p = dst;
 for(size_t off = 0; off < bytes; off += sizeof(uintptr_t)) {
  uintptr_t v = *next_addr;
  memcpy(p + off, &v, sizeof(v));
  *next_addr += 0x20u;
 }
}

#include "resident_parts_host_tests.h"

static void test_abi_and_export_validation(void)
{
 reset_mocks();
 bb_resident_imports tbl = make_imports(0u);
 bb_overlay_imports imp = {BB_RESIDENT_MODULE_ABI, sizeof(tbl), &tbl};
 bb_resident_exports exp = {.size = sizeof(exp)};

 /* Reject bad ABI, wrong import size, wrong export size, missing import callback */
 bb_overlay_imports bad_abi = {BB_RESIDENT_MODULE_ABI + 1u, sizeof(tbl), &tbl};
 assert(bb_resident_module_entry(&bad_abi, &exp) == 0u);

 bb_overlay_imports bad_sz = {BB_RESIDENT_MODULE_ABI, sizeof(tbl) - 4u, &tbl};
 assert(bb_resident_module_entry(&bad_sz, &exp) == 0u);

 bb_resident_exports bad_exp = {.size = sizeof(exp) - 4u};
 assert(bb_resident_module_entry(&imp, &bad_exp) == 0u);

 bb_resident_imports missing_fn = tbl;
 missing_fn.log_line = NULL;
 bb_overlay_imports missing_imp = {BB_RESIDENT_MODULE_ABI, sizeof(missing_fn), &missing_fn};
 assert(bb_resident_module_entry(&missing_imp, &exp) == 0u);

 /* Valid init populates typed export table and passes validation */
 exp = (bb_resident_exports){.size = sizeof(exp)};
 assert(bb_resident_module_entry(&imp, &exp) == 1u);
 assert(bb_resident_exports_valid(&exp, 0u, 0u, 0u));
 assert(exp.selftest_state() == BB_RESIDENT_SELFTEST_PENDING);
 run_resident_part_tests(&exp);

 /* Validate range & NULL checks on simulated 3DS fixed-VA export pointers */
 bb_resident_exports sim = {
  .abi = BB_RESIDENT_MODULE_ABI,
  .size = sizeof(sim),
  .menu_overlay_available = (bool (*)(void))(uintptr_t)(BB_RESIDENT_MODULE_BASE + 0x100u),
  .menu_overlay_call = (bb_overlay_status (*)(const char *, uint32_t, const bb_overlay_imports *, void *, unsigned *))(uintptr_t)(BB_RESIDENT_MODULE_BASE + 0x140u),
  .selftest_state = (unsigned (*)(void))(uintptr_t)(BB_RESIDENT_MODULE_BASE + 0x180u),
  .ensure_ready = (bool (*)(bool *))(uintptr_t)(BB_RESIDENT_MODULE_BASE + 0x1c0u),
 };
 uintptr_t sim_addr = BB_RESIDENT_MODULE_BASE + 0x200u;
#include "resident_parts_host_sim.h"

 /* Export pointer outside [base+64, base+code_bytes) rejected */
 bb_resident_exports oob = sim;
 oob.spine_paper = (const bb_spine_paper_api *)(uintptr_t)(BB_OVERLAY_BASE + 0x100u);
 assert(!bb_resident_exports_valid(&oob, BB_RESIDENT_MODULE_BASE, 4096u, 8192u));

 bb_resident_exports wrong_abi = sim;
 wrong_abi.abi = 99u;
 assert(!bb_resident_exports_valid(&wrong_abi, 0u, 0u, 0u));
}

static void test_layer2_runtime_and_logs(void)
{
 reset_mocks();
 bb_resident_imports tbl = make_imports(0u);
 bb_overlay_imports imp = {BB_RESIDENT_MODULE_ABI, sizeof(tbl), &tbl};
 bb_resident_exports exp = {.size = sizeof(exp)};
 assert(bb_resident_module_entry(&imp, &exp) == 1u);

 assert(exp.menu_overlay_available());
 assert(exp.selftest_state() == BB_RESIDENT_SELFTEST_PENDING);

 int dummy_table = 1;
 bb_overlay_imports ov_imp = {1u, 20u, &dummy_table};
 unsigned arg = 1u, res = 0u;

 /* Open #1: runs self-test once (caught), logs open + release nonexec=1 */
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res) == BB_OVERLAY_OK);
 assert(res == 1u && mock_selftest_commits == 1u && mock_stub_calls == 1u && mock_entry_calls == 1u);
 assert(mock_release_calls == 2u);   /* the stub's page, then the overlay's slot */
 assert(exp.selftest_state() == BB_RESIDENT_SELFTEST_PASSED);
 assert(mock_log_count == 2u);
 assert(strstr(mock_logs[0], "open name=credits tag=1 pages=2 selftest=ran result=1") != NULL);
 assert(strstr(mock_logs[1], "release name=credits slot freed nonexec=1") != NULL);

 /* Open #2 and #3: self-test cached, no extra self-test commit */
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res) == BB_OVERLAY_OK);
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res) == BB_OVERLAY_OK);
 assert(mock_selftest_commits == 1u && mock_stub_calls == 1u && mock_entry_calls == 3u && mock_log_count == 6u);
 assert(strstr(mock_logs[2], "selftest=cached result=1") != NULL);
 assert(strstr(mock_logs[3], "slot freed nonexec=1") != NULL);
 assert(strstr(mock_logs[4], "selftest=cached result=1") != NULL);
 assert(strstr(mock_logs[5], "slot freed nonexec=1") != NULL);

 /* Non-exec check failure quarantines loader */
 mock_nonexec_fail = true;
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res)
        == BB_OVERLAY_RELEASE_FAILED);
 assert(!exp.menu_overlay_available());
 assert(strstr(mock_logs[7], "slot freed nonexec=0") != NULL);
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res)
        == BB_OVERLAY_QUARANTINED);
}

static void test_stub_that_cannot_run(void)
{
 /* The slot published but its code does not run: the page is released, overlays quarantine, the app goes on. */
 reset_mocks();
 mock_stub_faults = true;
 bb_resident_imports tbl = make_imports(0u);
 bb_overlay_imports imp = {BB_RESIDENT_MODULE_ABI, sizeof(tbl), &tbl};
 bb_resident_exports exp = {.size = sizeof(exp)};
 assert(bb_resident_module_entry(&imp, &exp) == 1u);
 int dummy_table = 1;
 bb_overlay_imports ov_imp = {1u, 20u, &dummy_table};
 unsigned arg = 1u, res = 0u;
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res) == BB_OVERLAY_UNAVAILABLE);
 assert(mock_stub_calls == 1u && mock_release_calls == 1u && mock_entry_calls == 0u && mock_load_calls == 0u);
 assert(!exp.menu_overlay_available());
 assert(strstr(mock_logs[0], "first-use self-test failed") != NULL);
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res) == BB_OVERLAY_QUARANTINED);
 assert(mock_stub_calls == 1u);

 /* A page that cannot be published is never called. */
 reset_mocks();
 mock_fail_publish = true;
 tbl = make_imports(0u);
 exp = (bb_resident_exports){.size = sizeof(exp)};
 assert(bb_resident_module_entry(&imp, &exp) == 1u);
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, &arg, &res) == BB_OVERLAY_UNAVAILABLE);
 assert(mock_stub_calls == 0u && mock_release_calls == 1u);
}

static void test_emulator_policy(void)
{
 /* Ordinary build in emulator: resident module boots, transient overlays quarantine cleanly */
 reset_mocks();
 mock_in_emu = true;
 mock_svchax = false;
 bb_resident_imports tbl = make_imports(0u);
 bb_overlay_imports imp = {BB_RESIDENT_MODULE_ABI, sizeof(tbl), &tbl};
 bb_resident_exports exp = {.size = sizeof(exp)};
 assert(bb_resident_module_entry(&imp, &exp) == 1u);

 int dummy_table = 1;
 bb_overlay_imports ov_imp = {1u, 20u, &dummy_table};
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, NULL, NULL)
        == BB_OVERLAY_UNAVAILABLE);
 assert(!exp.menu_overlay_available());
 assert(mock_selftest_commits == 0u);

 /* Test build in emulator (BB_RESIDENT_FLAG_ALLOW_EMU_OVERLAYS): overlays run */
 reset_mocks();
 mock_in_emu = true;
 mock_svchax = false;
 tbl = make_imports(BB_RESIDENT_FLAG_ALLOW_EMU_OVERLAYS);
 exp = (bb_resident_exports){.size = sizeof(exp)};
 assert(bb_resident_module_entry(&imp, &exp) == 1u);
 unsigned res = 0u;
 assert(exp.menu_overlay_call("credits", BB_OVERLAY_TAG_CREDITS, &ov_imp, NULL, &res)
        == BB_OVERLAY_OK);
 assert(res == 1u && mock_selftest_commits == 0u);
}

int main(void)
{
 test_abi_and_export_validation();
 test_layer2_runtime_and_logs();
 test_stub_that_cannot_run();
 test_emulator_policy();
 printf("resident-module host tests PASS\n");
 return 0;
}
