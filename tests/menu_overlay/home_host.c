/* Host unit tests for Home-only (0x0d200000, HOM1, 1 MiB) and in-game loadable
 * (0x0d300000, ING1, 256 KiB cap) image header/loader/export validation and poison words.
 * GPL-2.0-or-later. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ingame_image.h"

typedef struct {
 const unsigned char *data;
 size_t len;
 size_t pos;
} mem_reader;

static size_t read_mem(void *ctx, void *dst, size_t bytes)
{
 mem_reader *r = ctx;
 size_t avail = r->pos < r->len ? r->len - r->pos : 0;
 size_t n = bytes < avail ? bytes : avail;
 if(n) {
  memcpy(dst, r->data + r->pos, n);
  r->pos += n;
 }
 return n;
}

typedef struct {
 unsigned char *buf;
 size_t span;
 bool published;
 bool released;
} fake_slot;

static void *slot_alloc(void *ctx, uint32_t base, size_t span)
{
 fake_slot *s = ctx;
 (void)base;
 s->buf = calloc(1, span);
 s->span = span;
 s->published = false;
 s->released = false;
 return s->buf;
}

static bool slot_publish(void *ctx, uint32_t base, size_t code_bytes)
{
 fake_slot *s = ctx;
 (void)base;
 (void)code_bytes;
 s->published = true;
 return true;
}

static bool slot_release(void *ctx, uint32_t base, size_t span)
{
 fake_slot *s = ctx;
 (void)base;
 if(s->buf && span == s->span) {
  uint32_t *w = (uint32_t *)s->buf;
  for(size_t i = 0; i < span / sizeof(uint32_t); i++)
   w[i] = BB_HOME_POISON_WORD;
  free(s->buf);
  s->buf = NULL;
 }
 s->released = true;
 return true;
}

static void seal_image(unsigned char *blob, size_t file_bytes)
{
 bb_overlay_header h;
 memcpy(&h, blob, sizeof(h));
 h.crc = 0;
 memcpy(blob, &h, sizeof(h));
 h.crc = bb_core_blob_crc(0, blob, file_bytes);
 memcpy(blob, &h, sizeof(h));
}

static void test_fixed_loader_home_and_ingame(void)
{
 static const uint8_t app_id[BB_CORE_BLOB_ID_BYTES] = {
  0x01, 0x23, 0x45, 0x67, 0x89, 0xab, 0xcd, 0xef,
  0xfe, 0xdc, 0xba, 0x98, 0x76, 0x54, 0x32, 0x10,
 };
 static const uint8_t other_id[BB_CORE_BLOB_ID_BYTES] = { 0xaa };
 const size_t file_bytes = 28672u; /* 7 pages */
 const size_t mem_bytes = 49152u;  /* 12 pages */
 unsigned char *blob = calloc(1, file_bytes);
 assert(blob);
 const uint32_t def_hash = 0x51a7c0deu;
 const bb_fixed_slot_ops ops = {
  .commit = slot_alloc,
  .publish = slot_publish,
  .release = slot_release,
 };

 /* 1. Home-only image ("HOM1", 0x0d200000, 1 MiB window). */
 bb_overlay_header h = {
  .magic = BB_OVERLAY_MAGIC,
  .format = BB_OVERLAY_FORMAT,
  .flags = def_hash,
  .abi = BB_HOME_IMAGE_ABI,
  .import_bytes = BB_HOME_IMAGE_IMPORT_BYTES,
  .tag = BB_OVERLAY_TAG_HOME,
  .base = BB_HOME_IMAGE_BASE,
  .file_bytes = (uint32_t)file_bytes,
  .mem_bytes = (uint32_t)mem_bytes,
  .entry = BB_HOME_IMAGE_BASE + (uint32_t)sizeof(bb_overlay_header),
  .text_end = BB_HOME_IMAGE_BASE + 24576u,
 };
 memcpy(h.app_id, app_id, sizeof(app_id));
 memcpy(blob, &h, sizeof(h));
 seal_image(blob, file_bytes);

 const bb_fixed_image_spec home_spec = {
  .base = BB_HOME_IMAGE_BASE,
  .slot_limit = BB_HOME_IMAGE_MAX_BYTES,
  .tag = BB_OVERLAY_TAG_HOME,
  .abi = BB_HOME_IMAGE_ABI,
  .import_bytes = BB_HOME_IMAGE_IMPORT_BYTES,
  .app_id = app_id,
  .defines_hash = def_hash,
 };

 fake_slot slot = {0};
 mem_reader rd = { .data = blob, .len = file_bytes, .pos = 0 };
 bb_fixed_loaded loaded = {0};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &home_spec, &loaded) == BB_OVERLAY_OK);
 assert(slot.published && loaded.slot_bytes == mem_bytes && loaded.code_bytes == 24576u);
 assert(ops.release(&slot, BB_HOME_IMAGE_BASE, loaded.slot_bytes));

 /* Home-only 1 MiB window accepts > 256 KiB (e.g. 512 KiB) and refuses > 1 MiB. */
 h.mem_bytes = 512u * 1024u;
 memcpy(blob, &h, sizeof(h));
 seal_image(blob, file_bytes);
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &home_spec, &loaded) == BB_OVERLAY_OK);
 assert(ops.release(&slot, BB_HOME_IMAGE_BASE, loaded.slot_bytes));

 h.mem_bytes = BB_HOME_IMAGE_MAX_BYTES + BB_OVERLAY_PAGE_BYTES;
 memcpy(blob, &h, sizeof(h));
 seal_image(blob, file_bytes);
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &home_spec, &loaded) == BB_OVERLAY_RANGE);

 /* Home-only image MUST refuse loading during gameplay. */
 assert(bb_home_image_allowed(false));
 assert(!bb_home_image_allowed(true));

 /* 2. In-game image ("ING1", 0x0d300000, hard 256 KiB cap). */
 bb_overlay_header ing = {
  .magic = BB_OVERLAY_MAGIC,
  .format = BB_OVERLAY_FORMAT,
  .flags = def_hash,
  .abi = BB_INGAME_IMAGE_ABI,
  .import_bytes = BB_INGAME_IMAGE_IMPORT_BYTES,
  .tag = BB_OVERLAY_TAG_INGAME,
  .base = BB_INGAME_IMAGE_BASE,
  .file_bytes = (uint32_t)file_bytes,
  .mem_bytes = (uint32_t)mem_bytes,
  .entry = BB_INGAME_IMAGE_BASE + (uint32_t)sizeof(bb_overlay_header),
  .text_end = BB_INGAME_IMAGE_BASE + 24576u,
 };
 memcpy(ing.app_id, app_id, sizeof(app_id));
 memcpy(blob, &ing, sizeof(ing));
 seal_image(blob, file_bytes);

 const bb_fixed_image_spec ingame_spec = {
  .base = BB_INGAME_IMAGE_BASE,
  .slot_limit = BB_INGAME_IMAGE_MAX_BYTES,
  .tag = BB_OVERLAY_TAG_INGAME,
  .abi = BB_INGAME_IMAGE_ABI,
  .import_bytes = BB_INGAME_IMAGE_IMPORT_BYTES,
  .app_id = app_id,
  .defines_hash = def_hash,
 };

 /* Valid ING1 loads, publishes, and poisons cleanly with ARM udf #0. */
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &ingame_spec, &loaded) == BB_OVERLAY_OK);
 assert(slot.published && loaded.slot_bytes == mem_bytes && loaded.code_bytes == 24576u);
 uint32_t *words = (uint32_t *)slot.buf;
 for(size_t i = 0; i < loaded.slot_bytes / sizeof(uint32_t); i++)
  words[i] = BB_HOME_POISON_WORD;
 assert(words[0] == 0xe7f000f0u && words[loaded.slot_bytes / 4u - 1u] == 0xe7f000f0u);
 assert(ops.release(&slot, BB_INGAME_IMAGE_BASE, loaded.slot_bytes));
 assert(slot.released && slot.buf == NULL);

 /* HOM1 tag rejected in ING1 slot (same ABI, wrong tag). */
 bb_fixed_image_spec wrong_tag_spec = home_spec;
 wrong_tag_spec.abi = BB_INGAME_IMAGE_ABI;
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &wrong_tag_spec, &loaded) == BB_OVERLAY_TAG);

 /* Tampered CRC rejected and slot released. */
 blob[100] ^= 0x55u;
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &ingame_spec, &loaded) == BB_OVERLAY_CRC);
 assert(slot.released && slot.buf == NULL);
 blob[100] ^= 0x55u;

 /* Wrong app_id rejected before alloc. */
 bb_fixed_image_spec bad_spec = ingame_spec;
 bad_spec.app_id = other_id;
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &bad_spec, &loaded) == BB_OVERLAY_APP);

 /* Define-set hash mismatch is refused with BB_OVERLAY_DEFINES and records got_defines_hash. */
 bb_fixed_image_spec other_def_spec = ingame_spec;
 other_def_spec.defines_hash = 0xdeadbeefu;
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 loaded = (bb_fixed_loaded){0};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &other_def_spec, &loaded) == BB_OVERLAY_DEFINES);
 assert(loaded.got_defines_hash == def_hash);
 ing.flags = 0u;
 memcpy(blob, &ing, sizeof(ing));
 seal_image(blob, file_bytes);
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 loaded = (bb_fixed_loaded){0};
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &ingame_spec, &loaded) == BB_OVERLAY_DEFINES);
 assert(loaded.got_defines_hash == 0u);
 ing.flags = def_hash;

 /* Hard 256 KiB cap accepted at cap, rejected one page over. */
 ing.mem_bytes = BB_INGAME_IMAGE_MAX_BYTES;
 memcpy(blob, &ing, sizeof(ing));
 seal_image(blob, file_bytes);
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &ingame_spec, &loaded) == BB_OVERLAY_OK);
 assert(loaded.slot_bytes == BB_INGAME_IMAGE_MAX_BYTES);
 assert(ops.release(&slot, BB_INGAME_IMAGE_BASE, loaded.slot_bytes));

 ing.mem_bytes = BB_INGAME_IMAGE_MAX_BYTES + BB_OVERLAY_PAGE_BYTES;
 memcpy(blob, &ing, sizeof(ing));
 seal_image(blob, file_bytes);
 rd = (mem_reader){ .data = blob, .len = file_bytes, .pos = 0 };
 assert(bb_fixed_load_image(&ops, &slot, read_mem, &rd, file_bytes, &ingame_spec, &loaded) == BB_OVERLAY_RANGE);

 free(blob);
}

int main(void)
{
 test_fixed_loader_home_and_ingame();

 const void *const ok_imports[] = { (const void *)(uintptr_t)0x00100100u, (const void *)(uintptr_t)0x00100200u };
 const void *const null_imports[] = { (const void *)(uintptr_t)0x00100100u, NULL };

 /* Home-only export table validation (HOM1 at 0x0d200000). */
 const uintptr_t hfn_ok = (uintptr_t)(BB_HOME_IMAGE_BASE + sizeof(bb_overlay_header) + 0x100u);
 bb_home_exports hexp;
 memset(&hexp, 0, sizeof(hexp));
 hexp.abi = BB_HOME_IMAGE_ABI;
 hexp.size = sizeof(hexp);
 hexp.import_table = ok_imports;
 hexp.import_count = 2u;
 hexp.release_resources = (void (*)(void))hfn_ok;
 hexp.save_persist = (void (*)(bb_home_persist *))hfn_ok;
 hexp.restore_persist = (void (*)(const bb_home_persist *))hfn_ok;
 hexp.welcome_boot = (void (*)(bool, unsigned))hfn_ok;
 hexp.welcome_boot_kinds = (unsigned (*)(void))hfn_ok;
 hexp.welcome_seen = (void (*)(void))hfn_ok;
 hexp.welcome_pages = (int (*)(unsigned))hfn_ok;
 hexp.welcome_step = (int (*)(int, int, unsigned))hfn_ok;
 hexp.welcome_games = (int (*)(int, const char *, char *, size_t, char *, char *, size_t, bb_welcome_measure, void *, float))hfn_ok;
 hexp.welcome_brought = (int (*)(char *, char *, size_t, unsigned, bb_welcome_measure, void *, float))hfn_ok;
 hexp.welcome_card_measure = (float (*)(const char *, void *))hfn_ok;
 hexp.welcome_card_width = (float (*)(void))hfn_ok;
 hexp.welcome_card_keys = (uint32_t (*)(const ui_button_t *, int, uint32_t))hfn_ok;
 hexp.welcome_card_draw = (void (*)(const void *, const ui_button_t *, int))hfn_ok;
 hexp.welcome_card_systems = (void (*)(void *))hfn_ok;
 hexp.whatsnew_boot = (void (*)(bool))hfn_ok;
 hexp.whatsnew_prepare = (void (*)(void))hfn_ok;
 hexp.whatsnew_exit = (void (*)(void))hfn_ok;
 hexp.whatsnew_open = (void (*)(void))hfn_ok;
 hexp.whatsnew_room = (void (*)(int, bool, void (*)(void (*)(void *))))hfn_ok;
 hexp.setup_draw_selected_cover = (void (*)(int))hfn_ok;
 hexp.home_boot_progress = (float (*)(void))hfn_ok;
 hexp.background_work_open = (void (*)(void (*)(void *), void *))hfn_ok;
 hexp.home_setup_frame = (bool (*)(bool *, bool *, void (*)(void (*)(void *))))hfn_ok;
 hexp.home_refresh_game_list = (bool (*)(void))hfn_ok;
 hexp.home_welcome_collection_poll = (void (*)(void))hfn_ok;
 hexp.credits_run = (void (*)(void))hfn_ok;
 hexp.install_help_run = (void (*)(void))hfn_ok;
 hexp.first_run_set_fresh = (void (*)(bool))hfn_ok;
 hexp.welcome_pending = (bool (*)(void))hfn_ok;
 hexp.first_run_browse = (bool (*)(bool))hfn_ok;
 hexp.first_run_hold = (bool (*)(bool))hfn_ok;
 hexp.home_run = (int (*)(bool, char *, size_t, void *))hfn_ok;
 hexp.home_empty_library_run = (int (*)(void))hfn_ok;
 hexp.home_empty_help = (const char *(*)(bool))hfn_ok;
 hexp.home_storage_frame = (void (*)(bool))hfn_ok;
 hexp.home_startup_picture = (void (*)(bool))hfn_ok;
 hexp.home_slow_banner = (void (*)(void))hfn_ok;
 hexp.home_release_cache = (bool (*)(void))hfn_ok;
 hexp.cont_request_refresh = (void (*)(void))hfn_ok;
 hexp.room_scene_file = (const void *(*)(void))hfn_ok;
 hexp.room_scene_camera_file = (const void *(*)(void))hfn_ok;
 hexp.room_scene_case_plan = (const void *(*)(void))hfn_ok;
 hexp.room_scene_set_path = (void (*)(const char *))hfn_ok;
 hexp.room_scene_path_differs = (bool (*)(const char *))hfn_ok;
 hexp.room_scene_open = (bool (*)(void))hfn_ok;
 hexp.room_scene_style = (bool (*)(const char *))hfn_ok;
 hexp.room_scene_release = (void (*)(void))hfn_ok;
 hexp.room_scene_exit = (void (*)(void))hfn_ok;
 hexp.room_scene_library = (void (*)(void))hfn_ok;
 hexp.room_scene_library_follow = (void (*)(bool))hfn_ok;
 hexp.room_scene_tv = (void (*)(const uint16_t *))hfn_ok;
 hexp.room_scene_tv_tex = (void (*)(void *, const void *))hfn_ok;
 hexp.room_scene_tv_poll = (void (*)(void))hfn_ok;
 hexp.room_scene_tv_upload = (void (*)(const uint16_t *, bool))hfn_ok;
 hexp.room_scene_picture_upload = (bool (*)(void *, const uint16_t *))hfn_ok;
 hexp.room_scene_picture_tex = (bool (*)(void *, const uint16_t *))hfn_ok;
 hexp.room_scene_draw = (void (*)(const void *, const void *, float))hfn_ok;
 hexp.room_scene_draw_library = (void (*)(const void *, float, const void *))hfn_ok;
 hexp.room_scene_hands_light = (void (*)(const float *, const float *))hfn_ok;
 hexp.room_scene_overlay_begin = (void (*)(void))hfn_ok;
 hexp.room_scene_overlay_end = (void (*)(void))hfn_ok;
 hexp.room_scene_anchor_screen = (bool (*)(const char *, float *, float *, float *))hfn_ok;
 hexp.room_camera = (void (*)(const void *, float, float *, float *, float *, float *))hfn_ok;
 hexp.room_case_plan_make = (void (*)(const void *, const void *, int, void *))hfn_ok;
 hexp.room_case_section = (bool (*)(const void *, int, void *))hfn_ok;
 hexp.room_case_sections = (int (*)(const void *))hfn_ok;
 hexp.room_anchor = (const float *(*)(const void *, const char *))hfn_ok;
 hexp.room_probe_light = (bool (*)(const void *, const float *, const float *, float *))hfn_ok;
 hexp.room_light_unit = (float (*)(const void *))hfn_ok;
 hexp.room_mix = (void (*)(const void *, const void *, float, void *))hfn_ok;
 hexp.room_section_pose = (void (*)(const void *, float, float, float, float, float, void *))hfn_ok;
 hexp.room_shelf_texture = (void (*)(uint16_t *))hfn_ok;
 hexp.room_wall_pose = (void (*)(const void *, int, float, void *))hfn_ok;
 hexp.room_view_go = (void (*)(void *, int))hfn_ok;
 hexp.room_view_back = (void (*)(void *))hfn_ok;
 hexp.room_view_step = (void (*)(void *, float))hfn_ok;
 hexp.hands_clip_for = (const void *(*)(const void *, const char *, int, bool))hfn_ok;
 hexp.hands_for_shelf = (void (*)(const void *, int, bool, const void *, void *))hfn_ok;
 hexp.hands_track_set = (void (*)(void *, const void *, float, float))hfn_ok;
 hexp.room_hands_camera = (bool (*)(const void *, float, float *, float *))hfn_ok;
 hexp.room_hands_case_warm = (bool (*)(const void *, uint64_t))hfn_ok;
 hexp.room_hands_draw = (float (*)(const void *, float, const float *, const float *, const void *))hfn_ok;
 hexp.room_hands_failed = (bool (*)(void))hfn_ok;
 hexp.room_hands_file = (const void *(*)(void))hfn_ok;
 hexp.room_hands_late = (bool (*)(void))hfn_ok;
 hexp.room_hands_late_clear = (void (*)(void))hfn_ok;
 hexp.room_hands_light = (void (*)(const float *))hfn_ok;
 hexp.room_hands_loaded = (bool (*)(void))hfn_ok;
 hexp.room_hands_open = (bool (*)(void))hfn_ok;
 hexp.room_hands_preload_step = (bool (*)(void))hfn_ok;
 hexp.room_hands_prepare_ms = (void (*)(float))hfn_ok;
 hexp.room_hands_pull = (void (*)(bool))hfn_ok;
 hexp.room_hands_release = (void (*)(void))hfn_ok;
 hexp.room_hands_set_late = (void (*)(void))hfn_ok;
 hexp.room_hands_use_track = (void (*)(const void *, float))hfn_ok;
 hexp.room_walls_open = (void (*)(const void *))hfn_ok;
 hexp.room_walls_release = (void (*)(void))hfn_ok;
 hexp.room_walls_restyle = (void (*)(const void *))hfn_ok;
 hexp.room_walls_frame = (void (*)(void))hfn_ok;
 hexp.room_walls_draw = (void (*)(int))hfn_ok;
 hexp.doodle_layer = (void (*)(float))hfn_ok;
 hexp.doodle_page_input = (uint32_t (*)(uint32_t, const char *, const void *))hfn_ok;
 hexp.doodle_page_next = (void (*)(void))hfn_ok;
 hexp.doodle_pencil_shown = (int (*)(void))hfn_ok;
 hexp.doodle_release = (void (*)(void))hfn_ok;
 hexp.doodle_release_menu = (void (*)(void))hfn_ok;
 hexp.doodle_load_wait = (void (*)(void))hfn_ok;
 hexp.doodle_cleared = (void (*)(void))hfn_ok;
 hexp.shelf_run = (int (*)(char *, size_t, unsigned *))hfn_ok;
 hexp.shelf_run_destination = (int (*)(char *, size_t, const void *, unsigned *))hfn_ok;
 hexp.shelf_played = (void (*)(const void *, const char *))hfn_ok;
 hexp.shelf_show = (void (*)(const void *, const char *))hfn_ok;
 hexp.shelf_release = (void (*)(void))hfn_ok;
 hexp.shelf_restore_request = (void (*)(void))hfn_ok;
 hexp.shelf_scene_prepare = (bool (*)(void))hfn_ok;
 hexp.shelf_scene_release = (void (*)(void))hfn_ok;
 hexp.shelf_scene_backdrop = (void (*)(bool))hfn_ok;
 hexp.shelf_scene_desk = (void (*)(void))hfn_ok;
 hexp.shelf_scene_in_room = (bool (*)(void))hfn_ok;
 hexp.shelf_scene_keep_colors = (int (*)(void *, int, const void **))hfn_ok;
 hexp.shelf_scene_library_targets = (void (*)(const void *))hfn_ok;
 hexp.list_look_backdrop = (void (*)(bool))hfn_ok;
 hexp.list_look_home_top = (void (*)(const void *))hfn_ok;
 hexp.list_look_home_bounds = (void (*)(const void *, int, int *))hfn_ok;
 hexp.list_look_library_targets = (void (*)(const void *))hfn_ok;
 hexp.list_look_release = (void (*)(void))hfn_ok;
 hexp.browser_run = (bool (*)(char *, size_t))hfn_ok;
 assert(bb_home_exports_valid(&hexp, BB_HOME_IMAGE_BASE, 64u * 1024u));
 /* Batch B5: Shelf & return state persist across save -> clear -> restore. */
 {
  const char sentinel_sys = 2;
  const char row_sys_a = 3, row_sys_b = 4;
  bb_home_persist persist;
  memset(&persist, 0, sizeof(persist));
  persist.valid = 1u;
  persist.shelf_view_level = 1;
  persist.shelf_view_row = 2;
  persist.shelf_view_hsel = 3;
  persist.shelf_view_sort = 1;
  persist.shelf_view_nrows = 2;
  persist.shelf_view_sel[2] = 7;
  persist.shelf_row_sys[0] = &row_sys_a;
  persist.shelf_row_sys[1] = &row_sys_b;
  persist.shelf_visit_shown = true;
  persist.shelf_visit_fresh = false;
  persist.shelf_visit_launched_here = true;
  persist.shelf_first_started = true;
  persist.shelf_played_sys = &sentinel_sys;
  persist.shelf_played_scans = 11u;
  snprintf(persist.shelf_played_path, sizeof(persist.shelf_played_path), "sdmc:/roms/test/Game.rom");
  persist.shelf_stats_sys = &sentinel_sys;
  snprintf(persist.shelf_stats_path, sizeof(persist.shelf_stats_path), "sdmc:/roms/test/Game.rom");
  persist.shelf_stats_stale = true;
  persist.shelf_launched_sys = &sentinel_sys;
  snprintf(persist.shelf_launched_path, sizeof(persist.shelf_launched_path), "sdmc:/roms/test/Game.rom");
  persist.shelf_nsel = 2;
  persist.shelf_sel_sys[1] = &sentinel_sys;
  persist.shelf_sel_box[1] = 4;
  persist.shelf_sel_clamped[1] = true;
  snprintf(persist.shelf_sel_key[1], sizeof(persist.shelf_sel_key[1]), "test-key-42");
  snprintf(persist.browser_back_sel, sizeof(persist.browser_back_sel), "Picked.rom");
  persist.sc_kept_saved = true;
  persist.sc_kept_nboxes = 18;
  persist.sc_kept_nrows = 2;
  persist.sc_kept_generation = 7u;
  persist.sc_kept_games = 0x1122334455667788ull;

  /* Active-call guard: refuse unmap/poison while trampoline is on the stack (e.g. shortcut sound capture). */
  assert(!bb_home_image_can_release(1u));
  assert(!bb_home_image_can_release(2u));
  assert(bb_home_image_can_release(0u));

  int level = 0, row = 0, hsel = 0, sort = 0, nrows = 0, sel2 = 0, nsel = 0, sel_box1 = 0, sc_nboxes = 0, sc_nrows = 0;
  bool shown = false, launched_here = false, started = false, stale = false, clamped1 = false, sc_saved = false;
  unsigned pscans = 0u, sc_gen = 0u;
  uint64_t sc_games = 0ull;
  const void *psys = NULL, *ssys = NULL, *lsys = NULL, *selsys1 = NULL, *rs0 = NULL, *rs1 = NULL;
  assert(level == 0 && !shown && !launched_here && psys == NULL);
  level = persist.shelf_view_level;
  row = persist.shelf_view_row;
  hsel = persist.shelf_view_hsel;
  sort = persist.shelf_view_sort;
  nrows = persist.shelf_view_nrows;
  sel2 = persist.shelf_view_sel[2];
  rs0 = persist.shelf_row_sys[0];
  rs1 = persist.shelf_row_sys[1];
  shown = persist.shelf_visit_shown;
  launched_here = persist.shelf_visit_launched_here;
  started = persist.shelf_first_started;
  psys = persist.shelf_played_sys;
  pscans = persist.shelf_played_scans;
  ssys = persist.shelf_stats_sys;
  stale = persist.shelf_stats_stale;
  lsys = persist.shelf_launched_sys;
  nsel = persist.shelf_nsel;
  selsys1 = persist.shelf_sel_sys[1];
  sel_box1 = persist.shelf_sel_box[1];
  clamped1 = persist.shelf_sel_clamped[1];
  sc_saved = persist.sc_kept_saved;
  sc_nboxes = persist.sc_kept_nboxes;
  sc_nrows = persist.sc_kept_nrows;
  sc_gen = persist.sc_kept_generation;
  sc_games = persist.sc_kept_games;
  assert(level == 1 && row == 2 && hsel == 3 && sort == 1 && nrows == 2 && sel2 == 7);
  assert(rs0 == &row_sys_a && rs1 == &row_sys_b);
  assert(shown && launched_here && started && stale && clamped1 && sc_saved);
  assert(psys == &sentinel_sys && ssys == &sentinel_sys && lsys == &sentinel_sys && selsys1 == &sentinel_sys);
  assert(pscans == 11u && nsel == 2 && sel_box1 == 4);
  assert(!strcmp(persist.shelf_sel_key[1], "test-key-42"));
  assert(!strcmp(persist.browser_back_sel, "Picked.rom"));
  assert(sc_nboxes == 18 && sc_nrows == 2 && sc_gen == 7u && sc_games == 0x1122334455667788ull);
 }
 /* Continue card & TV snapshot persist across save -> clear -> restore. */
 {
  typedef struct {
   bool cont_ok, picture, answered, same;
   uint32_t saved;
   int band;
   unsigned asked, key, slot, slots_seen, snap, shown, press_snap;
   const void *system;
   char path[BB_HOME_PERSIST_PATH_LEN];
   char save[BB_HOME_PERSIST_PATH_LEN];
   char title[BB_HOME_PERSIST_PATH_LEN];
  } fake_cont;
  const char sentinel_sys = 1;
  fake_cont live = {
   .cont_ok = true, .picture = true, .answered = true, .same = true,
   .saved = 1797793230u, .band = 16, .asked = 7u, .key = 0x12345678u,
   .slot = 2u, .slots_seen = 9u, .snap = 5u, .shown = 5u, .press_snap = 4u,
   .system = &sentinel_sys,
  };
  snprintf(live.path, sizeof(live.path), "sdmc:/roms/psx/Atlas.cue");
  snprintf(live.save, sizeof(live.save), "Atlas");
  snprintf(live.title, sizeof(live.title), "Atlas Test");
  bb_home_persist persist;
  memset(&persist, 0, sizeof(persist));
  persist.valid = 1u;
  persist.cont_ok = live.cont_ok;
  persist.cont_saved = live.saved;
  persist.cont_band = live.band;
  persist.cont_picture = live.picture;
  persist.cont_answered = live.answered;
  persist.cont_same = live.same;
  persist.cont_asked = live.asked;
  persist.cont_key = live.key;
  persist.cont_slot = live.slot;
  persist.cont_slots_seen = live.slots_seen;
  persist.cont_snap = live.snap;
  persist.cont_shown = live.shown;
  persist.cont_press_snap = live.press_snap;
  persist.cont_system = live.system;
  snprintf(persist.cont_path, sizeof(persist.cont_path), "%s", live.path);
  snprintf(persist.cont_save, sizeof(persist.cont_save), "%s", live.save);
  snprintf(persist.cont_title, sizeof(persist.cont_title), "%s", live.title);
  memset(&live, 0, sizeof(live)); /* simulates home.bbh unmap + poison */
  assert(!live.cont_ok && !live.picture && live.path[0] == '\0');
  live.cont_ok = persist.cont_ok;
  live.saved = persist.cont_saved;
  live.band = persist.cont_band;
  live.picture = persist.cont_picture;
  live.answered = persist.cont_answered;
  live.same = persist.cont_same;
  live.asked = persist.cont_asked;
  live.key = persist.cont_key;
  live.slot = persist.cont_slot;
  live.slots_seen = persist.cont_slots_seen;
  live.snap = persist.cont_snap;
  live.shown = persist.cont_shown;
  live.press_snap = persist.cont_press_snap;
  live.system = persist.cont_system;
  snprintf(live.path, sizeof(live.path), "%s", persist.cont_path);
  snprintf(live.save, sizeof(live.save), "%s", persist.cont_save);
  snprintf(live.title, sizeof(live.title), "%s", persist.cont_title);
  assert(live.cont_ok && live.picture && live.answered && live.same);
  assert(live.saved == 1797793230u && live.band == 16 && live.asked == 7u && live.key == 0x12345678u);
  assert(live.slot == 2u && live.slots_seen == 9u && live.snap == 5u && live.shown == 5u && live.press_snap == 4u);
  assert(live.system == &sentinel_sys);
  assert(!strcmp(live.path, "sdmc:/roms/psx/Atlas.cue") && !strcmp(live.save, "Atlas") && !strcmp(live.title, "Atlas Test"));
 }
 bb_home_exports hbad = hexp;
 hbad.import_table = null_imports;
 assert(!bb_home_exports_valid(&hbad, BB_HOME_IMAGE_BASE, 64u * 1024u));
 hbad = hexp;
 hbad.size = sizeof(hexp) - 4u;
 assert(!bb_home_exports_valid(&hbad, BB_HOME_IMAGE_BASE, 64u * 1024u));
 hbad = hexp;
 hbad.release_resources = NULL;
 assert(!bb_home_exports_valid(&hbad, BB_HOME_IMAGE_BASE, 64u * 1024u));
 hbad = hexp;
 hbad.room_scene_open = NULL;
 assert(!bb_home_exports_valid(&hbad, BB_HOME_IMAGE_BASE, 64u * 1024u));
 hbad = hexp;
 hbad.credits_run = (void (*)(void))(uintptr_t)(BB_INGAME_IMAGE_BASE + 0x100u);
 assert(!bb_home_exports_valid(&hbad, BB_HOME_IMAGE_BASE, 64u * 1024u));

 /* In-game export table validation (ING1 at 0x0d300000). */
 const uint32_t base = BB_INGAME_IMAGE_BASE;
 const size_t code_bytes = 64u * 1024u;
 const uintptr_t fn_ok = (uintptr_t)(base + sizeof(bb_overlay_header) + 0x100u);

 bb_ingame_exports exp;
 memset(&exp, 0, sizeof(exp));
 exp.abi = BB_INGAME_IMAGE_ABI;
 exp.size = sizeof(exp);
 exp.import_table = ok_imports;
 exp.import_count = 2u;
 exp.settings_run = (void (*)(const struct bb_system *, const bb_settings_context *, void (*)(void *), void *))fn_ok;
 exp.settings_room_run = (void (*)(const ui_destination *, void (*)(void)))fn_ok;
 exp.settings_game = (void (*)(const struct bb_system *, const char *, const char *, const char *, void (*)(void *), void *))fn_ok;
 exp.settings_ui_run = (bool (*)(bool, void (*)(void *)))fn_ok;
 exp.settings_source_name = (const char *(*)(bb_setting_source))fn_ok;
 exp.settings_child_top = (bool (*)(void))fn_ok;
 exp.settings_child_tag_visible = (bool (*)(void))fn_ok;
 exp.settings_ui_take_folders = (bool (*)(void))fn_ok;
 exp.settings_ui_hands_row = (bool (*)(void))fn_ok;
 exp.settings_ui_active = (bool (*)(void))fn_ok;
 exp.settings_ui_debug_capture = (bool (*)(void))fn_ok;
 exp.settings_ui_debug_key = (bool (*)(const char *))fn_ok;
 exp.options_action = (void (*)(const bb_profile *, const char *, const char *, bb_options_cheats, bool))fn_ok;
 exp.pause_run = (bool (*)(void))fn_ok;
 exp.pause_prompt = (int (*)(void))fn_ok;
 exp.pause_confirm = (bool (*)(const char *, const char *, const char *))fn_ok;
 exp.pause_quick = (bool (*)(bool))fn_ok;
 exp.quick_wait = (void (*)(bool, bool))fn_ok;
 exp.pause_ready_visible = (bool (*)(void))fn_ok;
 exp.pause_closing = (bool (*)(int *, uint32_t *))fn_ok;
 exp.pause_swap_keys = (uint32_t (*)(int, uint32_t, uint32_t))fn_ok;
 exp.pause_card_swap_keys = (uint32_t (*)(uint32_t, uint32_t))fn_ok;
 exp.pause_row_value = (void (*)(int, const void *, void *))fn_ok;
 exp.pause_slots_saved = (void (*)(void *, int))fn_ok;
 exp.pause_card_input = (uint32_t (*)(const ui_button_t *, int, uint32_t))fn_ok;
 exp.pause_present_top = (void (*)(const char *, const float *, void (*)(void *), const void *))fn_ok;
 exp.pause_present_card = (void (*)(const void *, int, int, void *, void *, const char *, const char *, const ui_button_t *, int))fn_ok;
 exp.pause_scene_top = (bool (*)(const char *))fn_ok;
 exp.continue_input = (int (*)(uint32_t, bool))fn_ok;
 exp.continue_present_top = (void (*)(const char *, void *, float, float, uint32_t))fn_ok;
 exp.continue_present_card = (void (*)(const char *, void *, float, float, uint32_t, const char *, bool, const char *))fn_ok;
 exp.pause_shared_game = (void (*)(void *))fn_ok;
 exp.pause_panel_update = (void (*)(void *, int, int))fn_ok;
 exp.pause_panel_rows = (void (*)(const void *, int, int, void *, void *, const void *))fn_ok;
 exp.pause_panel_bar = (void (*)(const ui_button_t *, int))fn_ok;
 exp.pause_panel_input = (uint32_t (*)(const void *, int, int *, uint32_t))fn_ok;
 exp.pause_panel_controls_selected = (bool (*)(void))fn_ok;
 exp.pause_frame_top = (void (*)(const void *, const float *, void (*)(void *), void *))fn_ok;
 exp.pc_card_clear = (void (*)(void *))fn_ok;
 exp.pc_picture = (bool (*)(void *, const uint16_t *, unsigned, unsigned))fn_ok;
 exp.pc_open = (void (*)(void *, bool, bool, const char *, const char *))fn_ok;
 exp.pc_close = (void (*)(void *))fn_ok;
 exp.pc_notice = (void (*)(void *, const char *))fn_ok;
 exp.pc_animate = (void (*)(void *, int, int))fn_ok;
 exp.pc_animating = (bool (*)(const void *))fn_ok;
 exp.pc_bar_build = (int (*)(ui_button_t *, bool, bool, bool, bool, bool))fn_ok;
 exp.pc_bar_keys = (uint32_t (*)(const void *, uint32_t))fn_ok;
 exp.pc_input = (bool (*)(void *, uint32_t *))fn_ok;
 exp.pc_tick = (void (*)(void *, float))fn_ok;
 exp.pc_continue_card = (void (*)(const void *))fn_ok;
 exp.postcards_top = (void (*)(void *))fn_ok;
 exp.postcards_bottom = (void (*)(void *))fn_ok;
 exp.pc_palette_get = (void (*)(void *))fn_ok;
 exp.backup_paper = (int (*)(void *, void *))fn_ok;
 exp.cheats_focus_text = (bool (*)(const char **, const char **))fn_ok;
 exp.controls_ui = (bool (*)(void *, bool))fn_ok;
 exp.cheats_ui = (bool (*)(const void *, bool))fn_ok;
 exp.cheats_keyboard = (const char *(*)(void *))fn_ok;
 exp.controls_screen_open = (bool (*)(void *, bool))fn_ok;
 exp.ui_confirm = (bool (*)(const char *, const char *, bool))fn_ok;
 exp.ui_confirm_action = (bool (*)(const char *, const char *, const char *, bool))fn_ok;
 exp.ui_confirm_pick_update = (bool (*)(const char *, const char *, const char *, const char *, void (*)(void *), void *))fn_ok;
 exp.ui_confirm_pick = (bool (*)(const char *, const char *, const char *, const char *))fn_ok;
 exp.ui_confirm_pick_exit = (bool (*)(const char *, const char *, const char *, const char *))fn_ok;
 exp.ui_confirm_choice = (bool (*)(const char *, const char *, const char *, const char *, bool))fn_ok;
 exp.ui_confirm_page = (bool (*)(const char *, const char *, const char *, const char *, bool))fn_ok;
 exp.ui_confirm_notice = (bool (*)(const char *, const char *, const char *, const char *, bool))fn_ok;
 exp.ui_confirm_destructive = (bool (*)(const char *, const char *, const char *, const char *, bool))fn_ok;
 exp.ui_confirm_destructive_action = (bool (*)(const char *, const char *, const char *, bool))fn_ok;
 exp.ui_confirm_ok = (void (*)(const char *, const char *, bool))fn_ok;
 exp.ui_confirm_pick_n_page = (int (*)(const char *, const char *, const char *const *, int, int, int))fn_ok;
 exp.ui_confirm_pick_n = (int (*)(const char *, const char *, const char *const *, int, int))fn_ok;
 exp.ui_confirm_pick_x = (int (*)(const char *, const char *, const char *const *, int, int))fn_ok;
 exp.ui_dialog_pages = (int (*)(const char *))fn_ok;
 exp.ui_dialog_body = (void (*)(const char *, const char *, const char *, int))fn_ok;
 exp.ui_dialog_draw_page = (void (*)(const char *, const char *, const char *, int, const ui_button_t *, int))fn_ok;
 exp.ui_dialog_card = (void (*)(const void *, int, int, void *, void *, const char *, const ui_button_t *, int))fn_ok;
 exp.ui_dialog_draw = (void (*)(const char *, const char *, const char *, const ui_button_t *, int))fn_ok;
 exp.ui_question_open = (void (*)(void))fn_ok;
 exp.ui_question_swap_keys = (uint32_t (*)(uint32_t, uint32_t))fn_ok;
 exp.ui_question_aside = (bool (*)(void))fn_ok;
 exp.ui_question_turn_pending = (bool (*)(unsigned))fn_ok;
 exp.sys_settings.open = (bool (*)(const bb_settings_context *))fn_ok;
 exp.sys_settings.rows = (unsigned (*)(void))fn_ok;
 exp.sys_settings.read = (bool (*)(unsigned, bb_settings_row *))fn_ok;
 exp.sys_settings.change = (void (*)(int, int))fn_ok;
 exp.sys_settings.clear = (void (*)(int))fn_ok;
 exp.sys_settings.reset = (void (*)(bb_settings_reset))fn_ok;
 exp.sys_settings.close = (void (*)(void))fn_ok;
 exp.sys_settings.resume_requested = (bool (*)(void))fn_ok;
 exp.sys_settings.reset_mode = (bb_settings_reset_mode (*)(void))fn_ok;
 exp.sys_settings.refresh_row = (bool (*)(int, bb_settings_row *))fn_ok;
 exp.sys_settings.option_name = (const char *(*)(int, unsigned))fn_ok;
 exp.sys_settings.controls_reset = (void (*)(void))fn_ok;
 exp.sys_settings.pause_controls = (void (*)(bool))fn_ok;
 assert(bb_ingame_exports_valid(&exp, base, code_bytes));

 bb_ingame_exports bad = exp;
 bad.import_table = null_imports;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.import_table = NULL;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.import_count = 0u;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 assert(bb_home_data_in_slot((const void *)(uintptr_t)(base + 0x7000u), 16u, base, 49152u));
 assert(!bb_home_data_in_slot((const void *)(uintptr_t)(base + 16u), 16u, base, 49152u));
 assert(!bb_home_data_in_slot((const void *)(uintptr_t)(base + 49152u), 16u, base, 49152u));

 /* Thumb bit (+1) valid; optional options_action may be NULL; required pointer may not. */
 exp.settings_run = (void (*)(const struct bb_system *, const bb_settings_context *, void (*)(void *), void *))(fn_ok | 1u);
 exp.options_action = NULL;
 assert(bb_ingame_exports_valid(&exp, base, code_bytes));

 bad = exp;
 bad.settings_ui_run = NULL;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.sys_settings.open = NULL;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.sys_settings.pause_controls = NULL;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.size = sizeof(exp) - 4u;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 /* Pointer into header, past code_bytes, or in Home slot (0x0d200000) rejected. */
 bad = exp;
 bad.settings_run = (void (*)(const struct bb_system *, const bb_settings_context *, void (*)(void *), void *))(uintptr_t)(base + 16u);
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.settings_run = (void (*)(const struct bb_system *, const bb_settings_context *, void (*)(void *), void *))(uintptr_t)(base + code_bytes);
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.settings_run = (void (*)(const struct bb_system *, const bb_settings_context *, void (*)(void *), void *))(uintptr_t)(BB_HOME_IMAGE_BASE + 0x100u);
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad = exp;
 bad.options_action = (void (*)(const bb_profile *, const char *, const char *, bb_options_cheats, bool))(uintptr_t)0x00100000u;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));

 /* Poisoned export table rejected. */
 uint32_t *words = (uint32_t *)&bad;
 for(size_t i = 0; i < sizeof(bad) / sizeof(uint32_t); i++)
  words[i] = BB_HOME_POISON_WORD;
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));
 bad.abi = BB_INGAME_IMAGE_ABI;
 bad.size = sizeof(bad);
 assert(!bb_ingame_exports_valid(&bad, base, code_bytes));

 /* Residency policy checks: Home defers in poison; In-game respects BB_INGAME_KEEP_AT_HOME and poison. */
 assert(bb_home_image_should_eager_restore(false));
 assert(!bb_home_image_should_eager_restore(true));
 assert(!bb_ingame_image_should_eager_restore(false, false));
 assert(!bb_ingame_image_should_eager_restore(false, true));
 assert(bb_ingame_image_should_eager_restore(true, false));
 assert(!bb_ingame_image_should_eager_restore(true, true));
 assert(BB_INGAME_KEEP_AT_HOME == 0);

 /* Nested refcount transitions: release only when depth returns to 0 and !keep_now. */
 unsigned depth = 0u;
 assert(!bb_ingame_ref_should_release(&depth, false));
 depth = 2u;
 assert(!bb_ingame_ref_should_release(&depth, false));
 assert(depth == 1u);
 assert(bb_ingame_ref_should_release(&depth, false));
 assert(depth == 0u);
 depth = 1u;
 assert(!bb_ingame_ref_should_release(&depth, true));
 assert(depth == 0u);

 puts("home-image (HOM1) + ingame-image (ING1) host validation PASS");
 return 0;
}
