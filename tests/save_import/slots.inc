/* Use the production picker and generation engine on gen_tx's fault card. */
#include "../../app/save_convert/save_convert.h"
#include "bb_progress_files.h"
#include <zlib.h>
#define DROP BBP_SAVE_IMPORT_DIR "/from.sav"
#define OTHER BBP_SAVE_IMPORT_DIR "/second.sav"
#define ROM SAVES "/test.nes"
#define IMPORTED GAME "/Slot 2/Game.sav"
#define ORIGINAL SAVES "/Backups/nes-Game-2/Original save.bin"

static unsigned char save_bytes[8192];
static bbp_game import_game = {.system = "nes", .key = "Game", .progress_dir = GAME, .save_name = "Game"};
static int questions, notices, cancel_at, target_row, allocations, deny_alloc;
static bool change_source, imported, read_error, list_error;
static const char *notice;
static unsigned import_mask;
static bool switch_mode;
static unsigned listings, order_questions;
static int byte_order;
#include "browser.inc"
#include "../../overlays/save_slots/import_details.h"

static bool import_ports(const char *dir, unsigned *mask, bool *change)
{
	assert(!strcmp(dir, GAME));
	*mask = import_mask;
	*change = switch_mode;
	return true;
}

static bool import_identity_empty;
static bool import_identity(const char *rom, const char *base, char *name, size_t cap, char serial[10])
{
	assert(!strcmp(rom, custom_rom ? custom_rom : ROM) && !base && cap > 4);
	strcpy(name, "Game");
	if (import_identity_empty) serial[0] = 0;
	else strcpy(serial, "SLUS00594");
	return true;
}

static void import_setup(void)
{
	setup(false);
	import_game.system = "nes";
	import_mask = 2;
	switch_mode = false;
	listings = order_questions = 0;
	unsigned char rom[16400] = {'N','E','S',26,1,0,2};
	fk_put(ROM, rom, sizeof rom);
	for (unsigned i = 0; i < sizeof save_bytes; i++) save_bytes[i] = (i * 17 + i / 100);
	fk_mkdir_p(BBP_SAVE_IMPORT_DIR "/ignored");
	fk_put(BBP_SAVE_IMPORT_DIR "/ignored/inner.sav", "inner", 5);
	fk_put(DROP, save_bytes, sizeof save_bytes);
	fk_put(OTHER, "other", 5);
	fk_put(GAME "/Slot 1/Continue.state", "here", 4);
	fk_put(GAME "/Slot 1/Game.rtc", "rtc", 3);
	fk_put(GAME "/Slot 1/Postcard 1.state", "pic", 3);
	fk_settle();
	target_row = 1;
	questions = notices = cancel_at = allocations = deny_alloc = 0;
	change_source = imported = read_error = list_error = false;
	notice = NULL;
}

static int choose_list_import(const char *title, const char *eyebrow, const char *empty_msg,
	const bb_slot_pick_item *items, int count, int initial)
{
	assert(title && eyebrow && empty_msg && initial == 0);
	if (browsing || scan_test_mode) return browser_choose(title, eyebrow, empty_msg, items, count, initial);
	if (++questions == cancel_at) return -1;
	assert(!strcmp(title, "Found saves"));
	if (list_error) return -1;
	int idx = find_item_label(items, count, "from.sav");
	if (idx < 0) return -1;
	assert(strstr(items[idx].value, "Import"));
	return idx;
}

static int choose_import(const char *title, const char *message, const char *const *rows, int n, int lit)
{
	assert(title && message && n && lit >= 0 && lit < n);
	assert(strlen(message) >= 2 && !strcmp(message + strlen(message) - 2, "\n\n"));
	for (int i = 0; i < n; i++) assert(rows[i] && rows[i][0]);
	if (!strcmp(title, "Memory card 1")) {
		assert((switch_mode || (target_row == 0 && (import_mask & 1u))) &&
			strstr(message, "Libretro (Default)") && !strcmp(rows[1], "Back"));
		return 0;
	}
	if (!strcmp(title, "Where did you save?")) {
		assert(n == 3 && lit == 2 && !strcmp(rows[0], "mGBA, VBA-M or gpSP") && !strcmp(rows[1], "3DS VC or open_agb_firm") &&
		       !strcmp(rows[2], "Back") && strstr(message, "Virtual Console"));
		order_questions++;
		return byte_order;
	}
	if (++questions == cancel_at) return -1;
	char want[32];
	snprintf(want, sizeof want, "Import into Slot %d?", target_row + 1);
	assert(!strncmp(title, "Import into Slot ", 17) && n == 3 && !strcmp(rows[2], "Back"));
	if (strcmp(title, want) != 0) return 1; /* Change slot in-place */
	if (browsing) {
		assert(strstr(message, "File: My very long"));
		return 0;
	}
	assert(strstr(message, "File: from.sav") && !strchr(message, '#'));
	if (!strcmp(import_game.system, "ps1")) assert(strstr(message, "128 KB · Dec 15"));
	if (!strcmp(import_game.system, "nes")) assert(strstr(message, "8 KB · Dec 15"));
	if (target_row == 0 && strstr(message, "Earlier saves"))
		assert(!strcmp(rows[0], "Replace") && lit == 2);
	else
		assert(!strcmp(rows[0], "Import") && lit == 0);
	if (change_source) fk_put(DROP, "replacement", 11);
	return 0;
}

static void alert_import(const char *title, const char *text, bool game_visible)
{
	assert(title && text && !game_visible);
	notice = text;
	notices++;
}

static bbfs_rc import_open(const char *path, bbfs_file **f)
{
	assert(strcmp(path, OTHER) && !strstr(path, "inner.sav"));
	if (read_error && !strcmp(path, DROP)) return BBFS_ERR;
	return bbfs_open_read(path, f);
}

static bbfs_rc import_listing(const char *path, bbfs_visit visit, void *ctx)
{
	assert(!strstr(path, "/ignored"));
	if (!strcmp(path, BBP_SAVE_IMPORT_DIR)) listings++;
	else if ((browsing || huge_dir_mode) && !strncmp(path, "sdmc:/", 6) &&
	         ((card_removed && strncmp(path, BBP_ROOT, strlen(BBP_ROOT))) ||
	          !strcmp(path, "sdmc:/") || !strcmp(path, "sdmc:/Bad") || !strcmp(path, "sdmc:/Games") ||
	          (huge_dir_mode && !strcmp(path, "sdmc:/saves"))))
		return browser_listing(path, visit, ctx);
	if (list_error && !strcmp(path, BBP_SAVE_IMPORT_DIR)) return BBFS_ERR;
	return bbfs_list(path, visit, ctx);
}

/* A simulated reboot unwinds through longjmp. Track the picker's large
 * allocations so repeating a cut doesn't exhaust the test machine. */
static void *buffers[4];
static void import_free(void *p)
{
	for (unsigned i = 0; i < 4; i++)
		if (p == buffers[i]) buffers[i] = NULL;
	free(p);
}

static void *import_alloc(size_t size)
{
	assert(size <= BB_SC_MAX_INPUT_BYTES);
	assert(++allocations <= 4);
	return buffers[allocations-1] = allocations == deny_alloc ? NULL : malloc(size);
}

static unsigned zip_size, zip_pos, zip_stop, zip_last, zip_closes;
static bool bad_crc, late_tag;
static void *mock_open(const char *name, uint64_t *size)
{
	assert(!strcmp(name, "test.zip"));
	*size = zip_size;
	zip_pos = zip_last = zip_closes = 0;
	return &zip_pos;
}
static int mock_read(void *zip, void *dest, unsigned n)
{
	assert(zip == &zip_pos && n <= BB_SC_GBA_BYTES);
	if (zip_pos == zip_size) return 0;
	assert(n <= zip_size - zip_pos);
	memset(dest, 0, n);
	unsigned at = late_tag ? (5u << 20) + 256 : 256;
	if (zip_pos <= at && zip_pos + n > at + 10)
		memcpy((char *)dest + (at - zip_pos), "FLASH1M_V", 9);
	zip_pos += n;
	return (int)n;
}
static int mock_end(void *zip)
{
	assert(zip == &zip_pos && !zip_closes++);
	return bad_crc;
}
static int mock_close(void *zip)
{
	assert(zip == &zip_pos && zip_closes++ == 1);
	return 0;
}
static bool mock_poll(unsigned done, unsigned total)
{
	if (!total) {
		scan_polls++;
		return !scan_cancel_mode;
	}
	assert(total == zip_size && done >= zip_last && done - zip_last <= BB_SC_GBA_BYTES);
	zip_last = done;
	return done < zip_stop;
}
static bb_save_slots_imports import_io;
static bbg_result import_run(bb_slot_action action)
{
	import_io = overlay_io;
	import_io.import_ports = import_ports;
	import_io.identity = import_identity;
	import_io.open_read = import_open;
	import_io.read = bbfs_read;
	import_io.close = bbfs_close;
	import_io.alloc = import_alloc;
	import_io.free = import_free;
	import_io.list = import_listing;
	import_io.date = test_date;
	import_io.last_folder = &remembered;
	if (zip_size || scan_cancel_mode) {
		import_io.reading = mock_poll;
	}
	if (zip_size) {
		import_io.zip_open = mock_open;
		import_io.zip_read = mock_read;
		import_io.zip_end = mock_end;
		import_io.zip_close = mock_close;
	}
	const bb_slot_picker picker = {custom_rom ? custom_rom : zip_size ? "test.zip" : ROM, "Test game",
		choose_import, alert_import, choose_list_import};
	bb_slot_request req = {.owner = &game, .game = &import_game, .action = action, .picker = &picker, .target = 2};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof import_io, &import_io};
	bbg_result r = bb_save_slots_entry(&imp, &req);
	imported = req.confirmed;
	return r;
}

static void import_assert_bytes(const char *path, const void *expected, size_t n)
{
	const unsigned char *bytes;
	size_t size;
	assert(fk_get(path, &bytes, &size) && size == n && !memcmp(bytes, expected, n));
}

enum { CUT_NES, CUT_GBA, CUT_PS1 };
static int cut_system;
static unsigned char big_save[BB_SC_CARD_BYTES];

static void import_verify_card(void)
{
	bbg_test_reboot();
	take_lease();
	assert(import_run(BB_SLOT_RECOVER) == BBG_OK);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 1 && !m.slot[2].generation);
	unsigned g = m.slot[1].generation;
	assert((!g && !m.revision) || (g == 2 && m.revision == 1));
	assert(!fk_exists(GAME "/.bb-slot-build") && !fk_exists(GAME "/" BBP_SLOT_JOURNAL));
	const char *original = cut_system == CUT_PS1 ? SAVES "/Backups/ps1-Game-2/Original save.bin" :
		cut_system == CUT_GBA ? SAVES "/Backups/gba-Game-2/Original save.bin" : ORIGINAL;
	const unsigned char *source = cut_system ? big_save : save_bytes;
	size_t bytes = cut_system ? sizeof big_save : sizeof save_bytes;
	assert(fk_exists(GAME "/Slot 2") == !!g && fk_exists(original) == !!g);
	import_assert_bytes(DROP, source, bytes);
	if (cut_system == CUT_PS1) {
		import_assert_bytes(SHARED_2, shared_card, sizeof shared_card);
		assert(fk_exists(PRIVATE_MODE) == !!g);
		if (g) import_assert_bytes(GAME "/Slot 1/Memory card 2.mcr", shared_card, sizeof shared_card);
	}
	import_assert_bytes(OTHER, "other", 5);
	import_assert_bytes(GAME "/Slot 1/Game.sav", "battery", 7);
	import_assert_bytes(GAME "/Slot 1/Game.rtc", "rtc", 3);
	import_assert_bytes(GAME "/Slot 1/Continue.state", "here", 4);
	import_assert_bytes(GAME "/Slot 1/Postcard 1.state", "pic", 3);
	assert(import_run(BB_SLOT_PLAY) == (g ? BBG_OK : BBG_HOLD));
	if (!g) return;
	import_assert_bytes(original, source, bytes);
	if (cut_system == CUT_PS1) {
		import_assert_bytes(GAME "/Slot 2/Memory card 1.mcr", source, bytes);
		assert(!fk_exists(GAME "/Slot 2/.battery.seal") && !fk_exists(GAME "/Slot 2/Memory card 2.mcr"));
		return;
	}
	import_assert_bytes(IMPORTED, source, bytes);
	assert(!fk_exists(GAME "/Slot 2/Continue.state") && !fk_exists(GAME "/Slot 2/Game.rtc"));
	const unsigned char *data;
	size_t len;
	assert(fk_get(GAME "/Slot 2/.battery.seal", &data, &len) && len == sizeof(bbp_battery_seal));
	bbp_battery_seal s;
	memcpy(&s, data, len);
	assert(!memcmp(s.magic, BBP_BATTERY_SEAL_MAGIC, 8) && s.next_size == bytes);
	assert(s.crc == crc32(0, data, offsetof(bbp_battery_seal, crc)));
	uint64_t fnv;
	uint32_t crc;
	bbg_hash_mem(source, bytes, &crc, &fnv);
	assert(s.next_crc == crc && s.next_fnv == fnv && s.prev_size == s.next_size &&
	       s.prev_crc == crc && s.prev_fnv == fnv);
}


static void setup_large_import(void)
{
	memset(big_save, 0, sizeof big_save);
	if (cut_system == CUT_PS1) {
		import_game.system = "ps1";
		fk_put(GAME "/game.id", "ps1:Game", 8);
		assert(bbg_set_strong(&game, "ps1:Game", 8));
		memcpy(big_save, "MC", 2);
		memcpy(big_save + 138, "BASLUS-00594", 12);
		for (int i = 0; i < 16; i++) {
			unsigned char *e = big_save + 128*i;
			if (i) {
				e[0] = i == 1 ? 0x51 : 0xa0;
				e[5] = i == 1 ? 32 : 0;
				e[8] = e[9] = 255;
			}
			for (int j = 0; j < 127; j++) e[127] ^= e[j];
		}
		memset(shared_card, 17, sizeof shared_card);
		fk_put(SHARED_2, shared_card, sizeof shared_card);
	} else {
		import_game.system = "gba";
		static unsigned char rom[16384];
		strcpy((char *)rom + 256, "FLASH1M_V");
		fk_put(ROM, rom, sizeof rom);
		big_save[0] = 57;
	}
	fk_put(DROP, big_save, sizeof big_save);
	fk_settle();
}

static bool import_interrupt(unsigned long cut)
{
	import_setup();
	if (cut_system) setup_large_import();
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		for (unsigned i = 0; i < 4; i++) import_free(buffers[i]);
		return true;
	}
	fk_arm(cut, &jump);
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices && questions == 2);
	fk_disarm();
	return false;
}

static void import_fingerprint(const char *path, bool dir, const unsigned char *data, size_t n, void *ctx)
{
	uint64_t *sig = ctx, fnv;
	uint32_t crc;
	bbg_hash_mem(path, strlen(path), &crc, &fnv);
	*sig = (*sig ^ fnv ^ dir) * 1099511628211ull;
	if (!dir) {
		bbg_hash_mem(data, n, &crc, &fnv);
		*sig = (*sig ^ fnv ^ n) * 1099511628211ull;
	}
}

static bool import_recover_cut(unsigned long first, unsigned drop, int tear, unsigned long cut)
{
	assert(import_interrupt(first));
	fk_crash(drop, tear);
	bbg_test_reboot();
	take_lease();
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	assert(import_run(BB_SLOT_RECOVER) == BBG_OK);
	fk_disarm();
	return false;
}

static unsigned long import_nested(unsigned long first, unsigned drop, int tear)
{
	static uint64_t seen[2048];
	static unsigned used;
	uint64_t sig = fk_window_sig();
	fk_walk(import_fingerprint, &sig);
	for (unsigned i = 0; i < used; i++)
		if (seen[i] == sig) return 0;
	assert(used < sizeof seen / sizeof *seen);
	seen[used++] = sig;
	assert(!import_recover_cut(first, drop, tear, 0));
	unsigned long calls = fk_calls(), cases = 0;
	for (unsigned long cut = 1; cut <= calls; cut++) {
		assert(import_recover_cut(first, drop, tear, cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++) {
			for (int t = 0; t < tears; t++) {
				if (mask || t) assert(import_recover_cut(first, drop, tear, cut));
				fk_crash(mask, t);
				import_verify_card();
				cases++;
			}
		}
	}
	return cases;
}

static void import_cuts(bool nested)
{
	assert(!import_interrupt(0));
	unsigned long count = fk_calls(), cases = 0;
	import_verify_card();
	for (unsigned long cut = 1; cut <= count; cut++) {
		assert(import_interrupt(cut));
		unsigned masks = 1u << fk_window();
		int tears = fk_open_writers() ? FK_TEARS : 1;
		for (unsigned mask = 0; mask < masks; mask++) {
			for (int tear = 0; tear < tears; tear++) {
				if (mask || tear) assert(import_interrupt(cut));
				fk_crash(mask, tear);
				if (nested) cases += import_nested(cut, mask, tear);
				else import_verify_card();
			}
		}
	}
	printf("import_cuts: %lu file calls, %lu cuts during recovery, dropped directory operations and torn writers pass\n", count, cases);
}

#define FAILED_DIR SAVES "/Backups/nes-Game-2/Failed import"
static bool damage_cut(unsigned long at, unsigned which, unsigned long cut)
{
	assert(import_interrupt(at));
	fk_crash(0, 0);
	fk_put(which == 0 ? IMPORTED : which == 1 ? ORIGINAL : GAME "/Slot 2/.battery.seal", "bad", 3);
	fk_settle();
	bbg_test_reboot();
	take_lease();
	jmp_buf jump;
	if (setjmp(jump)) {
		fk_disarm();
		return true;
	}
	fk_arm(cut, &jump);
	assert(import_run(BB_SLOT_RECOVER) == BBG_OK);
	fk_disarm();
	return false;
}

static void import_damage(void)
{
	assert(!import_interrupt(0));
	unsigned long at = 0, cases = 0;
	for (unsigned long i = 1; i <= fk_calls(); i++) {
		const fk_call *call = fk_trace(i);
		if (call->kind == FK_OPEN && !strcmp(call->a, IMPORTED)) { at = i; break; }
	}
	assert(at);
	for (unsigned which = 0; which < 3; which++) {
		const char *path = which == 0 ? FAILED_DIR "/Game.sav" : which == 1 ? ORIGINAL : FAILED_DIR "/.battery.seal";
		assert(!damage_cut(at, which, 0));
		unsigned long calls = fk_calls();
		for (unsigned long cut = 1; cut <= calls; cut++) {
			assert(damage_cut(at, which, cut));
			unsigned masks = 1u << fk_window();
			int tears = fk_open_writers() ? FK_TEARS : 1;
			for (unsigned mask = 0; mask < masks; mask++) for (int t = 0; t < tears; t++) {
				if (mask || t) assert(damage_cut(at, which, cut));
				fk_crash(mask, t);
				bbg_test_reboot();
				take_lease();
				unsigned num = 1;
				uint32_t gen;
				bb_slot_manifest m;
				assert(import_run(BB_SLOT_RECOVER) == BBG_OK);
				assert(bb_slot_read(&game, &num, &gen, &m) == BBG_OK && gen == 1 && !m.slot[1].generation);
				assert(!fk_exists(GAME "/Slot 2") && fk_exists(FAILED_DIR ".id"));
				import_assert_bytes(path, "bad", 3);
				questions = allocations = 0;
				assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported);
				import_assert_bytes(path, "bad", 3);
				import_assert_bytes(IMPORTED, save_bytes, sizeof save_bytes);
				import_assert_bytes(GAME "/Slot 1/Game.sav", "battery", 7);
				import_assert_bytes(DROP, save_bytes, sizeof save_bytes);
				cases++;
			}
		}
	}
	printf("import_damage: %lu recovery cuts and retries pass\n", cases);
}

static void import_slot1_and_replace(void)
{
	/* 1. Unplayed Slot 1 (empty Slot 1/ dir) counts as Empty and receives import by default! */
	setup(false);
	import_game.system = "nes";
	unsigned char rom[16400] = {'N','E','S',26,1,0,2};
	fk_put(ROM, rom, sizeof rom);
	for (unsigned i = 0; i < sizeof save_bytes; i++) save_bytes[i] = (unsigned char)(i * 13 + 7);
	fk_remove(GAME "/Slot 1/Game.sav"); /* Remove setup()'s battery so Slot 1 is truly unplayed! */
	fk_put(DROP, save_bytes, sizeof save_bytes);
	fk_settle();
	target_row = 0; /* Slot 1 */
	questions = notices = cancel_at = allocations = deny_alloc = 0;
	change_source = imported = read_error = list_error = false;
	notice = NULL;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices && questions == 2);
	bb_slot_manifest m;
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 2 && bb_slot_active(&m) == 1);
	import_assert_bytes(GAME "/Slot 1/Game.sav", save_bytes, sizeof save_bytes);
	/* Empty unplayed Slot 1 was discarded, NOT left cluttering Earlier saves! */
	bb_slot_removed removed[BB_SLOT_REMOVED_LIMIT];
	bb_slot_request rq = {.owner = &game, .game = &import_game, .action = BB_SLOT_REMOVED,
		.removed_out = removed, .removed_cap = BB_SLOT_REMOVED_LIMIT};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof import_io, &import_io};
	assert(bb_save_slots_entry(&imp, &rq) == BBG_OK && rq.removed_count == 0);

	/* 2. Replace on a genuinely played Slot 1: old save goes safely to Earlier saves! */
	import_setup();
	target_row = 0; /* Switch from default Slot 2 to played Slot 1 -> Replace */
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 2 && bb_slot_active(&m) == 1);
	import_assert_bytes(GAME "/Slot 1/Game.sav", save_bytes, sizeof save_bytes);
	rq.removed_count = 0;
	assert(bb_save_slots_entry(&imp, &rq) == BBG_OK && rq.removed_count == 1 && removed[0].generation == 1);

	/* 3. Replace when Earlier saves is full (16 entries): refused safely, ZERO data lost! */
	import_setup();
	for (unsigned i = 1; i <= BB_SLOT_REMOVED_LIMIT; i++) {
		char dir[256];
		snprintf(dir, sizeof dir, BBP_PROGRESS_BACKUPS_DIR "/" BBP_REMOVED_SLOTS_NAME "/GBA/Game/%u", 100u + i);
		fk_mkdir_p(dir);
	}
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && notices == 1 && strstr(notice, "Earlier saves is full"));
	import_assert_bytes(GAME "/Slot 1/Game.sav", "battery", 7);
	puts("import_slot1_and_replace: unplayed Slot 1 empty, Replace to Earlier saves, full Earlier saves fail-closed PASS");
}

static void import_scanner_cases(void)
{
	/* 1. Auto-create Saves/Import when absent + No saves found guidance */
	setup(false);
	import_game.system = "gba";
	fk_mkdir_p("sdmc:/roms/gba");
	custom_rom = "sdmc:/roms/gba/Super Game (USA) [Rev 1].gba";
	assert(!fk_exists(BBP_SAVE_IMPORT_DIR));
	scan_test_mode = 4;
	allocations = notices = questions = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && !notices);
	assert(fk_exists(BBP_SAVE_IMPORT_DIR));

	/* 2. Multi-source GBA scanner: ROM folder, saves/, mGBA, open_agb_firm, RetroArch, Checkpoint + tag strip */
	fk_put("sdmc:/roms/gba/Super Game (USA) [Rev 1].sav", "a", 1);
	fk_put("sdmc:/roms/gba/saves/Super Game.sav", "b", 1);
	fk_put("sdmc:/roms/gba/Super Game.gba.sav", "c", 1);
	fk_put("sdmc:/3ds/mgba/Super Game.srm", "d", 1);
	fk_put("sdmc:/3ds/open_agb_firm/saves/Super Game (Europe).sav", "e", 1);
	fk_put("sdmc:/retroarch/cores/savefiles/mGBA/Super Game [v2].srm", "f", 1);
	fk_put("sdmc:/3ds/Checkpoint/saves/0x00123 Super Game/backup1/Super Game.sa1", "g", 1);
	fk_put("sdmc:/roms/gba/Unrelated Game.sav", "z", 1);
	fk_settle();
	scan_test_mode = 1;
	allocations = notices = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && !notices);

	/* 3. PS1 <serial>*.mcd matching (DuckStation) + PSX3D */
	setup(false);
	import_game.system = "ps1";
	custom_rom = "sdmc:/roms/ps1/Chrono Cross (Disc 1).cue";
	fk_put("sdmc:/roms/ps1/SLUS-00594_1.mcd", "m", 1);
	fk_put("sdmc:/3ds/PSX3D/saves/SLUS00594.mcr", "p", 1);
	fk_settle();
	scan_test_mode = 2;
	allocations = notices = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && !notices);

	/* 4. 10,000-entry directory cap (stops at 256 per dir) */
	setup(false);
	import_game.system = "nes";
	custom_rom = ROM;
	huge_dir_mode = true;
	huge_dir_visits = 0;
	scan_test_mode = 3;
	allocations = notices = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && !notices);
	huge_dir_mode = false;

	/* 5. B cancel during scan (zero writes, immediate exit) */
	import_setup();
	scan_test_mode = 0;
	scan_cancel_mode = true;
	scan_polls = 0;
	unsigned long before = fk_writes();
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && !notices && scan_polls == 1 && fk_writes() == before);
	scan_cancel_mode = false;
	custom_rom = NULL;
	puts("import_scanner: auto-create Import, multi-emulator, tag-strip, PS1 serial, 10k cap, cancel PASS");
}

static bbg_result import_play_slot(unsigned target)
{
	bb_slot_request req = {.owner = &game, .game = &import_game, .action = BB_SLOT_PLAY, .target = target};
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof import_io, &import_io};
	return bb_save_slots_entry(&imp, &req);
}

static void import_ps1_slot1_shared_card2(void)
{
	bb_slot_manifest m;
	bb_slot_removed removed[BB_SLOT_REMOVED_LIMIT];
	bb_slot_request rq = {.owner = &game, .game = &import_game, .action = BB_SLOT_REMOVED,
		.removed_out = removed, .removed_cap = BB_SLOT_REMOVED_LIMIT};
	unsigned char mode2 = 2, mode3 = 3;
	int prev_cut = cut_system;
	cut_system = CUT_PS1;

	/* 1. Never-played PS1 Slot 1 Import on default Shared Memory Card 2. */
	import_setup();
	setup_large_import();
	fk_remove(GAME "/Slot 1/Game.sav");
	fk_remove(GAME "/Slot 1/Continue.state");
	fk_remove(GAME "/Slot 1/Game.rtc");
	fk_remove(GAME "/Slot 1/Postcard 1.state");
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 2 && bb_slot_active(&m) == 1);
	import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", big_save, sizeof big_save);
	import_assert_bytes(GAME "/Slot 1/Memory card 2.mcr", shared_card, sizeof shared_card);
	import_assert_bytes(SHARED_2, shared_card, sizeof shared_card);
	import_assert_bytes(PRIVATE_MODE, &mode2, 1);
	bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof import_io, &import_io};
	rq.removed_count = 0;
	assert(bb_save_slots_entry(&imp, &rq) == BBG_OK && rq.removed_count == 0);
	assert(import_play_slot(0) == BBG_OK && import_play_slot(1) == BBG_OK);

	/* 2. Never-played PS1 with unreadable disc serial fails closed with zero writes. */
	import_setup();
	setup_large_import();
	import_identity_empty = true;
	target_row = 0;
	unsigned long writes = fk_writes();
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && notices == 1 && strstr(notice, "disc number"));
	import_identity_empty = false;
	assert(fk_writes() == writes && !fk_exists(PRIVATE_MODE));
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 1);

	/* 3. Played PS1 Slot 1 Replace on default Shared Memory Card 2 archives gen 1 and provisions Card 2. */
	import_setup();
	setup_large_import();
	fk_put(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 2 && bb_slot_active(&m) == 1);
	import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", big_save, sizeof big_save);
	import_assert_bytes(GAME "/Slot 1/Memory card 2.mcr", shared_card, sizeof shared_card);
	import_assert_bytes(SHARED_2, shared_card, sizeof shared_card);
	import_assert_bytes(PRIVATE_MODE, &mode2, 1);
	rq.removed_count = 0;
	assert(bb_save_slots_entry(&imp, &rq) == BBG_OK && rq.removed_count == 1 && removed[0].generation == 1);
	assert(import_play_slot(0) == BBG_OK && import_play_slot(1) == BBG_OK);

	/* 4. Second Replace on already-private Slot 1 (gen 2 -> gen 3) keeps private mode 2. */
	questions = notices = allocations = 0;
	imported = false;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 3 && bb_slot_active(&m) == 1);
	import_assert_bytes(PRIVATE_MODE, &mode2, 1);
	rq.removed_count = 0;
	assert(bb_save_slots_entry(&imp, &rq) == BBG_OK && rq.removed_count == 2);
	assert(import_play_slot(0) == BBG_OK && import_play_slot(1) == BBG_OK);

	/* 5. Played PS1 Slot 1 Replace when pcsx-card2.mcd is absent starts with a blank private Card 2. */
	import_setup();
	setup_large_import();
	fk_remove(SHARED_2);
	fk_put(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
	import_assert_bytes(PRIVATE_MODE, &mode2, 1);
	assert(!fk_exists(GAME "/Slot 1/Memory card 2.mcr"));
	assert(import_play_slot(0) == BBG_OK && import_play_slot(1) == BBG_OK);

	/* 6. Leftover pcsx-card2.mcd.bak fails closed and restores gen 1. */
	import_setup();
	setup_large_import();
	fk_remove(SHARED_2);
	fk_put(SHARED_2 ".bak", "stale", 5);
	fk_put(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_HOLD && !imported);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 1 && !fk_exists(PRIVATE_MODE));
	import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);

	/* 7. Wrong-size pcsx-card2.mcd fails closed and restores gen 1. */
	import_setup();
	setup_large_import();
	fk_put(SHARED_2, "short", 5);
	fk_put(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_HOLD && !imported);
	assert(bb_slot_load(&game, &m) == BBG_OK && m.slot[0].generation == 1 && !fk_exists(PRIVATE_MODE));
	import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);

	/* 8. Both ports shared (mask 3): imported .mcr stays on Card 1, pcsx-card2.mcd copied to Card 2. */
	import_setup();
	setup_large_import();
	import_mask = 3;
	fk_put(BBP_SAVES_DIR "/pcsx-card1.mcd", "other-shared-card1", 18);
	fk_put(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
	import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", big_save, sizeof big_save);
	import_assert_bytes(GAME "/Slot 1/Memory card 2.mcr", shared_card, sizeof shared_card);
	import_assert_bytes(PRIVATE_MODE, &mode3, 1);

	/* 9. Power-cut recovery across played PS1 Slot 1 Replace on Shared Card 2. */
	import_setup();
	setup_large_import();
	fk_put(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
	fk_settle();
	target_row = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
	unsigned long calls = fk_calls();
	for (unsigned long cut = 1; cut <= calls; cut++) {
		import_setup();
		setup_large_import();
		fk_put(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
		fk_settle();
		target_row = 0;
		jmp_buf jump;
		if (setjmp(jump)) {
			fk_disarm();
			for (unsigned i = 0; i < 4; i++) import_free(buffers[i]);
			fk_crash(0, 0);
			bbg_test_reboot();
			take_lease();
			assert(import_run(BB_SLOT_RECOVER) == BBG_OK);
			assert(!fk_exists(GAME "/.bb-slot-build") && !fk_exists(GAME "/" BBP_SLOT_JOURNAL));
			import_assert_bytes(SHARED_2, shared_card, sizeof shared_card);
			assert(bb_slot_load(&game, &m) == BBG_OK);
			if (m.slot[0].generation == 2) {
				import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", big_save, sizeof big_save);
				import_assert_bytes(GAME "/Slot 1/Memory card 2.mcr", shared_card, sizeof shared_card);
				import_assert_bytes(PRIVATE_MODE, &mode2, 1);
				assert(import_play_slot(0) == BBG_OK && import_play_slot(1) == BBG_OK);
			} else if (m.slot[0].generation == 1) {
				import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", "old-card1", 9);
				assert(!fk_exists(PRIVATE_MODE));
			} else {
				assert(!m.slot[0].generation); /* Between REMOVE and INSTALL: gen 1 is in Removed slots. */
				rq.removed_count = 0;
				assert(bb_save_slots_entry(&imp, &rq) == BBG_OK && rq.removed_count == 1 && removed[0].generation == 1);
			}
			continue;
		}
		fk_arm(cut, &jump);
		assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && !notices);
		fk_disarm();
	}
	cut_system = prev_cut;
	printf("import_ps1_slot1_shared_card2: never-played, fail-closed, replace, second replace, absent/bak/bad-size, mask 3, %lu cuts PASS\n", calls);
}

static bbfs_rc picture_listing(const char *path, bbfs_visit visit, void *ctx)
{
	assert(!strcmp(path,"sdmc:/"));
	const char *names[] = {"a.PNG","b.JPG","c.Jpeg","d.bmp","skip.sav","skip.png.zip","../bad.png"};
	for (unsigned i=0;i<sizeof(names)/sizeof(names[0]);i++) assert(visit(names[i],false,ctx));
	return BBFS_OK;
}

static int choose_picture(const char *title,const char *eyebrow,const char *empty,
                          const bb_slot_pick_item *items,int count,int initial)
{
	assert(title && eyebrow && empty && !initial && count==4);
	assert(!strcmp(items[0].label,"a.PNG") && !strcmp(items[3].label,"d.bmp"));
	return 2;
}

static void picture_without_save(void)
{
	bb_save_slots_imports io=overlay_io;
	io.alloc=malloc;io.free=free;io.list=picture_listing;
	bb_slot_picker picker={.choose=choose_picture,.alert=alert_import};
	char path[BBG_PATH];
	bb_slot_request req={.action=BB_SLOT_PICTURE,.picker=&picker,.picture=path};
	bb_overlay_imports imp={BB_SAVE_SLOTS_ABI,sizeof io,&io};
	unsigned long before=fk_writes();
	assert(bb_save_slots_entry(&imp,&req)==BBG_OK && req.confirmed);
	assert(!strcmp(path,"sdmc:/c.Jpeg") && fk_writes()==before);
}

static void import_refusals(void)
{
	import_slot1_and_replace();
	import_ps1_slot1_shared_card2();
	import_scanner_cases();
	import_setup();
	picture_without_save();
	fk_mkdir_p(FOREIGN_DIR);
	fk_put(FOREIGN_FILE, save_bytes, sizeof save_bytes);
	fk_mkdir_p("sdmc:/3ds/BreadBox/saves");
	fk_settle();
	browsing = true;
	browser_step = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && browser_step == 12 && notices == 1);
	assert(remembered && !strcmp(remembered, FOREIGN_DIR));
	import_assert_bytes(FOREIGN_FILE, save_bytes, sizeof save_bytes);
	import_assert_bytes(IMPORTED, save_bytes, sizeof save_bytes);
	import_assert_bytes(ORIGINAL, save_bytes, sizeof save_bytes);
	allocations = 0;
	unsigned long before = fk_writes();
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && browser_step == 18 && fk_writes() == before);
	card_removed = true;
	allocations = notices = browser_reads = 0;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && browser_step == 20);
	assert(notices == 1 && fk_writes() == before);
	card_removed = false;
	import_free(remembered);
	remembered = NULL;
	browsing = false;
	puts("import_browser: Round-15 list, system folder filter, extension filter, /3ds/BreadBox/saves, B up to Found saves PASS");
	for (int i = 1; i <= 2; i++) {
		import_setup();
		cancel_at = i;
		unsigned long writes = fk_writes();
		assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && !notices && fk_writes() == writes);
		import_setup();
		deny_alloc = i;
		assert(import_run(BB_SLOT_IMPORT) != BBG_OK || notices);
		assert(!imported && !fk_exists(IMPORTED));
	}
	import_setup();
	change_source = true;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && notices);
	import_assert_bytes(DROP, "replacement", 11);
	import_setup();
	read_error = true;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && notices && questions == 1);
	import_setup();
	list_error = true;
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported && questions == 1);
	import_setup();
	fk_free = 1;
	assert(import_run(BB_SLOT_IMPORT) == BBG_NO_SPACE && !imported && !fk_exists(IMPORTED));
	fk_free = UINT64_MAX / 2;
	import_setup();
	fk_mkdir_p(GAME "/Slot 2");
	fk_put(IMPORTED, "other", 5);
	assert(import_run(BB_SLOT_IMPORT) == BBG_HOLD && !imported);
	import_assert_bytes(IMPORTED, "other", 5);
	import_setup();
	static unsigned char large[BB_SC_MAX_INPUT_BYTES + 1];
	fk_put(DROP, large, sizeof large);
	fk_put(BBP_SAVE_IMPORT_DIR "/big.sav", large, sizeof large);
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !imported);
	import_setup();
	fk_put(DROP, large, sizeof large - 1);
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && notices && allocations == 3 && !imported);
	import_setup();
	fail_put_suffix = "Original save.bin";
	assert(import_run(BB_SLOT_IMPORT) == BBG_NO_SPACE && !imported && !fail_put_suffix);
	import_verify_card();
	bb_save_slots_io = &overlay_io;
}

static void import_ui_model(void)
{
	static const struct { unsigned size; const char *text; } cases[] = {
		{0,"0 bytes"}, {1023,"1023 bytes"}, {1024,"1 KB"}, {8192,"8 KB"}, {32768,"32 KB"},
		{131072,"128 KB"}, {1048575,"1023 KB"}, {1048576,"1.0 MB"}, {1572864,"1.5 MB"},
		{33554432,"32.0 MB"}
	};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		char actual[64], expected[64];
		import_details(snprintf, actual, cases[i].size, "Dec 15 2025", 0);
		snprintf(expected, sizeof expected, "%s · Dec 15 2025", cases[i].text);
		assert(!strcmp(actual, expected));
	}
	import_setup();
	assert(import_run(BB_SLOT_RECOVER) == BBG_OK && !listings);
	assert(import_run(BB_SLOT_PLAY) == BBG_HOLD && !listings);
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && listings == 1 && questions == 2);
	import_setup();
	import_game.system = "gb";
	unsigned char gb[32768] = {[0x147] = 3, [0x149] = 2};
	for (int i = 0x134; i <= 0x14c; i++) gb[0x14d] -= gb[i] + 1;
	fk_put(ROM, gb, sizeof gb);
	assert(import_run(BB_SLOT_IMPORT) == BBG_OK && imported && questions == 2 && !notices);
	import_assert_bytes(IMPORTED, save_bytes, sizeof save_bytes);
	static unsigned char card[BB_SC_CARD_BYTES] = {'M', 'C'};
	memcpy(card + 138, "BASLUS-00594", 12);
	for (int i = 0; i < 16; i++) {
		unsigned char *e = card + 128*i;
		if (i) {
			e[0] = i == 1 ? 0x51 : 0xa0;
			e[5] = i == 1 ? 32 : 0;
			e[8] = e[9] = 255;
		}
		for (int j = 0; j < 127; j++) e[127] ^= e[j];
	}
	for (int i = 0; i < 3; i++) {
		import_setup();
		import_game.system = "ps1";
		fk_put(GAME "/game.id", "ps1:Game", 8);
		assert(bbg_set_strong(&game, "ps1:Game", 8));
		import_mask = i == 0 ? 3 : 2;
		switch_mode = i == 2;
		memset(shared_card, 49, sizeof shared_card);
		fk_put(SHARED_2, shared_card, sizeof shared_card);
		if (!i) fk_put(SHARED_1, shared_card, sizeof shared_card);
		card[149] = i == 1 ? '5' : '4';
		card[255] ^= i ? 1 : 0;
		fk_put(DROP, card, sizeof card);
		unsigned long writes = fk_writes();
		assert(import_run(BB_SLOT_IMPORT) == BBG_OK);
		if (i == 1) {
			assert(!imported && notices && questions == 1 && fk_writes() == writes);
			continue;
		}
		assert(imported && questions == 2 && !notices);
		import_assert_bytes(GAME "/Slot 2/Memory card 1.mcr", card, sizeof card);
		assert(!fk_exists(GAME "/Slot 2/.battery.seal"));
		import_assert_bytes(SHARED_2, shared_card, sizeof shared_card);
		import_assert_bytes(GAME "/Slot 1/Memory card 2.mcr", shared_card, sizeof shared_card);
		assert(!fk_exists(GAME "/Slot 2/Memory card 2.mcr"));
		if (!i) {
			import_assert_bytes(SHARED_1, shared_card, sizeof shared_card);
			import_assert_bytes(GAME "/Slot 1/Memory card 1.mcr", shared_card, sizeof shared_card);
		}
	}
	bb_save_slots_io = &overlay_io;
	puts("import_ui_model: file, slot, confirmation and publication pass");
}

static void import_containers(void)
{
	static unsigned char src[BB_SC_MAX_INPUT_BYTES], rom[16384];
	static const unsigned char footer[16] = {0x24,1,1,1,0,0,0,0x40,0x80,0,0x92,0x65};
	for (int i = 0; i < 8; i++) {
		import_setup();
		memset(src, 0, sizeof src);
		memset(rom, 0, sizeof rom);
		bool gb = i >= 6;
		import_game.system = gb ? "gb" : "gba";
		size_t ram = gb ? 32768 : BB_SC_GBA_BYTES, size = ram;
		unsigned char *payload = src;
		if (gb) {
			rom[0x147] = 0x10;
			rom[0x149] = 3;
			for (int k = 0x134; k <= 0x14c; k++) rom[0x14d] -= rom[k] + 1;
			memcpy(src + ram + 40, footer + 8, 8);
			size += i == 6 ? 44 : 48;
		} else {
			strcpy((char *)rom + 256, "FLASH1M_V");
			if (i < 2) {
				memcpy(src + ram, footer, sizeof footer);
				if (i) src[ram + 1] = 13;
				size += sizeof footer;
			} else if (i == 2) {
				memset(src + ram, 255, 8192);
				size += 8192;
			} else {
				memcpy(src, ".SAV", 4);
				src[0x30] = 1;
				src[0x51] = src[0x56] = 2;
				payload += 512;
				size += 512;
			}
		}
		payload[0] = 57;
		if (i == 4 || i == 5) {
			memcpy(src + size, src, size);
			if (i == 5) src[size + 512]++;
			size *= 2;
		}
		fk_put(ROM, rom, sizeof rom);
		fk_put(DROP, src, size);
		assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !order_questions);
		if (i == 1 || i == 5) {
			assert(!imported && notices && !fk_exists(IMPORTED));
			continue;
		}
		assert(imported && !notices);
		import_assert_bytes(IMPORTED, payload, ram);
		import_assert_bytes(gb ? SAVES "/Backups/gb-Game-2/Original save.bin" :
			SAVES "/Backups/gba-Game-2/Original save.bin", src, size);
		assert(!fk_exists(GAME "/Slot 2/Game.rtc"));
	}
}

static void import_gba_cases(void)
{
	import_containers();
	for (int test = 0; test < 5; test++) {
		import_setup();
		import_game.system = "gba";
		fk_put(DROP, big_save, sizeof big_save);
		zip_size = (test == 1 ? 512u : 32u) << 20;
		zip_stop = test == 0 ? 0 : test == 1 ? 40u << 20 : zip_size;
		late_tag = test == 4;
		if (late_tag) zip_stop = 6u << 20;
		bad_crc = test == 2;
		unsigned long writes = fk_writes();
		assert(import_run(BB_SLOT_IMPORT) == BBG_OK && zip_closes == 2);
		assert(imported == (test == 3) && notices == bad_crc);
		if (!imported) assert(fk_writes() == writes);
		if (late_tag) assert(zip_last >= zip_stop && zip_pos < zip_size && !imported);
		else if (test < 2) assert(zip_last == zip_stop && zip_pos < zip_size);
		else assert(zip_pos == zip_size);
	}
	zip_size = 0;
	late_tag = false;
	static unsigned char rom[2 << 20], src[BB_SC_GBA_BYTES], result[BB_SC_GBA_BYTES];
	static const struct { const char *tag; unsigned bytes; } cases[] = {
		{"SRAM_V", 32768}, {"FLASH_V", 65536}, {"FLASH1M_V", 131072},
		{"EEPROM_V", 512}, {"EEPROM_V", 8192},
		{"EEPROM_V", 512}, {"EEPROM_V", 8192}
	};
	for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
		unsigned chip = cases[i].bytes;
		memset(rom, 0, sizeof rom);
		strcpy((char *)rom + (i >= 5 ? (1 << 20) : 0) + 256, cases[i].tag);
		for (int pad = 0; pad < 2; pad++) {
			for (byte_order = 0; byte_order <= (chip <= 8192 ? 2 : 0); byte_order++) {
				import_setup();
				import_game.system = "gba";
				fk_put(ROM, rom, sizeof rom);
				memset(src, 255, sizeof src);
				for (unsigned j = 0; j < chip; j++) src[j] = (unsigned char)j;
				size_t size = pad ? sizeof src : chip;
				fk_put(DROP, src, size);
				assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !notices);
				assert(order_questions == (chip <= 8192));
				if (byte_order == 2) {
					assert(!imported && !fk_exists(IMPORTED));
					continue;
				}
				assert(imported && questions == 2);
				for (unsigned j = 0; j < sizeof result; j++) result[j] = src[byte_order ? j ^ 7 : j];
				import_assert_bytes(IMPORTED, result, sizeof result);
				import_assert_bytes(SAVES "/Backups/gba-Game-2/Original save.bin", src, size);
				assert(!fk_exists(GAME "/Slot 2/Game.rtc"));
			}
		}
	}
	memset(src, 42, 8192);
	for (int n = 0; n < 3; n++) {
		import_setup();
		import_game.system = "gba";
		if (n == 2) memset(rom, 0, sizeof rom);
		fk_put(ROM, rom, sizeof rom);
		fk_put(DROP, src, n == 1 ? 1024 : 8192);
		assert(import_run(BB_SLOT_IMPORT) == BBG_OK && !order_questions);
		assert(imported == (n == 0) && notices == (n != 0));
	}
	bb_save_slots_io = &overlay_io;
	puts("GBA: chip sizes, EEPROM orders, Back, equal orders, wrong length and unknown cartridge pass");
}
