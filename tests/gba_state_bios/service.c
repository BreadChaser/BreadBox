/* The real save service and firmware decision, with CPU execution replaced by
 * a counter so a refusal can prove that no state has reached the core. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "bb_save.h"
#include "bb_bios.h"
#include "gba_state_bios.h"
#include "history.h"
typedef uint8_t u8;
typedef uint32_t u32;
#include "../../gba-core/savestate.h"

unsigned char bios_rom[GBA_BIOS_SIZE], open_gba_bios_rom[GBA_BIOS_SIZE], iwram[65536];
int dynarec_enable;
bool gamepak_header_nonstandard, require_m1_hle_bios;
unsigned char *rom_translation_ptr, *last_rom_translation_ptr, *rom_translation_cache, *bios_swi_entrypoint;
uint32_t rom_cache_watermark, reg[64], reg_mode[7][7];
void flush_dynarec_caches(void) { assert(false); }
unsigned char *block_lookup_address_arm(uint32_t pc) { (void)pc; assert(false); return NULL; }
void log_printf(const char *fmt, ...) { (void)fmt; }
bool breadbox_import_busy(void) { return false; }
int __wrap_load_bios(char *);
void release_session(void);
gba_state_bios_verdict release_check(const void *, size_t, const char **);
bool release_switch(gba_state_bios_verdict);

static const char bios_path[] = "./gba_bios.bin";
static unsigned char image_a[GBA_BIOS_SIZE], image_b[GBA_BIOS_SIZE], ram[128];
static uint32_t crc_a, rtc[3];
static unsigned core_loads, bios_opens;
static unsigned blocked_bios_allocations;
static bool fail_bios_alloc;
static enum { UNCHANGED, REPLACE, REMOVE } change;
static bool stamp;
static size_t core_size;
static const char *notice_shown;

static void write_bytes(const unsigned char *image, size_t size, bool suffix)
{
	FILE *f = fopen(bios_path, "wb");
	assert(f && fwrite(image, 1, size, f) == size);
	if (suffix) assert(fputc(0x5a, f) == 0x5a);
	assert(!fclose(f));
}
static void write_image(const unsigned char *image) { write_bytes(image, GBA_BIOS_SIZE, false); }

FILE *__real_fopen(const char *, const char *);
void *__real_malloc(size_t);
void *__wrap_malloc(size_t size)
{
	if (fail_bios_alloc && size == GBA_BIOS_SIZE) {
		blocked_bios_allocations++;
		return NULL;
	}
	return __real_malloc(size);
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
	if (!strcmp(path, bios_path) && !strcmp(mode, "rb")) bios_opens++;
	return __real_fopen(path, mode);
}

/* Adapter for the unmodified 0.9.5 load_bios body. The core's following
 * first-byte acceptance and Built-in copy are reproduced at the call site. */
typedef int32_t s32;
typedef FILE RFILE;
#define RETRO_VFS_FILE_ACCESS_READ 1
#define RETRO_VFS_FILE_ACCESS_HINT_NONE 0
#define filestream_open(path, mode, hint) fopen(path, "rb")
#define filestream_read(file, buf, n) fread(buf, 1, n, file)
#define filestream_close fclose
#define load_bios release_load_bios
#include "release-095/load_bios.inc"

void gba_core_extra(unsigned char *pad, unsigned n, unsigned save) { (void)pad; (void)n; (void)save; }
#undef load_bios
#undef filestream_open
#undef filestream_read
#undef filestream_close

static size_t make_state(void *buf)
{
	u8 pad[16] = {0};
	u8 *dst = buf, *doc = dst, *cpu, *memory;
	bson_write_u32(dst, 0);
	bson_start_document(dst, "cpu", cpu);
	bson_write_int32array(dst, "regs", reg, 19);
	bson_write_int32array(dst, "regmod", &reg_mode[0][0], 49);
	bson_finish_document(dst, cpu);
	bson_start_document(dst, "memory", memory);
	bson_write_bytes(dst, "iwram", iwram, 0x8000);
	bson_finish_document(dst, memory);
	bson_write_bytes(dst, "zpadding", pad, sizeof(pad));
	bson_finish_document(dst, doc);
	return dst - (u8 *)buf;
}

static size_t state_size(void) { return core_size; }
static bool state_save(void *buf, size_t cap, size_t *size)
{
	assert(cap == core_size);
	*size = make_state(buf);
	if (stamp) gba_state_bios_stamp(buf, *size);
	return true;
}

static const bb_system_t system;
const char *bb_state_refusal(const bb_system_t *sys, const void *data, size_t size, const char **brief)
{
	assert(sys == &system);
	const char *why;
	if (gba_state_bios_prepare(data, size, &why) != GBA_STATE_BIOS_REFUSE) {
		if (change == REPLACE) write_image(image_b);
		if (change == REMOVE) assert(!unlink(bios_path));
	}
	if (why) *brief = gba_state_bios_memory_refusal(why) ? why : gba_state_bios_brief();
	return why;
}

void bb_state_refusal_cancel(const bb_system_t *sys)
{
	assert(sys == &system);
	gba_state_bios_clear();
}

static bb_state_result state_load(const void *data, size_t size, bool keep)
{
	assert(!keep);
	const char *why;
	gba_state_bios_verdict verdict = gba_state_bios_check(data, size, &why);
	if (verdict == GBA_STATE_BIOS_REFUSE) {
		bb_save_refuse(why, gba_state_bios_brief());
		return BB_STATE_OTHER;
	}
	core_loads++;
	assert(gba_state_bios_switch(verdict));
	return BB_STATE_OK;
}

static bool battery(void **data, size_t *size) { *data = ram; *size = sizeof(ram); return true; }
static size_t rtc_size(void) { return sizeof(rtc); }
static bool rtc_get(void *buf, size_t n) { assert(n == sizeof(rtc)); memcpy(buf, rtc, n); return true; }
static bool rtc_set(const void *buf, size_t n) { assert(n == sizeof(rtc)); memcpy(rtc, buf, n); return true; }
static void notice(const char *text) { notice_shown = text; }
static const bb_save_ops ops = {
	.state_size = state_size, .state_save = state_save, .state_load = state_load, .battery = battery,
	.rtc_size = rtc_size, .rtc_get = rtc_get, .rtc_set = rtc_set,
};
static const bb_system_t system = {.id = "gba", .save = &ops};
static const bb_save_config config = {
	.system = &system, .key = "rom", .state_base = "rom", .battery_path = "battery.sav",
	.content_bytes = 512, .identity = 123, .writer_core = 1, .notice = notice,
};

static void begin(unsigned launch_choice)
{
	gba_state_bios_session();
	gba_state_bios_request(launch_choice);
	if (__wrap_load_bios((char *)bios_path))
		memcpy(bios_rom, open_gba_bios_rom, sizeof(bios_rom));
	char error[256];
	assert(bb_save_begin(&config, error, sizeof(error)));
}

static size_t read_bytes(const char *path, void *data, size_t cap)
{
	FILE *f = fopen(path, "rb");
	assert(f);
	size_t bytes = fread(data, 1, cap, f);
	assert(bytes < cap && feof(f) && !ferror(f) && !fclose(f));
	return bytes;
}

static void unchanged(const char *path, const unsigned char *before, size_t size)
{
	unsigned char after[36000];
	assert(read_bytes(path, after, sizeof(after)) == size && !memcmp(before, after, size));
}

enum launch_card { EXACT_A, ABSENT, EXACT_B, TRAILING, SHORT, REMOVED, REPLACED, APPEARED, CARD_CASES };
static void set_card(enum launch_card card)
{
	if (card == ABSENT || card == APPEARED) {
		if (!access(bios_path, F_OK)) assert(!unlink(bios_path));
	} else if (card == TRAILING) write_bytes(image_a, GBA_BIOS_SIZE, true);
	else if (card == SHORT) write_bytes(image_a, 9, false);
	else write_image(card == EXACT_B ? image_b : image_a);
	/* The released fread leaves the original suffix when a file is short. */
	memset(bios_rom, 0x5c, sizeof(bios_rom));
}

static void change_card_after_launch(enum launch_card card)
{
	if (card == REMOVED) assert(!unlink(bios_path));
	if (card == REPLACED || card == APPEARED) write_image(image_b);
}

/* Each row runs the actual 0.9.5 decision + switch and compares the
 * verdict, resulting BIOS, and every architectural and banked register. */
static void check_release_parity(void)
{
	static const struct { uint32_t pc; bool halted, sound, irq; } states[] = {
		{0x08000000, false, false, false}, {0x200, false, false, false},
		{0x3d4, true, false, false}, {0x200, true, false, false},
		{0x08000000, false, true, false}, {0x128, false, false, true},
	};
	unsigned trials = 0;
	for (unsigned state = 0; state < sizeof(states) / sizeof(*states); state++) {
		memset(reg, 0, sizeof(reg));
		memset(reg_mode, 0, sizeof(reg_mode));
		memset(iwram, 0, sizeof(iwram));
		reg[15] = states[state].pc;
		reg[18] = states[state].halted;
		reg[16] = states[state].irq ? 0x12 : 0x1f;
		reg[17] = states[state].irq ? 1 : 0x10;
		reg[13] = states[state].irq ? 0x03007fa0 : 0;
		reg[14] = states[state].irq ? 0x08000004 : 0;
		reg_mode[1][5] = 0x03007fa0;
		reg_mode[3][5] = 0x03007fe0;
		if (states[state].sound) {   /* SoundGetJumpList left a BIOS pointer in work RAM. */
			const uint32_t pointers[] = {0x100, 0x154, 0x2fc, 0x398};
			memcpy(iwram + 0x100, pointers, sizeof(pointers));
		}
		unsigned char buf[36000];
		size_t n = make_state(buf);
		uint32_t saved_reg[64], saved_banked[7][7];
		memcpy(saved_reg, reg, sizeof(reg));
		memcpy(saved_banked, reg_mode, sizeof(reg_mode));
		const unsigned choices[] = {0, 1, crc_a};
		unsigned char builtin_state[36000];
		memcpy(builtin_state, buf, n);
		gba_state_bios_session();
		memcpy(bios_rom, open_gba_bios_rom, sizeof(bios_rom));
		gba_state_bios_stamp(builtin_state, n);
		for (enum launch_card card = EXACT_A; card < CARD_CASES; card++) {
			set_card(card);
			release_session();
			if (release_load_bios((char *)bios_path) || bios_rom[0] != GBA_BIOS_RESET_BYTE)
				memcpy(bios_rom, open_gba_bios_rom, sizeof(bios_rom));
			change_card_after_launch(card);
			memcpy(reg, saved_reg, sizeof(reg));
			memcpy(reg_mode, saved_banked, sizeof(reg_mode));
			const char *why;
			gba_state_bios_verdict expected = release_check(buf, n, &why);
			assert((expected == GBA_STATE_BIOS_REFUSE) == (why != NULL));
			if (expected != GBA_STATE_BIOS_REFUSE) assert(release_switch(expected));
			unsigned char expected_bios[GBA_BIOS_SIZE];
			uint32_t expected_reg[64], expected_banked[7][7];
			memcpy(expected_bios, bios_rom, sizeof(bios_rom));
			memcpy(expected_reg, reg, sizeof(reg));
			memcpy(expected_banked, reg_mode, sizeof(reg_mode));
			for (unsigned choice = 0; choice < sizeof(choices) / sizeof(*choices); choice++) {
				set_card(card);
				gba_state_bios_session();
				gba_state_bios_request(choices[choice]);
				if (__wrap_load_bios((char *)bios_path))
					memcpy(bios_rom, open_gba_bios_rom, sizeof(bios_rom));
				change_card_after_launch(card);
				/* A stamped restore can replace the resident image. */
				assert(gba_state_bios_prepare(builtin_state, n, &why) != GBA_STATE_BIOS_REFUSE);
				assert(gba_state_bios_switch(gba_state_bios_check(builtin_state, n, &why)) && !why);
				memcpy(reg, saved_reg, sizeof(reg));
				memcpy(reg_mode, saved_banked, sizeof(reg_mode));
				unsigned reads = bios_opens;
				gba_state_bios_verdict actual = gba_state_bios_prepare(buf, n, &why);
				assert(actual == expected && (actual == GBA_STATE_BIOS_REFUSE) == (why != NULL));
				if (actual != GBA_STATE_BIOS_REFUSE) {
					assert(gba_state_bios_switch(gba_state_bios_check(buf, n, &why)) && !why);
					assert(!memcmp(bios_rom, expected_bios, sizeof(bios_rom)));
					assert(!memcmp(reg, expected_reg, sizeof(reg)));
					assert(!memcmp(reg_mode, expected_banked, sizeof(reg_mode)));
				}
				assert(bios_opens == reads);
				trials++;
			}
		}
	}
	gba_state_bios_session();
	printf("PASS: %u unstamped decisions, BIOS bytes and translated registers match the 0.9.5 oracle\n", trials);
}

static bool board_load(unsigned slot, bool *saved_undo)
{
	bb_slot_info info;
	assert(bb_save_slot_info(slot, &info, NULL));
	bool stale;
	bool ok = bb_save_state_expected(slot, false, &info.token, &stale, saved_undo);
	assert(!stale);
	return ok;
}

static void check_changed_file(int operation)
{
	write_image(image_a);
	begin(1);
	const unsigned previous = core_loads;
	bios_opens = 0;
	change = operation;
	bool saved_undo = false;
	assert(board_load(1, &saved_undo) && saved_undo);
	assert(bios_opens == 1 && core_loads == previous + 1 && gba_state_bios_file_crc() == crc_a);
	change = UNCHANGED;
	assert(bb_save_end(false));
}

static void check_refused_board(bool with_rtc)
{
	write_image(image_b);
	begin(1);
	assert(bb_save_runnable());
	if (!with_rtc) assert(!unlink("battery.rtc"));
	unsigned char point[36000], undo[36000], bat[256], clock[64];
	size_t point_size = read_bytes("rom.state1", point, sizeof(point));
	size_t undo_size = read_bytes("rom.state11", undo, sizeof(undo));
	size_t bat_size = read_bytes("battery.sav", bat, sizeof(bat));
	size_t clock_size = with_rtc ? read_bytes("battery.rtc", clock, sizeof(clock)) : 0;
	ram[0] ^= 0xff;
	rtc[0]++;
	reg[15] ^= 4;   /* a new Undo would differ */
	const unsigned previous = core_loads;
	bios_opens = 0;
	bool saved_undo = false;
	assert(!board_load(1, &saved_undo) && !saved_undo);
	assert(bios_opens == 1 && core_loads == previous && gba_state_bios_file_crc() == 0);
	assert(notice_shown && strstr(notice_shown, "BIOS") && bb_save_refusal());
	unchanged("rom.state1", point, point_size);
	unchanged("rom.state11", undo, undo_size);
	unchanged("battery.sav", bat, bat_size);
	if (with_rtc) unchanged("battery.rtc", clock, clock_size);
	else assert(access("battery.rtc", F_OK) != 0);
	assert(bb_save_end(false));
}

static void check_unavailable_memory(void)
{
	unsigned char unstamped[36000], builtin[36000];
	reg[15] = 0x08000000;
	assert(make_state(unstamped) == core_size);
	assert(make_state(builtin) == core_size);
	memcpy(bios_rom, open_gba_bios_rom, GBA_BIOS_SIZE);
	gba_state_bios_session();
	gba_state_bios_stamp(builtin, core_size);
	write_image(image_a);

	fail_bios_alloc = true;
	const char *why;
	begin(BB_BIOS_BUILTIN);
	assert(blocked_bios_allocations == 1);
	assert(gba_state_bios_prepare(unstamped, core_size, &why) == GBA_STATE_BIOS_REFUSE);
	assert(why && !strcmp(why, "Not enough memory"));
	assert(gba_state_bios_memory_refusal(why));
	assert(bb_save_end(false));

	begin(crc_a);  /* The matching explicit choice can borrow the live Automatic image. */
	assert(blocked_bios_allocations == 1 && gba_state_bios_file_crc() == crc_a);
	assert(gba_state_bios_prepare(unstamped, core_size, &why) == GBA_STATE_BIOS_LOAD && !why);
	assert(gba_state_bios_prepare(builtin, core_size, &why) == GBA_STATE_BIOS_REFUSE);
	assert(why && !strcmp(why, "Not enough memory") && gba_state_bios_file_crc() == crc_a);
	assert(blocked_bios_allocations == 2);
	fail_bios_alloc = false;
	assert(gba_state_bios_prepare(builtin, core_size, &why) == GBA_STATE_BIOS_USE_BUILTIN && !why);
	assert(bb_save_end(false));
	gba_state_bios_session();
	puts("PASS: GBA defers a redundant BIOS copy and reports allocation failure at boot or preflight");
}

/* The gba/ folder of the BIOS folder: Automatic falls back to gba_bios.bin there, and a choice made in Settings
 * (Settings tells the file's path) reads its own file, whatever it is called. */
static void put_image(const char *path, const unsigned char *image)
{
	FILE *f = fopen(path, "wb");
	assert(f && fwrite(image, 1, GBA_BIOS_SIZE, f) == GBA_BIOS_SIZE && !fclose(f));
}
static void check_gba_folder(void)
{
	assert(!mkdir("gba", 0777));
	const uint32_t crc_b = (uint32_t)crc32(0, image_b, GBA_BIOS_SIZE);
	assert(!unlink(bios_path));
	put_image("gba/gba_bios.bin", image_a);
	put_image("gba/custom.bin", image_b);
	gba_state_bios_session();
	assert(__wrap_load_bios((char *)bios_path) == 0 && !memcmp(bios_rom, image_a, GBA_BIOS_SIZE) && !gba_state_bios_launch_failed());
	gba_state_bios_session();
	gba_state_bios_request(crc_b);
	gba_state_bios_request_file("gba/custom.bin");
	assert(__wrap_load_bios((char *)bios_path) == 0 && !memcmp(bios_rom, image_b, GBA_BIOS_SIZE) && !gba_state_bios_launch_failed());
	/* a file that is not the chosen contents is never loaded, and the flat file is not a stand-in for a choice */
	put_image("gba/custom.bin", image_a);
	gba_state_bios_session();
	gba_state_bios_request(crc_b);
	gba_state_bios_request_file("gba/custom.bin");
	assert(__wrap_load_bios((char *)bios_path) == -1 && gba_state_bios_launch_failed());
	gba_state_bios_session();
	gba_state_bios_request(crc_b);
	gba_state_bios_request_file("gba/missing.bin");
	assert(__wrap_load_bios((char *)bios_path) == -1 && gba_state_bios_launch_failed());
	assert(!unlink("gba/gba_bios.bin") && !unlink("gba/custom.bin") && !rmdir("gba"));
	write_image(image_a);
	gba_state_bios_session();
}

/* A state made with a file of the gba/ folder is restored from it while the session runs another BIOS: Automatic with a
 * different gba_bios.bin, the built-in one, or a state made with gba/gba_bios.bin beside a different flat one. */
static void restore_with(uint32_t choice, const char *file, const unsigned char *state, uint32_t saved_crc)
{
	gba_state_bios_session();
	gba_state_bios_request(choice);
	gba_state_bios_request_file(file);
	if (__wrap_load_bios((char *)bios_path)) memcpy(bios_rom, open_gba_bios_rom, sizeof(bios_rom));
	const char *why = NULL;
	assert(gba_state_bios_prepare(state, core_size, &why) == GBA_STATE_BIOS_USE_FILE && !why);
	gba_state_bios_clear();
	(void)saved_crc;
}
static void check_gba_folder_states(void)
{
	assert(!mkdir("gba", 0777));
	const uint32_t crc_b = (uint32_t)crc32(0, image_b, GBA_BIOS_SIZE);
	unsigned char state[36000];
	core_size = make_state(state);
	write_image(image_a);
	put_image("gba/custom.bin", image_b);
	gba_state_bios_session();
	gba_state_bios_request(crc_b);
	gba_state_bios_request_file("gba/custom.bin");
	assert(__wrap_load_bios((char *)bios_path) == 0 && !memcmp(bios_rom, image_b, GBA_BIOS_SIZE));
	gba_state_bios_stamp(state, core_size);
	restore_with(BB_BIOS_AUTOMATIC, NULL, state, crc_b);   /* the flat file is another BIOS */
	restore_with(BB_BIOS_BUILTIN, NULL, state, crc_b);
	assert(!unlink(bios_path));
	restore_with(BB_BIOS_AUTOMATIC, NULL, state, crc_b);   /* no flat file at all */
	/* gone from the folder: refused, not loaded under the wrong BIOS */
	assert(!unlink("gba/custom.bin"));
	gba_state_bios_session();
	if (__wrap_load_bios((char *)bios_path)) memcpy(bios_rom, open_gba_bios_rom, sizeof(bios_rom));
	const char *why = NULL;
	assert(gba_state_bios_prepare(state, core_size, &why) == GBA_STATE_BIOS_REFUSE && why);
	/* the same name in both folders with other contents: the state needs the one in gba/ */
	write_image(image_a);
	put_image("gba/gba_bios.bin", image_b);
	gba_state_bios_session();
	gba_state_bios_request(crc_b);
	gba_state_bios_request_file("gba/gba_bios.bin");
	assert(__wrap_load_bios((char *)bios_path) == 0 && !memcmp(bios_rom, image_b, GBA_BIOS_SIZE));
	gba_state_bios_stamp(state, core_size);
	restore_with(BB_BIOS_AUTOMATIC, NULL, state, crc_b);
	/* a regular file where gba/ should be is no folder: Automatic starts built-in without a refusal */
	assert(!unlink("gba/gba_bios.bin") && !rmdir("gba") && !unlink(bios_path));
	put_image("gba", image_a);
	gba_state_bios_session();
	assert(__wrap_load_bios((char *)bios_path) == -1 && !gba_state_bios_launch_failed());
	assert(!unlink("gba"));
	write_image(image_a);
	gba_state_bios_session();
}

int main(int argc, char **argv)
{
	assert(argc == 2 && !chdir(argv[1]));
	history_set_root("history");
	gba_state_bios_folder(".");
	image_a[0] = image_b[0] = GBA_BIOS_RESET_BYTE;
	image_a[0x3d0] = image_b[0x3d0] = 1;  /* exercises the released HALTCNT comparison */
	image_b[sizeof(image_b) - 1] = 1;
	unsigned char buf[36000];
	reg[15] = 0x08000000;
	core_size = make_state(buf);

	write_image(image_a);
	begin(0);
	crc_a = gba_state_bios_file_crc();
	assert(crc_a);
	stamp = true;
	assert(bb_save_state(1, true));
	assert(bb_save_state(BB_SLOT_UNDO, true));
	assert(bb_save_flush());
	gba_state_bios_stamp(buf, core_size);
	assert(!memcmp(buf + core_size - 17, "BBGBABIOS1", 10));
	memset(buf + core_size - 5, 0, 4);
	const char *why;
	assert(gba_state_bios_prepare(buf, core_size, &why) == GBA_STATE_BIOS_REFUSE && why);
	gba_state_bios_stamp(buf, core_size);
	const unsigned before_rewind = bios_opens;
	assert(gba_state_bios_check(buf, core_size, &why) == GBA_STATE_BIOS_SAME && !why);
	memcpy(bios_rom, open_gba_bios_rom, sizeof(bios_rom));
	gba_state_bios_session();
	assert(gba_state_bios_check(buf, core_size, &why) == GBA_STATE_BIOS_REFUSE && why);
	assert(bios_opens == before_rewind);
	assert(bb_save_end(false));

	check_gba_folder();
	check_gba_folder_states();
	check_release_parity();
	check_changed_file(REPLACE);
	check_changed_file(REMOVE);
	puts("PASS: GBA board restore uses staged bytes after replacement or removal with one BIOS open");
	check_refused_board(true);
	check_refused_board(false);
	puts("PASS: preflight refusal leaves Undo, postcard, dirty battery and existing or absent RTC unchanged");
	check_unavailable_memory();
	return 0;
}
