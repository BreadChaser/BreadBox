/* Host tests for the fixed-slot menu overlay loader, credits overlay entry,
 * failure/quarantine paths, and paused-core intactness checks. GPL-2.0-or-later. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "credits_overlay.h"
#include "menu_overlay.h"
#include "page_turn.h"

extern unsigned bb_credits_overlay_entry(const bb_overlay_imports *imports, void *arg);

static const uint8_t APP_ID[BB_CORE_BLOB_ID_BYTES] = {
 0x10, 0x22, 0x34, 0x46, 0x58, 0x6a, 0x7c, 0x8e,
 0x91, 0xa3, 0xb5, 0xc7, 0xd9, 0xeb, 0xfd, 0x05,
};

static const uint8_t OTHER_APP_ID[BB_CORE_BLOB_ID_BYTES] = {
 0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10,
 0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
};

static const uint8_t ZERO_APP_ID[BB_CORE_BLOB_ID_BYTES] = {0};

typedef struct {
 unsigned (*add)(unsigned, unsigned);
} math_imports;

static unsigned host_add(unsigned a, unsigned b) { return a + b; }

static unsigned host_entry_ok(const bb_overlay_imports *imports, void *arg)
{
 const math_imports *m = imports->table;
 unsigned *out = arg;
 unsigned v = m->add(19u, 23u);
 if(out)
  *out = v;
 return v;
}

typedef struct {
 const unsigned char *data;
 size_t len;
 size_t pos;
 bool append_extra;
 size_t truncate_at;
} mem_reader;

static size_t read_mem(void *ctx, void *dst, size_t bytes)
{
 mem_reader *r = ctx;
 size_t avail = r->pos < r->len ? r->len - r->pos : 0;
 if(r->truncate_at && r->pos + bytes > r->truncate_at) {
  size_t rem = r->pos < r->truncate_at ? r->truncate_at - r->pos : 0;
  if(rem < avail)
   avail = rem;
 }
 size_t n = bytes < avail ? bytes : avail;
 if(n) {
  memcpy(dst, r->data + r->pos, n);
  r->pos += n;
  return n;
 }
 if(r->append_extra && bytes == 1u) {
  *(unsigned char *)dst = 0xAAu;
  r->append_extra = false;
  return 1u;
 }
 return 0u;
}

static uint32_t seal_image(unsigned char *buf, size_t file_bytes)
{
 bb_overlay_header h;
 memcpy(&h, buf, sizeof(h));
 h.crc = 0;
 memcpy(buf, &h, sizeof(h));
 uint32_t crc = bb_core_blob_crc(0, buf, file_bytes);
 h.crc = crc;
 memcpy(buf, &h, sizeof(h));
 return crc;
}

static bb_overlay_header make_header(uint32_t base, uint32_t file_bytes, uint32_t mem_bytes,
                                     uint32_t text_end, uint32_t entry)
{
 bb_overlay_header h = {
  .magic = BB_OVERLAY_MAGIC,
  .format = BB_OVERLAY_FORMAT,
  .flags = 0u,
  .abi = 1u,
  .import_bytes = (uint32_t)sizeof(math_imports),
  .tag = BB_OVERLAY_TAG_TEST,
  .base = base,
  .file_bytes = file_bytes,
  .mem_bytes = mem_bytes,
  .entry = entry,
  .text_end = text_end,
  .crc = 0u,
 };
 memcpy(h.app_id, APP_ID, sizeof(APP_ID));
 return h;
}

static void test_header_matrix(void)
{
 const uint32_t base = BB_OVERLAY_BASE;
 const uint32_t fsz = 256u;
 const uint32_t msz = 512u;
 const uint32_t tend = base + 128u;
 const uint32_t entry = base + (uint32_t)sizeof(bb_overlay_header);
 const uint32_t imp = (uint32_t)sizeof(math_imports);

 bb_overlay_header good = make_header(base, fsz, msz, tend, entry);
 assert(bb_overlay_check_header(&good, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_OK);

 /* The resident caller leaves the trailing home/in-game field unspecified. */
 bb_fixed_image_spec transient = {base, BB_OVERLAY_SLOT_BYTES, good.tag,
                                  good.abi, imp, APP_ID, 0xdeadbeefu};
 assert(bb_fixed_check_header(&good, fsz, &transient) == BB_OVERLAY_OK);
 bb_overlay_header flagged = good;
 flagged.flags = transient.defines_hash;
 assert(bb_fixed_check_header(&flagged, fsz, &transient) == BB_OVERLAY_FORMAT_ERROR);

 /* Null / short */
 assert(bb_overlay_check_header(NULL, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_IO);
 assert(bb_overlay_check_header(&good, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, NULL) == BB_OVERLAY_IO);
 assert(bb_overlay_check_header(&good, sizeof(good) - 1u, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_IO);

 /* Format / magic / flags */
 bb_overlay_header bad = good;
 bad.magic ^= 1u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_FORMAT_ERROR);
 bad = good; bad.format = 2u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_FORMAT_ERROR);
 bad = good; bad.flags = 1u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_FORMAT_ERROR);

 /* ABI / import_bytes */
 bad = good; bad.abi = 2u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_ABI_ERROR);
 bad = good; bad.import_bytes = imp + 4u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_ABI_ERROR);
 assert(bb_overlay_check_header(&good, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, 0u, APP_ID) == BB_OVERLAY_ABI_ERROR);

 /* Tag & App ID */
 bad = good; bad.tag = BB_OVERLAY_TAG_CREDITS;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_TAG);
 assert(bb_overlay_check_header(&good, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, ZERO_APP_ID) == BB_OVERLAY_APP);
 assert(bb_overlay_check_header(&good, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, OTHER_APP_ID) == BB_OVERLAY_APP);
 bad = good; memcpy(bad.app_id, ZERO_APP_ID, sizeof(ZERO_APP_ID));
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_APP);

 /* Range / bounds / alignment */
 assert(bb_overlay_check_header(&good, fsz, base + 4u, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 assert(bb_overlay_check_header(&good, fsz, base, BB_OVERLAY_PAGE_BYTES - 1u,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 assert(bb_overlay_check_header(&good, fsz, base, BB_FIXED_VA_MAX_BYTES + BB_OVERLAY_PAGE_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.base = base + BB_OVERLAY_PAGE_BYTES;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.file_bytes = fsz + 4u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.file_bytes = (uint32_t)sizeof(good);
 assert(bb_overlay_check_header(&bad, sizeof(good), base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.mem_bytes = fsz - 4u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.mem_bytes = BB_OVERLAY_SLOT_BYTES + 4u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.text_end = base + (uint32_t)sizeof(good);
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.text_end = base + fsz + 4u;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.entry = base;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.entry = tend;
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.entry = entry + 2u; /* misaligned ARM entry */
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.text_end = tend - 1u; bad.entry = (tend - 2u) | 1u; /* Thumb entry with only 1 byte left */
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_RANGE);
 bad = good; bad.entry = (tend - 2u) | 1u; /* Valid Thumb entry */
 assert(bb_overlay_check_header(&bad, fsz, base, BB_OVERLAY_SLOT_BYTES,
                                BB_OVERLAY_TAG_TEST, 1u, imp, APP_ID) == BB_OVERLAY_OK);
}

static void test_read_and_crc(void)
{
 enum { FSZ = 256, MSZ = 512 };
 unsigned char img[FSZ];
 unsigned char arena[MSZ];
 memset(img, 0x5A, sizeof(img));
 bb_overlay_header h = make_header(BB_OVERLAY_BASE, FSZ, MSZ, BB_OVERLAY_BASE + 128u,
                                   BB_OVERLAY_BASE + (uint32_t)sizeof(bb_overlay_header));
 memcpy(img, &h, sizeof(h));
 uint32_t crc = seal_image(img, FSZ);

 /* Valid image: BSS tail zeroed and header returned with original CRC */
 memset(arena, 0xCC, sizeof(arena));
 mem_reader r = {.data = img, .len = FSZ};
 bb_overlay_header out = {0};
 assert(bb_overlay_read(read_mem, &r, FSZ, arena, BB_OVERLAY_BASE, BB_OVERLAY_SLOT_BYTES,
                        BB_OVERLAY_TAG_TEST, 1u, (uint32_t)sizeof(math_imports),
                        APP_ID, &out) == BB_OVERLAY_OK);
 assert(out.crc == crc);
 for(size_t i = FSZ; i < MSZ; i++)
  assert(arena[i] == 0);

 /* Truncated payload: BB_OVERLAY_IO and arena zeroed */
 memset(arena, 0xCC, sizeof(arena));
 r = (mem_reader){.data = img, .len = FSZ, .truncate_at = FSZ - 8u};
 assert(bb_overlay_read(read_mem, &r, FSZ, arena, BB_OVERLAY_BASE, BB_OVERLAY_SLOT_BYTES,
                        BB_OVERLAY_TAG_TEST, 1u, (uint32_t)sizeof(math_imports),
                        APP_ID, NULL) == BB_OVERLAY_IO);
 for(size_t i = 0; i < MSZ; i++)
  assert(arena[i] == 0);

 /* Trailing byte beyond file_bytes: BB_OVERLAY_IO and arena zeroed */
 memset(arena, 0xCC, sizeof(arena));
 r = (mem_reader){.data = img, .len = FSZ, .append_extra = true};
 assert(bb_overlay_read(read_mem, &r, FSZ, arena, BB_OVERLAY_BASE, BB_OVERLAY_SLOT_BYTES,
                        BB_OVERLAY_TAG_TEST, 1u, (uint32_t)sizeof(math_imports),
                        APP_ID, NULL) == BB_OVERLAY_IO);
 for(size_t i = 0; i < MSZ; i++)
  assert(arena[i] == 0);

 /* Payload bit flip: BB_OVERLAY_CRC and arena zeroed */
 unsigned char bad[FSZ];
 memcpy(bad, img, FSZ);
 bad[FSZ - 1u] ^= 0x01u;
 memset(arena, 0xCC, sizeof(arena));
 r = (mem_reader){.data = bad, .len = FSZ};
 assert(bb_overlay_read(read_mem, &r, FSZ, arena, BB_OVERLAY_BASE, BB_OVERLAY_SLOT_BYTES,
                        BB_OVERLAY_TAG_TEST, 1u, (uint32_t)sizeof(math_imports),
                        APP_ID, NULL) == BB_OVERLAY_CRC);
 for(size_t i = 0; i < MSZ; i++)
  assert(arena[i] == 0);

 /* Header bit flip (flags unchanged, CRC changed): BB_OVERLAY_CRC */
 memcpy(bad, img, FSZ);
 bad[offsetof(bb_overlay_header, crc)] ^= 0x80u;
 r = (mem_reader){.data = bad, .len = FSZ};
 assert(bb_overlay_read(read_mem, &r, FSZ, arena, BB_OVERLAY_BASE, BB_OVERLAY_SLOT_BYTES,
                        BB_OVERLAY_TAG_TEST, 1u, (uint32_t)sizeof(math_imports),
                        APP_ID, NULL) == BB_OVERLAY_CRC);
}

typedef struct {
 unsigned char mem[BB_OVERLAY_PAGE_BYTES];
 bool committed;
 bool fail_commit;
 bool fail_protect;
 bool fail_publish;
 bool fail_release;
 unsigned commit_calls;
 unsigned protect_calls;
 unsigned publish_calls;
 unsigned release_calls;
 size_t last_code_bytes;
} fake_slot;

static void *fake_commit(void *ctx, size_t bytes)
{
 fake_slot *s = ctx;
 s->commit_calls++;
 if(s->fail_commit || bytes > sizeof(s->mem))
  return NULL;
 s->committed = true;
 memset(s->mem, 0xEE, bytes);
 return s->mem;
}

static bool fake_protect(void *ctx, void *memory, size_t code_bytes)
{
 fake_slot *s = ctx;
 s->protect_calls++;
 s->last_code_bytes = code_bytes;
 assert(memory == s->mem);
 return !s->fail_protect;
}

static bool fake_publish(void *ctx, void *memory, size_t code_bytes)
{
 fake_slot *s = ctx;
 s->publish_calls++;
 assert(memory == s->mem && code_bytes == s->last_code_bytes);
 return !s->fail_publish;
}

static bool fake_release(void *ctx, void *memory, size_t slot_bytes)
{
 fake_slot *s = ctx;
 s->release_calls++;
 assert(memory == s->mem && slot_bytes <= sizeof(s->mem));
 s->committed = false;
 return !s->fail_release;
}

static const bb_overlay_slot_ops FAKE_OPS = {
 .commit = fake_commit,
 .protect = fake_protect,
 .publish = fake_publish,
 .release = fake_release,
};

static void test_runtime_failure_paths(void)
{
 enum { FSZ = 256, MSZ = 512 };
 unsigned char img[FSZ];
 memset(img, 0x33, sizeof(img));
 bb_overlay_header h = make_header(BB_OVERLAY_BASE, FSZ, MSZ, BB_OVERLAY_BASE + 128u,
                                   BB_OVERLAY_BASE + (uint32_t)sizeof(bb_overlay_header));
 memcpy(img, &h, sizeof(h));
 seal_image(img, FSZ);

 math_imports tbl = {.add = host_add};
 bb_overlay_imports imp = {.abi = 1u, .size = sizeof(tbl), .table = &tbl};
 fake_slot slot = {0};
 mem_reader r = {.data = img, .len = FSZ};

 /* Bad args -> UNAVAILABLE without touching slot */
 assert(bb_overlay_run(NULL, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                       BB_OVERLAY_BASE, BB_OVERLAY_TAG_TEST, APP_ID, &imp, NULL, NULL)
        == BB_OVERLAY_UNAVAILABLE);
 assert(bb_overlay_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES + 4u,
                       BB_OVERLAY_BASE, BB_OVERLAY_TAG_TEST, APP_ID, &imp, NULL, NULL)
        == BB_OVERLAY_UNAVAILABLE);
 assert(slot.commit_calls == 0);

 /* Commit fails -> UNAVAILABLE, release not called */
 slot = (fake_slot){.fail_commit = true};
 r = (mem_reader){.data = img, .len = FSZ};
 assert(bb_overlay_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                       BB_OVERLAY_BASE, BB_OVERLAY_TAG_TEST, APP_ID, &imp, NULL, NULL)
        == BB_OVERLAY_UNAVAILABLE);
 assert(slot.commit_calls == 1 && slot.release_calls == 0);

 /* Protect fails -> UNAVAILABLE, release IS called */
 slot = (fake_slot){.fail_protect = true};
 r = (mem_reader){.data = img, .len = FSZ};
 assert(bb_overlay_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                       BB_OVERLAY_BASE, BB_OVERLAY_TAG_TEST, APP_ID, &imp, NULL, NULL)
        == BB_OVERLAY_UNAVAILABLE);
 assert(slot.commit_calls == 1 && slot.protect_calls == 1 &&
        slot.publish_calls == 0 && slot.release_calls == 1 && !slot.committed);

 /* Publish fails -> UNAVAILABLE, release IS called */
 slot = (fake_slot){.fail_publish = true};
 r = (mem_reader){.data = img, .len = FSZ};
 assert(bb_overlay_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                       BB_OVERLAY_BASE, BB_OVERLAY_TAG_TEST, APP_ID, &imp, NULL, NULL)
        == BB_OVERLAY_UNAVAILABLE);
 assert(slot.publish_calls == 1 && slot.release_calls == 1 && !slot.committed);

 /* Validation failure (wrong tag) -> BB_OVERLAY_TAG, protect/publish skipped, release called */
 slot = (fake_slot){0};
 r = (mem_reader){.data = img, .len = FSZ};
 assert(bb_overlay_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                       BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID, &imp, NULL, NULL)
        == BB_OVERLAY_TAG);
 assert(slot.commit_calls == 1 && slot.protect_calls == 0 && slot.release_calls == 1);

 /* Release fails after validation error -> BB_OVERLAY_RELEASE_FAILED */
 slot = (fake_slot){.fail_release = true};
 r = (mem_reader){.data = img, .len = FSZ};
 assert(bb_overlay_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                       BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID, &imp, NULL, NULL)
        == BB_OVERLAY_RELEASE_FAILED);
 assert(slot.release_calls == 1);
}

/* Host credits_overlay.c full functional test */
typedef struct {
 unsigned routes[64];
 unsigned route_n;
 unsigned pages_seen;
 bool script[64];
 unsigned script_len;
 unsigned script_pos;
 unsigned apt_fail_after;
 char first_body[256];
 char last_title[64];
} credits_harness;

static credits_harness *g_ch;

static void ch_navigate(unsigned route)
{
 assert(g_ch->route_n < 64u);
 g_ch->routes[g_ch->route_n++] = route;
}

static bool ch_confirm(const char *title, const char *body,
                       const char *a_label, const char *b_label, bool destructive)
{
 assert(title && title[0] && body && body[0]);
 assert(a_label && b_label && !destructive);
 if(g_ch->pages_seen == 0)
  snprintf(g_ch->first_body, sizeof(g_ch->first_body), "%s", body);
 snprintf(g_ch->last_title, sizeof(g_ch->last_title), "%s", title);
 g_ch->pages_seen++;
 if(g_ch->script_pos < g_ch->script_len)
  return g_ch->script[g_ch->script_pos++];
 return true;
}

static bool ch_apt(void)
{
 if(g_ch->apt_fail_after && g_ch->pages_seen >= g_ch->apt_fail_after)
  return false;
 return true;
}

static const char *ch_version(void) { return "0.9.6-test"; }

static void test_credits_overlay_entry(void)
{
 const bb_credits_imports tbl = {
  .page_navigate = ch_navigate,
  .confirm_page = ch_confirm,
  .apt_main_loop = ch_apt,
  .app_version = ch_version,
  .format = snprintf,
 };
 const bb_overlay_imports imp = {
  .abi = BB_CREDITS_OVERLAY_ABI,
  .size = sizeof(tbl),
  .table = &tbl,
 };

 /* Full 13-page Credits walk with a Back step on page 2 then Next to end */
 credits_harness h = {0};
 g_ch = &h;
 bool walk[] = {
  true,  /* 1 -> 2 */
  false, /* 2 -> 1 */
  true, true, true, true, true, true, true, true, true, true, true, true, /* 1..13 */
  true,  /* Done on 13 */
 };
 memcpy(h.script, walk, sizeof(walk));
 h.script_len = (unsigned)(sizeof(walk) / sizeof(walk[0]));
 bb_credits_args args = {.mode = BB_CREDITS_MODE_CREDITS};
 assert(bb_credits_overlay_entry(&imp, &args) == 1u);
 assert(h.pages_seen == 15u);
 assert(strstr(h.first_body, "BreadBox 0.9.6-test") != NULL);
 assert(strcmp(h.last_title, "About / Credits 13/13") == 0);
 assert(h.routes[0] == PAGE_HELP_OPEN);
 assert(h.routes[1] == PAGE_HELP_NEXT);
 assert(h.routes[2] == PAGE_HELP_PREV);
 assert(h.routes[h.route_n - 1u] == PAGE_HELP_BACK);

 /* Full 2-page Install Help walk */
 h = (credits_harness){0};
 g_ch = &h;
 h.script[0] = true; h.script[1] = true; h.script_len = 2u;
 args.mode = BB_CREDITS_MODE_INSTALL;
 assert(bb_credits_overlay_entry(&imp, &args) == 1u);
 assert(h.pages_seen == 2u);
 assert(strcmp(h.last_title, "How to install 2/2") == 0);
 assert(h.routes[0] == PAGE_HELP_OPEN && h.routes[1] == PAGE_HELP_NEXT &&
        h.routes[2] == PAGE_HELP_BACK);

 /* HOME > Close stops immediately without PAGE_HELP_BACK */
 h = (credits_harness){.apt_fail_after = 1u};
 g_ch = &h;
 args.mode = BB_CREDITS_MODE_CREDITS;
 assert(bb_credits_overlay_entry(&imp, &args) == 0u);
 assert(h.pages_seen == 1u && h.route_n == 1u && h.routes[0] == PAGE_HELP_OPEN);

 /* Bad ABI / size / NULL arg refused cleanly */
 bb_overlay_imports bad = imp;
 bad.abi = 99u;
 assert(bb_credits_overlay_entry(&bad, &args) == 0u);
 bad = imp; bad.size = 4u;
 assert(bb_credits_overlay_entry(&bad, &args) == 0u);
 assert(bb_credits_overlay_entry(&imp, NULL) == 0u);
}

/* Paused-core intactness and mutation detection tests */
typedef struct {
 unsigned char arena[256];
 uint32_t jit[16];
 unsigned char state[128];
 size_t state_len;
 bool fail_snapshot;
 bool mutate_arena;
 bool mutate_jit;
 bool mutate_state;
 bool mutate_state_len;
 unsigned calls;
} paused_mock;

static bool mock_snapshot(void *ctx, uint32_t *arena_crc, uint32_t *jit_crc,
                          uint32_t *state_crc, size_t *state_bytes)
{
 paused_mock *m = ctx;
 m->calls++;
 if(m->calls == 2u) {
  if(m->mutate_arena) m->arena[17] ^= 0x01u;
  if(m->mutate_jit) m->jit[5] ^= 0x10u;
  if(m->mutate_state) m->state[33] ^= 0x80u;
  if(m->mutate_state_len) m->state_len -= 4u;
 }
 if(m->fail_snapshot)
  return false;
 *arena_crc = bb_core_blob_crc(0, m->arena, sizeof(m->arena));
 *jit_crc = bb_core_blob_crc(0, (const unsigned char *)m->jit, sizeof(m->jit));
 *state_crc = bb_core_blob_crc(0, m->state, m->state_len);
 *state_bytes = m->state_len;
 return true;
}

static void test_paused_core_intactness(void)
{
 enum { FSZ = 256, MSZ = 512 };
 unsigned char img[FSZ];
 memset(img, 0x77, sizeof(img));
 bb_overlay_header h = make_header(BB_OVERLAY_BASE, FSZ, MSZ, BB_OVERLAY_BASE + 128u,
                                   BB_OVERLAY_BASE + (uint32_t)sizeof(bb_overlay_header));
 memcpy(img, &h, sizeof(h));
 seal_image(img, FSZ);

 math_imports tbl = {.add = host_add};
 bb_overlay_imports imp = {.abi = 1u, .size = sizeof(tbl), .table = &tbl};
 fake_slot slot = {0};
 paused_mock pm = {.state_len = sizeof(pm.state)};
 for(size_t i = 0; i < sizeof(pm.arena); i++) pm.arena[i] = (unsigned char)i;
 for(size_t i = 0; i < 16u; i++) pm.jit[i] = 0x1000u + (uint32_t)i;
 for(size_t i = 0; i < sizeof(pm.state); i++) pm.state[i] = (unsigned char)(0xA0u ^ i);

 bb_overlay_paused_probe probe = {mock_snapshot, &pm};
 bb_overlay_paused_result res = {0};

 /* Clean refusal under paused core: intact == true */
 mem_reader r = {.data = img, .len = FSZ};
 assert(bb_overlay_paused_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                              BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID,
                              &imp, NULL, &probe, &res));
 assert(res.status == BB_OVERLAY_TAG && res.snapshot_ok && res.arena_unchanged &&
        res.jit_unchanged && res.state_unchanged && res.state_bytes == sizeof(pm.state));

 /* Negative: arena mutation caught */
 pm.calls = 0; pm.mutate_arena = true;
 r = (mem_reader){.data = img, .len = FSZ};
 assert(!bb_overlay_paused_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                               BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID,
                               &imp, NULL, &probe, &res));
 assert(res.snapshot_ok && !res.arena_unchanged && res.jit_unchanged && res.state_unchanged);
 pm.mutate_arena = false;

 /* Negative: JIT mutation caught */
 pm.calls = 0; pm.mutate_jit = true;
 r = (mem_reader){.data = img, .len = FSZ};
 assert(!bb_overlay_paused_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                               BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID,
                               &imp, NULL, &probe, &res));
 assert(res.snapshot_ok && res.arena_unchanged && !res.jit_unchanged && res.state_unchanged);
 pm.mutate_jit = false;

 /* Negative: state byte mutation caught */
 pm.calls = 0; pm.mutate_state = true;
 r = (mem_reader){.data = img, .len = FSZ};
 assert(!bb_overlay_paused_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                               BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID,
                               &imp, NULL, &probe, &res));
 assert(res.snapshot_ok && res.arena_unchanged && res.jit_unchanged && !res.state_unchanged);
 pm.mutate_state = false;

 /* Negative: state size change caught */
 pm.calls = 0; pm.mutate_state_len = true;
 r = (mem_reader){.data = img, .len = FSZ};
 assert(!bb_overlay_paused_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                               BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID,
                               &imp, NULL, &probe, &res));
 assert(res.snapshot_ok && !res.state_unchanged);
 pm.mutate_state_len = false;

 /* Negative: snapshot failure caught */
 pm.calls = 0; pm.fail_snapshot = true;
 r = (mem_reader){.data = img, .len = FSZ};
 assert(!bb_overlay_paused_run(&FAKE_OPS, &slot, read_mem, &r, FSZ, BB_OVERLAY_PAGE_BYTES,
                               BB_OVERLAY_BASE, BB_OVERLAY_TAG_CREDITS, APP_ID,
                               &imp, NULL, &probe, &res));
 assert(!res.snapshot_ok && !res.arena_unchanged && !res.jit_unchanged && !res.state_unchanged);
}

typedef struct {
 unsigned char *buf;
 size_t cap;
 uint32_t last_base;
 size_t last_slot;
 size_t last_code;
 bool committed;
 bool fail_commit;
 bool fail_publish;
 bool fail_release;
 unsigned commit_calls;
 unsigned publish_calls;
 unsigned release_calls;
} fixed_mock_slot;

static void *fm_commit(void *ctx, uint32_t base, size_t slot_bytes)
{
 fixed_mock_slot *s = ctx;
 s->commit_calls++;
 if(s->fail_commit || slot_bytes > s->cap)
  return NULL;
 s->last_base = base;
 s->last_slot = slot_bytes;
 s->committed = true;
 memset(s->buf, 0xDD, slot_bytes);
 return s->buf;
}

static bool fm_publish(void *ctx, uint32_t base, size_t code_bytes)
{
 fixed_mock_slot *s = ctx;
 s->publish_calls++;
 assert(base == s->last_base && code_bytes <= s->last_slot);
 s->last_code = code_bytes;
 return !s->fail_publish;
}

static bool fm_release(void *ctx, uint32_t base, size_t slot_bytes)
{
 fixed_mock_slot *s = ctx;
 s->release_calls++;
 assert(base == s->last_base && slot_bytes == s->last_slot);
 s->committed = false;
 return !s->fail_release;
}

static void test_fixed_loader_persistent_and_transient(void)
{
 /* Boot-loaded resident module at BB_RESIDENT_MODULE_BASE (0x0d100000), > 64 KiB cap */
 enum { MOD_FILE = 80 * 1024, MOD_MEM = 128 * 1024 };
 unsigned char *img = calloc(1, MOD_FILE);
 unsigned char *mem = calloc(1, MOD_MEM);
 assert(img && mem);
 memset(img, 0x42, MOD_FILE);
 bb_overlay_header h = make_header(BB_RESIDENT_MODULE_BASE, MOD_FILE, MOD_MEM,
                                   BB_RESIDENT_MODULE_BASE + 68u * 1024u,
                                   BB_RESIDENT_MODULE_BASE + (uint32_t)sizeof(bb_overlay_header));
 h.tag = BB_OVERLAY_TAG_RESIDENT;
 memcpy(img, &h, sizeof(h));
 seal_image(img, MOD_FILE);

 const bb_fixed_slot_ops ops = {fm_commit, fm_publish, fm_release};
 const bb_fixed_image_spec mod_spec = {
  .base = BB_RESIDENT_MODULE_BASE,
  .slot_limit = BB_RESIDENT_MODULE_MAX_BYTES,
  .tag = BB_OVERLAY_TAG_RESIDENT,
  .abi = 1u,
  .import_bytes = (uint32_t)sizeof(math_imports),
  .app_id = APP_ID,
 };

 /* 1. Persistent boot load succeeds, leaves slot mapped (never released), zeroes BSS */
 fixed_mock_slot slot = {.buf = mem, .cap = MOD_MEM};
 mem_reader r = {.data = img, .len = MOD_FILE};
 bb_fixed_loaded loaded = {0};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &r, MOD_FILE, &mod_spec, &loaded)
        == BB_OVERLAY_OK);
 assert(slot.committed && slot.commit_calls == 1u && slot.publish_calls == 1u &&
        slot.release_calls == 0u);
 assert(slot.last_base == BB_RESIDENT_MODULE_BASE);
 assert(loaded.entry == h.entry && loaded.slot_bytes == MOD_MEM &&
        loaded.code_bytes == 68u * 1024u);
 for(size_t i = MOD_FILE; i < MOD_MEM; i++)
  assert(mem[i] == 0);

 /* 2. Same > 64 KiB image is refused under menu overlay 64 KiB limit before commit */
 bb_fixed_image_spec ov_spec = mod_spec;
 ov_spec.slot_limit = BB_OVERLAY_SLOT_BYTES;
 slot = (fixed_mock_slot){.buf = mem, .cap = MOD_MEM};
 r = (mem_reader){.data = img, .len = MOD_FILE};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &r, MOD_FILE, &ov_spec, &loaded)
        == BB_OVERLAY_IO);
 assert(slot.commit_calls == 0u && slot.release_calls == 0u);

 /* 3. Bad header (wrong tag) fails BEFORE commit */
 bb_fixed_image_spec bad_tag = mod_spec;
 bad_tag.tag = BB_OVERLAY_TAG_CREDITS;
 slot = (fixed_mock_slot){.buf = mem, .cap = MOD_MEM};
 r = (mem_reader){.data = img, .len = MOD_FILE};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &r, MOD_FILE, &bad_tag, &loaded)
        == BB_OVERLAY_TAG);
 assert(slot.commit_calls == 0u && slot.release_calls == 0u);

 /* 4. Publish failure rolls back via release */
 slot = (fixed_mock_slot){.buf = mem, .cap = MOD_MEM, .fail_publish = true};
 r = (mem_reader){.data = img, .len = MOD_FILE};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &r, MOD_FILE, &mod_spec, &loaded)
        == BB_OVERLAY_UNAVAILABLE);
 assert(!slot.committed && slot.commit_calls == 1u && slot.publish_calls == 1u &&
        slot.release_calls == 1u);

 /* 5. Payload CRC failure rolls back; if release fails returns BB_OVERLAY_RELEASE_FAILED */
 img[MOD_FILE - 1u] ^= 0xFFu;
 slot = (fixed_mock_slot){.buf = mem, .cap = MOD_MEM};
 r = (mem_reader){.data = img, .len = MOD_FILE};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &r, MOD_FILE, &mod_spec, &loaded)
        == BB_OVERLAY_CRC);
 assert(!slot.committed && slot.release_calls == 1u);

 slot = (fixed_mock_slot){.buf = mem, .cap = MOD_MEM, .fail_release = true};
 r = (mem_reader){.data = img, .len = MOD_FILE};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &r, MOD_FILE, &mod_spec, &loaded)
        == BB_OVERLAY_RELEASE_FAILED);
 assert(slot.release_calls == 1u);

 free(img);
 free(mem);
}

int main(void)
{
 (void)host_entry_ok;
 test_header_matrix();
 test_read_and_crc();
 test_runtime_failure_paths();
 test_fixed_loader_persistent_and_transient();
 test_credits_overlay_entry();
 test_paused_core_intactness();
 printf("menu-overlay host tests PASS\n");
 return 0;
}
