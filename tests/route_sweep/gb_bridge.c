#define _GNU_SOURCE
#include "gb_bridge.h"
#include "sweep.h"

#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 15
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunterminated-string-initialization"
#endif
/* Compile the real Game Boy adapter unchanged so S4f exercises the real sys_gb.c route/batch code. */
#include "../../systems/gb/sys_gb.c"
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 15
#pragma GCC diagnostic pop
#endif

bool g_new3ds = true;
bool g_3d_screen = false;
psx3d_config g_cfg = {0};
bb_controls bb_active_controls = {0};
unsigned char ndrc_bss[64] = {0};
const bb_retro_core bb_retro_gb = {0};
const bb_save_ops bb_retro_ctr_save_ops = {0};
const bb_cheat_ops bb_retro_ctr_cheats = {0};

void *linearAlloc(size_t n) { return malloc(n); }
void linearFree(void *p) { free(p); }
int bb_index_count(const bb_system_t *s) { (void)s; return 0; }
bool bb_index_get(const bb_system_t *s, int i, char *p, size_t c, bb_entry *e)
{
	(void)s; (void)i; (void)p; (void)c; (void)e; return false;
}
void bb_profile_open(bb_profile *p, const char *s, const char *sec, const char *k,
	const bb_setting_desc *d, unsigned n, unsigned m)
{
	(void)s; (void)sec; (void)k; (void)d; (void)m;
	if (p) { memset(p, 0, sizeof *p); p->count = n; }
}
void bb_profile_open_game(bb_profile *p, const bbp_game *g, const char *sec,
	const bb_setting_desc *d, unsigned n, unsigned m)
{
	(void)g; (void)sec; (void)d; (void)m;
	if (p) { memset(p, 0, sizeof *p); p->count = n; }
}
bool bb_profile_change(bb_profile *p, unsigned i, int dir) { (void)p; (void)i; (void)dir; return false; }
bool bb_profile_clear(bb_profile *p, unsigned i) { (void)p; (void)i; return false; }
bool bb_profile_set(bb_profile *p, unsigned i, int v) { (void)p; (void)i; (void)v; return false; }
const char *bb_profile_source(const bb_profile *p, unsigned i) { (void)p; (void)i; return ""; }
const char *bb_gb_source_label(const char *src) { (void)src; return ""; }
void bb_controls_device_open(bb_controls *c, const char *s, const char *k, bool r) { (void)c; (void)s; (void)k; (void)r; }
void bb_controls_device_open_game(bb_controls *c, const bbp_game *g, bool r) { (void)c; (void)g; (void)r; }
bool bb_controls_ui(bb_controls *c, bool r) { (void)c; (void)r; return false; }
void bb_gb_retro_apply(bool c, unsigned p) { (void)c; (void)p; }
void bb_gb_retro_config(bb_retro_desc *d, const bb_retro_core *c) { (void)d; (void)c; }
bool bb_gb_retro_gray_file(const char *d) { (void)d; return false; }
void bb_gb_retro_palette(bb_retro_desc *d, unsigned p) { (void)d; (void)p; }
void bb_gb_retro_session(bb_launch *l) { (void)l; }
static bb_gb_caption loaded_caption;
bool bb_gb_loaded_caption(bb_gb_caption *c) { *c = loaded_caption; return true; }

#ifdef BB_LAUNCH_PUBLISH_TEST
int gb_boxart_candidates(const char *path, const char *code, char out[][BOXART_NAME], int max)
{
	(void)path; (void)code; (void)out; (void)max; abort();
}
static int visit_slot(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	(void)owner; (void)game; (void)ctx;
	return 0;
}
static int check_slot(const bb_system_t *sys, const char *path, unsigned request)
{
	if (!loaded_keys || !sys->shell->slot_after_open) abort();
	bbp_visit_owner(sys->shell->earlier_saves, path, visit_slot, NULL, false);
	return request ? BBG_CHANGED : 0;
}

bool gb_bridge_loaded_start(const char *path, unsigned request)
{
	unsigned char bytes[32768];
	FILE *file = fopen(path, "rb");
	if (!file || fread(bytes, 1, sizeof bytes, file) != sizeof bytes || fclose(file)) abort();
	bb_gb_caption_read(bytes, &loaded_caption);
	bb_entry entry = {0};
	bb_gb_title_from_path(path, entry.title, sizeof entry.title);
	bb_loaded_slot slot = {check_slot, request, 0};
	bb_launch launch = {.path=path, .entry=&entry, .loaded_slot=&slot};
	char sampled[BB_KEY_LEN], folder[512];
	if (!bb_gb_key_from_bytes(bytes, sizeof bytes, sampled) ||
	    !bb_gb_storage_key(bytes, sizeof bytes, launch.id.key, &launch.id.crc)) abort();
	bbp_launch_begin(request);
	bool ok = resolve_progress(&launch, sampled, folder, sizeof folder);
	bbp_launch_end();
	if (loaded_keys || (request && slot.refusal != BBG_CHANGED)) abort();
	return ok;
}
#endif
bool bb_gb_blob_load(char *e, size_t c) { (void)e; (void)c; return false; }
void bb_gb_blob_unload(void) {}
void bb_gb_mem_open(void *b, size_t n) { (void)b; (void)n; }
void bb_gb_mem_close(bb_gb_mem_stats *s) { if (s) memset(s, 0, sizeof *s); }
bool bb_gb_mem_failed(void) { return false; }
uint32_t bb_gb_mem_take_refused_cheats(void) { return 0; }
void bb_retro_ctr_cheat_db(const char *p) { (void)p; }
void bb_retro_ctr_speed(const bb_retro_speed *s) { (void)s; }
bb_run_result bb_retro_ctr_run(const bb_launch *l, const bb_retro_desc *d, char *e, size_t c)
{
	(void)l; (void)d; (void)e; (void)c; return BB_RUN_FAILED;
}
bb_run_result bb_retro_ctr_run_progress(const bb_launch *l, const bb_retro_desc *d,
	const bb_retro_progress *p, char *e, size_t c, void *a, size_t fc)
{
	(void)l; (void)d; (void)p; (void)e; (void)c; (void)a; (void)fc; return BB_RUN_FAILED;
}
bool bb_retro_ctr_state(int slot, bool save) { (void)slot; (void)save; return false; }
bool bb_retro_ctr_key(const char *k, unsigned frames) { (void)k; (void)frames; return false; }
int bb_retro_ctr_rewind_state(void) { return BB_RETRO_REWIND_OFF; }
bool bb_retro_ctr_finish_failed_rewind(void) { return false; }
int bb_speed_back(void) { return 0; }
void bb_speed_ff_next(void) {}
void bb_pause_notice(const char *m) { (void)m; }
const char *bb_pause_hotkey(int i) { (void)i; return ""; }
bool bb_save_continue_read(const bb_system_t *s, const bb_content_id *i, uint32_t *t, bool (*c)(void *), void *a)
{
	(void)s; (void)i; (void)t; (void)c; (void)a; return false;
}
bool bb_save_continue_read_at(const bb_system_t *s, const bb_content_id *i, const char *f, uint32_t *t,
	bool (*c)(void *), void *a)
{
	(void)s; (void)i; (void)f; (void)t; (void)c; (void)a; return false;
}

bool gb_bridge_make_rom(const char *path, const char *title, unsigned char seed,
	char full_key[32], char sampled_key[32],
	unsigned char owner_rec[44], size_t *owner_rec_len, char owner_hex16[17])
{
	unsigned char rom[32768];
	memset(rom, 0, sizeof rom);
	size_t tl = strlen(title);
	if (tl > 15) tl = 15;
	memcpy(rom + 0x134, title, tl);
	rom[0x147] = 0x03; /* MBC1 + RAM + BATTERY */
	rom[0x148] = 0x00; /* 32 KiB */
	rom[0x149] = 0x02; /* 8 KiB SRAM */
	uint8_t sum = 0;
	for (unsigned i = 0x134; i < 0x14d; ++i) sum = (uint8_t)(sum - rom[i] - 1);
	rom[0x14d] = sum;
	rom[0x200] = seed;
	rom[0x4000] = (unsigned char)(seed ^ 0xa5u);
	if (!tree_write_file(path, rom, sizeof rom, true)) return false;

	bb_content_id sampled = {0}, full = {0};
	bb_gb_caption cap = {0};
	if (!bb_gb_sample(path, &sampled, &cap)) return false;
	if (!bb_gb_storage_key_path(path, full.key, &full.crc, NULL, NULL)) return false;
	snprintf(full_key, 32, "%s", full.key);
	snprintf(sampled_key, 32, "%s", sampled.key);

	gb_owner rec;
	memset(&rec, 0, sizeof rec);
	memcpy(rec.magic, "BBGBFOL1", sizeof rec.magic);
	snprintf(rec.key, sizeof rec.key, "%s", full.key);
	rec.crc = bb_gb_crc32(0, rec.key, sizeof rec.key);
	memcpy(owner_rec, &rec, sizeof rec);
	*owner_rec_len = sizeof rec;
	sweep_fill_owner_hex16(owner_rec, *owner_rec_len, owner_hex16);
	return true;
}

bool gb_bridge_slot_header(const char *path, unsigned char *out) { return bb_system_gb.shell->slot_cart_header(path,out); }
void gb_bridge_plan_scope(bool open) { bb_system_gb.shell->plan_scope(open); }
bool gb_bridge_plan_path(const char *path, bb_move_plan *out) { return bb_system_gb.shell->plan_path(path, out); }
int gb_bridge_move_path(const char *path) { return bb_system_gb.shell->move_path(path); }
bool gb_bridge_settings_route(const char *path) { return bb_system_gb.shell->settings_route(path, NULL, false); }
/* The player's own start of the game (a launch route, not Setup's batch): where a question is asked. 0/2/3 as move_path. */
int gb_bridge_launch_route(const char *path)
{
 char folder[512];
 return gb_bridge_launch_folder(path,folder);
}

int gb_bridge_launch_folder(const char *path,char folder[512])
{
	bb_content_id sampled = {0}, full = {0};
	bb_gb_caption caption;
	char title[128];
	if (!path || !gb_resolve_batch(path, &sampled, &full, &caption)) return 3;
	bb_gb_title_from_path(path, title, sizeof title);
	switch (progress_route(folder, 512, full.key, sampled.key, NULL, title, &caption, true, false)) {
	case BBP_ROUTE_NEW: return 0;
	case BBP_ROUTE_LEGACY: return 2;
	default: return 3;
	}
}

void bb_options_action(const bb_profile *p,const char *s,const char *k,bb_options_cheats fn,bool reset)
{(void)p;(void)s;(void)k;(void)fn;(void)reset;abort();}
void bb_menu_cheats_ui(bb_cheats *file){(void)file;abort();}
void bb_cheats_close(bb_cheats *file){(void)file;abort();}
void bb_cheats_open_game(bb_cheats *file,const bbp_game *g,void (*r)(void),void (*set)(unsigned,bool,const char *),
 const char *path,const uint8_t *key,unsigned n,bool (*valid)(const char *))
{(void)file;(void)g;(void)r;(void)set;(void)path;(void)key;(void)n;(void)valid;abort();}
