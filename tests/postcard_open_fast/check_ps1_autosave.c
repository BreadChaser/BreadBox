#include <assert.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "app_paths.h"
#include "app_policy.h"
#include "cold_code.h"
#include "page_turn.h"
#include "memory_cards.h"
#include "savestates.h"
#include "ps1_progress_paths.h"
#include "statefile.h"
#include "statefile_disk.h"
#include "ui_words.h"
#include "bb_postcard_launch.h"
#include "bb_session_undo.h"
#include "../../core/libpcsxcore/psxcommon.h"
#include "../../core/libpcsxcore/r3000a.h"
#include "../../core/libpcsxcore/gpu.h"
#include "../../core/include/psemu_plugin_defs.h"

#define PSX3D_COLD_FN(name) PSX3D_COLD
#define NO_SLOT (-99)
#define REUSE_SECONDS (5 * 60)
#define AUTOSAVE_MIN_MS (210 * 1000)
#define U64_MAX UINT64_MAX
#define STATE_SIZE 0x440000u
#define SPU_AT (32 + sizeof(u32) + sizeof(boolean) + 128 * 96 * 3 + 0x200000 + 0x80000 + 0x10000 + \
	offsetof(psxRegisters, gteBusyCycle) + sizeof(GPUFreeze_t) + 1024 * 512 * 2)
#define SPU_LEN (sizeof(SPUFreeze_t) + 512 * 1024 + 0x1000)

static char game_name[] = "game", game_title[] = "Test game";
static bool g_new3ds, continue_frozen, clip_replay_session, core_initialized = true;
#define bb_save_continue_held continue_frozen
static bool emu_continue_auto;
static bool continue_loaded(void);
static bool launch_continue(const char *prefix)
{ (void)prefix; return continue_loaded(); }
static int state_slot = 2, sw_autosave_test;
static bool remote;
static char notice[160];
static u8 live_tag;
static unsigned next_id = 1, applies, resets, joins, thread_frees, snapshot_frees, refused;
static bool one_block;
static bool fail_card_pin, fail_live_write, fail_state_pin, expect_card_reset;
static unsigned card_restores, game_restarts;
static u8 card_ram;
static void *full_block, *snapshot;
static u32 saved_at;
typedef pthread_t *Thread;
static pthread_t writer;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static bool hold_write, in_write, writer_finished, unblock_write, waited_in_write;
static _Thread_local bool on_writer;

void *__real_malloc(size_t);
void __real_free(void *);
size_t __real_fwrite(const void *, size_t, size_t, FILE *);

void *__wrap_malloc(size_t size)
{
	if (!one_block || size != STATE_SIZE)
		return __real_malloc(size);
	if (full_block) {
		refused++;
		return NULL;
	}
	return full_block = __real_malloc(size);
}

void __wrap_free(void *ptr)
{
	if (ptr && ptr == full_block) {
		full_block = NULL;
		if (ptr == snapshot) {
			snapshot = NULL;
			snapshot_frees++;
		}
	}
	__real_free(ptr);
}

size_t __wrap_fwrite(const void *buf, size_t size, size_t count, FILE *file)
{
	if (fail_state_pin) return 0;
	if (on_writer && hold_write) {
		assert(!pthread_mutex_lock(&lock));
		in_write = true;
		assert(!pthread_cond_signal(&ready));
		while (!unblock_write)
			assert(!pthread_cond_wait(&ready, &lock));
		assert(!pthread_mutex_unlock(&lock));
	}
	return __real_fwrite(buf, size, count, file);
}

static void threadJoin(Thread thread, u64 timeout)
{
	assert(thread == &writer && timeout == U64_MAX);
	joins++;
	assert(!pthread_mutex_lock(&lock));
	waited_in_write = in_write && !writer_finished;
	unblock_write = true;
	assert(!pthread_cond_signal(&ready));
	assert(!pthread_mutex_unlock(&lock));
	assert(!pthread_join(*thread, NULL));
}

static void threadFree(Thread thread)
{
	assert(thread == &writer && writer_finished);
	thread_frees++;
}

static void osd(const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	vsnprintf(notice, sizeof(notice), fmt, args);
	va_end(args);
}

void log_printf(const char *fmt, ...) { (void)fmt; }
static void emu_osd_alert(const char *msg) { osd("%s", msg); }
static void rewind_reset(void) { resets++; }
static void retro_reset(void) { assert(expect_card_reset); game_restarts++; live_tag = 0; }
static void write_card(u8 bytes)
{
	FILE *f = fopen("live.mcd", "wb");
	assert(f && fputc(bytes, f) == bytes && !fclose(f));
}
static void expect_card(u8 ram, u8 disk)
{
	FILE *f = fopen("live.mcd", "rb");
	assert(f && fgetc(f) == disk && fgetc(f) == EOF && !fclose(f));
	assert(card_ram == ram);
}
card_restore_result cards_put_back(const hist_entry_t *entry)
{
	(void)entry;
	card_restores++;
	if (fail_card_pin) {
		emu_osd_alert("Could not keep a copy of the memory card as it is now");
		return CARD_RESTORE_REFUSED;
	}
	assert(history_add("card", HIST_CARD_PIN, ".mcd", &card_ram, sizeof(card_ram)));
	if (fail_live_write) {
		emu_osd_alert("Could not put that memory card back");
		return CARD_RESTORE_WRITE_FAILED;
	}
	card_ram = 0x34;
	write_card(card_ram);
	return CARD_RESTORE_DONE;
}
static bool gspHasGpuRight(void) { return true; }
static bool dev_remote_game(void) { return remote; }
static u64 osGetTime(void) { return 0; }
static size_t retro_serialize_size(void) { return STATE_SIZE; }
static void make_path(char *out, size_t size, const char *dir, const char *ext)
{
	(void)dir;
	snprintf(out, size, "%s%s", game_name, ext);
}

#include "quick_wait.h"
static bool retro_serialize(void *data, size_t size)
{
	quick_writing();
	assert(size == STATE_SIZE);
	u8 *buf = data;
	memset(buf, 0, size);
	memcpy(buf, "STv4 PCSX v5.0", 14);
	buf[64] = live_tag;
	u32 spu = SPU_LEN;
	memcpy(buf + SPU_AT, &spu, sizeof(spu));
	size_t pos = SPU_AT + sizeof(spu) + spu + 37018;
	memcpy(buf + pos, "ariblks", 8);
	pos += 12;
	for (int i = 0; i < 8; i++) {
		PadDataS pad = { .saveSize = sizeof(PadDataS) };
		memcpy(buf + pos, &pad, sizeof(pad));
		pos += sizeof(pad);
	}
	state_trailer_t trailer = { .version = 1, .data_len = pos,
		.tail = 37018, .saved = saved_at, .id = next_id++, .reason = state_reason };
	memcpy(trailer.magic, "PSX3Dsv1", sizeof(trailer.magic));
	memcpy(buf + size - sizeof(trailer), &trailer, sizeof(trailer));
	return true;
}

static bool retro_unserialize(const void *data, size_t size)
{
	assert(state_check(data, size) == STATE_OK);
	live_tag = ((const u8 *)data)[64];
	applies++;
	return true;
}

/* Device and UI boundaries outside the exercised routes. */
u16 *state_thumb_take(void) { return NULL; }
bool state_thumb_save(const char *p, int s, const u16 *px) { (void)p; (void)s; (void)px; assert(false); return false; }
bool state_thumb_save_file(const char *p, const u16 *px) { (void)p; (void)px; assert(false); return false; }
void state_thumb_restore(const char *p, int s) { (void)p; (void)s; assert(false); }
bool states_undo_delete(const char *p, const char *g, bool r, hist_entry_t *e)
{ (void)p; (void)g; (void)r; (void)e; assert(false); return false; }
static time_t postcard_saved(const char *p) { (void)p; return saved_at; }
__attribute__((optimize("Os"))) int __real_states_backup_slot_expected(const char *p,const char *g,hist_entry_t *e,const states_token_t *tok)
{
 assert(tok && tok->kind==STATES_TOKEN_SEALED);
 return history_adopt(g,HIST_SAVE,".st2",p,NULL,saved_at,e)?1:-1;
}
int __wrap_states_backup_slot_expected(const char *,const char *,hist_entry_t *,const states_token_t *);
#define states_backup_slot_expected __wrap_states_backup_slot_expected
int states_resume_prompt(const char *p, const char *title, const char *note)
{ assert(!strcmp(p, game_name) && title == game_title && note); return RESUME_CONTINUE; }
int states_run(bool s, const char *p, const char *t, int *n, states_pick_t *pick)
{ (void)s; (void)p; (void)t; (void)n; (void)pick; assert(false); return -1; }
void bb_continue_went_back(void) { assert(false); }
void cards_session_started(void) {}
bool aptMainLoop(void) { return true; }


void __wrap_psxMemReset(void);
#define retro_reset __wrap_psxMemReset
#include "emu-load.inc"
#undef retro_reset
static const bb_postcard_launch *card_launch;
const bb_postcard_launch *bb_card_postcards_initial(bool ps1)
{
 assert(ps1);
 const bb_postcard_launch *pick=card_launch;
 card_launch=NULL;
 return pick;
}
bool bb_card_postcards_match(const bb_postcard_launch *pick,const char *state)
{return !strcmp(pick->state,state);}
#include "probe.inc"
#include "postcard-load.inc"
#include "quick_ps1.h"

static bool continue_loaded(void)
{
 if (!state_load_from(STATE_AUTO)) return false;
 osd("Continuing where you left off");
 return true;
}

static void *run_writer(void *unused)
{
	on_writer = true;
	autosave_writer(unused);
	assert(!pthread_mutex_lock(&lock));
	writer_finished = true;
	assert(!pthread_cond_signal(&ready));
	assert(!pthread_mutex_unlock(&lock));
	return NULL;
}

/* A postcard loaded from the pause menu with no recent Continue point: room for ONE state-sized block (one_block, the
 * Old 3DS). The safety copy is made first and gives its block back; the target is read after it, so the Undo copy
 * exists and the load succeeds. Read-first would hold the target and find no block for the copy. */
static void postcard_load_keeps_undo(void)
{
	bool was = one_block;
	unlink("game.sta"); unlink("game.sta.bak");   /* no Continue point to reuse: the copy needs a block of its own */
	state_slot = 2;
	void *buf = malloc(STATE_SIZE);
	assert(buf);
	live_tag = 0x22;
	assert(retro_serialize(buf, STATE_SIZE) && write_file("game.st2", buf, STATE_SIZE, false));
	state_trailer_t trailer;
	bool crc_ok;
	assert(state_trailer_read(buf, STATE_SIZE, &crc_ok, &trailer) && crc_ok);
	states_token_t token = { .kind = STATES_TOKEN_SEALED, .source = SAFE_CURRENT,
		.id = trailer.id, .crc = trailer.crc, .data_len = trailer.data_len, .saved = trailer.saved };
	free(buf);
	one_block = true;
	live_tag = 0x55;
	undo.what = UNDO_NONE;
	unsigned before = applies, refused_before = refused;
	state_load(&token);
	assert(applies == before + 1 && live_tag == 0x22 && refused == refused_before && !full_block);
	assert(undo.what == UNDO_LOAD && strstr(notice, "Undo"));   /* the game as it was is offered back */
	assert(undo_run() && live_tag == 0x55);                       /* and it is the game as it was */
	one_block = was;
}

/* Restoring from a full ring. The order stays "safety copy, then read": with room for ONE state-sized block (one_block, the
 * Old 3DS's tight case) the chosen state cannot be held while the safety copy is made, so the safety copy's own addition
 * spares the chosen entry instead of reading it first. Each case starts from a ring of ten real states. */
static void make_ring(unsigned tag0)
{
	bool was = one_block;
	one_block = false;
	assert(!system("rm -rf history"));
	void *buf = malloc(STATE_SIZE);
	assert(buf);
	for (unsigned i = 0; i < HIST_RING; i++) {
		char file[32];
		live_tag = (u8)(tag0 + i);
		snprintf(file, sizeof(file), "ring%u.sta", i);
		assert(retro_serialize(buf, STATE_SIZE) && write_file(file, buf, STATE_SIZE, false));
		assert(history_adopt("game", HIST_LOAD, ".sta", file, NULL, (time_t)(saved_at - 1000 + i), NULL));
	}
	free(buf);
	one_block = was;
}
static int ring_list(hist_entry_t *e) { return history_list("game", false, e, HIST_RING + 4); }
static void ordinary_save(unsigned tag)
{
	bool was = one_block;
	one_block = false;
	void *buf = malloc(STATE_SIZE);
	char file[32];
	live_tag = (u8)tag;
	snprintf(file, sizeof(file), "next%u.sta", tag);
	assert(buf && retro_serialize(buf, STATE_SIZE) && write_file(file, buf, STATE_SIZE, false));
	assert(history_adopt("game", HIST_SAVE, ".sta", file, NULL, (time_t)saved_at, NULL));
	free(buf);
	one_block = was;
}
static void full_ring_restores(void)
{
	hist_entry_t e[HIST_RING + 4];
	one_block = true;
	/* the oldest of ten, the Old/New order with no recent Continue point to stand in: its own safety copy joins the full ring */
	g_new3ds = true;
	make_ring(0x40);
	int n = ring_list(e);
	assert(n == HIST_RING);   /* ten PlayStation safety copies fit in the shared state allowance */
	hist_entry_t oldest = e[n - 1];
	live_tag = 0x99;
	unsigned before = applies;
	ring_restore(&oldest);
	assert(applies == before + 1 && live_tag == 0x40 && undo.what == UNDO_RESTORE && !full_block);
	assert(access(oldest.path, F_OK) == 0 && ring_list(e) == HIST_RING + 1);   /* kept for the moment: eleven */
	ordinary_save(0x50);
	assert(ring_list(e) == HIST_RING + 1 && access(oldest.path, F_OK) != 0);   /* one trim after the spared addition */
	/* a safety-copy rotation completes before the board takes its snapshot: the snapshot's oldest restores */
	make_ring(0x60);
	ordinary_save(0x70);
	n = ring_list(e);
	assert(n == HIST_RING);
	oldest = e[n - 1];
	live_tag = 0x99;
	ring_restore(&oldest);
	assert(live_tag == 0x61 && access(oldest.path, F_OK) == 0);
	/* a stale row (its file was retired after the list was read): nothing joins the ring for a target that is gone, the existing
	 * "gone" notice shows, and no second backup is lost */
	make_ring(0xA0);
	g_new3ds = true;
	n = ring_list(e);
	oldest = e[n - 1];
	assert(!remove(oldest.path));
	hist_entry_t before_list[HIST_RING + 4];
	int kept_n = ring_list(before_list);
	unsigned applied = applies;
	ring_restore(&oldest);
	assert(applies == applied && ring_list(e) == kept_n && !strcmp(notice, states_gone_osd));
	assert(!memcmp(before_list, e, sizeof(e[0]) * (size_t)kept_n));
	/* a restore whose safety step adds nothing (the Old reuses a recent Continue point), then an ordinary save: ten as ever */
	make_ring(0x80);
	g_new3ds = false;
	n = ring_list(e);
	oldest = e[n - 1];
	live_tag = 0x99;
	ring_restore(&oldest);
	assert(live_tag == 0x80 && ring_list(e) == HIST_RING && access(oldest.path, F_OK) == 0);
	ordinary_save(0x90);
	assert(ring_list(e) == HIST_RING && access(oldest.path, F_OK) != 0);
	one_block = false;
}

/* A refused postcard: its payload is damaged while its header and trailer read fine, so the quick check passes and
 * the safety copy is made before the full check refuses it. The copy is provisional: the ring (full, with the player's
 * earlier Undo as its oldest entry) and the Undo stay exactly as they were. A good load afterwards still gets its Undo.
 * (Between the write and the verdict the ring holds one entry above its limit of ten.) */
static states_token_t make_postcard(int slot, u8 tag)
{
	bool was = one_block;
	one_block = false;
	char file[32];
	void *buf = malloc(STATE_SIZE);
	snprintf(file, sizeof(file), "game.st%d", slot);
	live_tag = tag;
	assert(buf && retro_serialize(buf, STATE_SIZE) && write_file(file, buf, STATE_SIZE, false));
	state_trailer_t t;
	bool crc_ok;
	assert(state_trailer_read(buf, STATE_SIZE, &crc_ok, &t) && crc_ok);
	free(buf);
	one_block = was;
	return (states_token_t){ .kind = STATES_TOKEN_SEALED, .source = SAFE_CURRENT,
		.id = t.id, .crc = t.crc, .data_len = t.data_len, .saved = t.saved };
}
static void refused_load_keeps_ring_and_undo(void)
{
	hist_entry_t e[HIST_RING + 4];
	g_new3ds = true;
	unlink("game.sta"); unlink("game.sta.bak");
	make_ring(0x20);
	int n = ring_list(e);
	assert(n == HIST_RING);
	hist_entry_t earlier = e[n - 1];                      /* the player's earlier Undo: the oldest entry of the full ring */
	save_ref_t held = ref_entry(&earlier);
	undo_set(UNDO_LOAD, -1, &held);
	state_slot = 4;
	states_token_t bad = make_postcard(4, 0x31);
	FILE *f = fopen("game.st4", "r+b");                   /* one payload byte flipped; header and trailer untouched */
	assert(f && !fseek(f, 200, SEEK_SET));
	int c = fgetc(f);
	assert(c != EOF && !fseek(f, 200, SEEK_SET) && fputc(c ^ 0xff, f) != EOF && !fclose(f));
	one_block = true;
	live_tag = 0x55;
	unsigned before = applies, refused_before = refused;
	state_load(&bad);
	assert(applies == before && live_tag == 0x55 && refused == refused_before && !full_block);
	assert(!strcmp(notice, states_damaged_osd));
	assert(ring_list(e) == HIST_RING && access(earlier.path, F_OK) == 0 && undo.what == UNDO_LOAD);   /* nothing added, nothing trimmed */
	assert(undo_run() && live_tag == 0x20);               /* and the earlier Undo still restores */
	state_slot = 2;
	states_token_t good = make_postcard(2, 0x22);
	one_block = true;
	live_tag = 0x56;
	undo.what = UNDO_NONE;
	before = applies;
	state_load(&good);
	assert(applies == before + 1 && live_tag == 0x22 && undo.what == UNDO_LOAD && strstr(notice, "Undo") && !full_block);
	assert(access(undo.target.e.path, F_OK) == 0 && ring_list(e) <= HIST_RING + 1);   /* its copy joined the ring */
	assert(undo_run() && live_tag == 0x56);
	one_block = false;
}

static void postcard_action_needs_a_target(void)
{
	g_new3ds = true;
	state_slot = 2;
	states_token_t token = make_postcard(2, 0x23);
	live_tag = 0x47;
	state_load(&token);
	assert(undo.what == UNDO_LOAD && strstr(notice, "Undo it in the menu") && live_tag == 0x23);
	fail_state_pin = true;
	assert(undo_run() && !strcmp(notice, "Undid load") && undo.what == UNDO_NONE && live_tag == 0x47);
	fail_state_pin = false;
	state_load(&token);
	assert(undo.what == UNDO_LOAD && live_tag == 0x23);
	token = make_postcard(2, 0x24);
	live_tag = 0x48;
	fail_state_pin = true;
	state_load(&token);
	fail_state_pin = false;
	assert(undo.what == UNDO_NONE && !strcmp(notice, "Postcard 3 loaded") && live_tag == 0x24);
}

static void card_restore_needs_both_copies(void)
{
	hist_entry_t selected = {0};
	unsigned before = resets;
	g_new3ds = false;  /* Even with a recent Continue, a card restore needs this moment. */
	live_tag = 0x10;
	void *state;
	size_t size;
	u16 *thumb;
	assert(save_take("periodic", &state, &size, &thumb, NULL));
	assert(write_file("game.sta", state, size, true));
	free(state);
	free(thumb);
	card_ram = 0x11;
	write_card(0x12);
	live_tag = 0x13;
	fail_state_pin = true;
	card_put_back(&selected);
	fail_state_pin = false;
	assert(!card_restores && !game_restarts && resets == before && live_tag == 0x13);
	expect_card(0x11, 0x12);
	assert(!strstr(notice, "restarted"));
	assert(!strcmp(notice, "Could not keep a copy of the game as it is now"));

	fail_card_pin = true;
	card_put_back(&selected);
	fail_card_pin = false;
	assert(card_restores == 1 && !game_restarts && resets == before && live_tag == 0x13);
	expect_card(0x11, 0x12);
	assert(!strstr(notice, "restarted"));
	assert(!strcmp(notice, "Could not keep a copy of the memory card as it is now"));

	fail_live_write = true;
	card_put_back(&selected);
	fail_live_write = false;
	assert(card_restores == 2 && !game_restarts && resets == before && live_tag == 0x13);
	expect_card(0x11, 0x12);
	assert(!strcmp(notice, "Could not put that memory card back"));
	hist_entry_t pin = {0};
	assert(history_list("card", true, &pin, 1) == 1 && pin.kind == HIST_CARD_PIN);
	FILE *file = fopen(pin.path, "rb");
	assert(file && fgetc(file) == 0x11 && fgetc(file) == EOF && !fclose(file));
	assert(history_list("game", false, &pin, 1) == 1 && pin.kind == HIST_RESET);
	save_ref_t kept;
	assert(ref_of(pin.path, HIST_RESET, &kept) && kept.id);
	file = fopen(pin.path, "rb");
	assert(file && !fseek(file, 64, SEEK_SET) && fgetc(file) == 0x13 && !fclose(file));

	expect_card_reset = true;
	card_put_back(&selected);
	expect_card_reset = false;
	assert(card_restores == 3 && game_restarts == 1 && resets == before + 1 && !live_tag);
	expect_card(0x34, 0x34);
	assert(strstr(notice, "restarted"));
	assert(undo.what == UNDO_RESET && undo.target.e.kind == HIST_RESET);
	assert(undo_run() && live_tag == 0x13);
}

static void card_start_keeps_continue(void)
{
 assert(!mkdir("card-start",0700) && !chdir("card-start"));
 history_set_root("history");
 states_token_t token=make_postcard(1,0x32);
 void *previous=malloc(STATE_SIZE),*later=malloc(STATE_SIZE),*restored=malloc(STATE_SIZE);
 assert(previous && later && restored);
 live_tag=0x71;
 assert(retro_serialize(previous,STATE_SIZE) && write_file("game.sta",previous,STATE_SIZE,true));
 bb_postcard_launch pick={.ps1=true,.card=1,.state="game.st1",.token.ps1=token};
 card_launch=&pick;
 continue_frozen=true;
 assert(state_load_at_launch(1) && !card_launch && !continue_frozen && live_tag==0x32);
 for(unsigned i=0;i<3;i++) {
  live_tag=(u8)(0x40+i);
  assert(retro_serialize(later,STATE_SIZE) && write_file("game.sta",later,STATE_SIZE,true));
 }
 hist_entry_t entries[HIST_RING+4];
 int n=ring_list(entries);
 bool found=false;
 for(int i=0;i<n;i++) {
  FILE *f=fopen(entries[i].path,"rb");
  assert(f && fread(restored,1,STATE_SIZE,f)==STATE_SIZE && !fclose(f));
  found|=!memcmp(restored,previous,STATE_SIZE);
 }
 assert(found);
 free(restored);free(later);free(previous);
 assert(!chdir(".."));
}

int main(int argc, char **argv)
{
	assert(argc >= 2 && !chdir(argv[1]));
	history_set_root("history");
	saved_at = time(NULL);
	if (argc > 2 && !strcmp(argv[2],"quick")) { quick_script(); quick_then_pause(); return 0; }

	/* Numbered postcard with the same validated selection token as the player route. */
	void *buf = malloc(STATE_SIZE);
	assert(buf);
	live_tag = 0x22;
	assert(retro_serialize(buf, STATE_SIZE) && write_file("game.st2", buf, STATE_SIZE, false));
	state_trailer_t trailer;
	bool crc_ok;
	assert(state_trailer_read(buf, STATE_SIZE, &crc_ok, &trailer) && crc_ok);
	states_token_t token = { .kind = STATES_TOKEN_SEALED, .source = SAFE_CURRENT,
		.id = trailer.id, .crc = trailer.crc, .data_len = trailer.data_len, .saved = trailer.saved };
	free(buf);

	one_block = true;
	live_tag = 0x77;
	assert(save_take("periodic", &autosave.state, &autosave.size, &autosave.thumb, NULL));
	snapshot = autosave.state;
	autosave.slot = STATE_AUTO;
	autosave.why = "pause";
	autosave.thread = &writer;
	hold_write = argc == 3;
	assert(!pthread_mutex_lock(&lock));
	assert(!pthread_create(&writer, NULL, run_writer, NULL));
	while (!(hold_write ? in_write : writer_finished))
		assert(!pthread_cond_wait(&ready, &lock));
	assert(!pthread_mutex_unlock(&lock));
	assert(hold_write != __atomic_load_n(&autosave.done, __ATOMIC_ACQUIRE));
	assert(full_block == snapshot && snapshot && !joins);

	live_tag = 0x78;   // Play moved on after the Continue snapshot.
	state_load(&token);
	if (!applies)
		fprintf(stderr, "Numbered postcard refused: %s\n", notice);
	assert(applies == 1 && resets == 1 && live_tag == 0x22 && !refused);
	assert(joins == 1 && thread_frees == 1 && snapshot_frees == 1 && waited_in_write == hold_write);
	assert(!autosave.thread && !autosave.state && !full_block);
	assert(undo.what == UNDO_LOAD && undo.target.id == trailer.id + 1);
	assert(!strcmp(undo.target.e.path, "game.sta"));
	assert(strstr(notice, "Undo goes back to the earlier Continue point"));

	/* Undo must keep the post-load state before restoring the Continue point. */
	assert(undo_run() && undo.redo && applies == 2 && live_tag == 0x77);
	assert(undo_run() && !undo.redo && applies == 3 && live_tag == 0x22);

	/* Launch reads the published, sealed periodic snapshot. The remote keeps its no-Undo load path. */
	emu_continue_auto = true;
	assert(continue_prompt(game_name) && applies == 4 && live_tag == 0x77);
	assert(!strcmp(notice, "Continuing where you left off"));
	unsigned reason, saved, id;
	assert(state_file_info("game.sta", &reason, &saved, &id));
	assert(reason == STATE_WHY_TIMER && saved == saved_at && id == trailer.id + 1);
	undo_what_t previous = undo.what;
	state_slot = -1;
	remote = true;
	assert(emu_debug_state(2, false) && state_slot == 2 && applies == 5 && live_tag == 0x22);
	assert(undo.what == previous && joins == 1 && thread_frees == 1 && snapshot_frees == 1 && !full_block);

	/* A now-stale player selection cannot apply or replace the current Undo. */
	remote = false;
	token.crc ^= 1;
	state_load(&token);
	assert(applies == 5 && undo.what == previous && !strcmp(notice, states_stale_load_osd));
	full_ring_restores();
	postcard_load_keeps_undo();
	refused_load_keeps_ring_and_undo();
	postcard_action_needs_a_target();
	card_restore_needs_both_copies();
	card_start_keeps_continue();
	printf("PASS PS1 postcard load with periodic writer %s\n", hold_write ? "still writing" : "finished");
	return 0;
}
