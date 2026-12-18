/* GBA save states restore exactly: a state loaded into a freshly loaded game continues byte for byte like the
 * run it was saved from (work RAM, video memory, registers, pictures, sound). Usage:
 *   check ROM BIOS|- ANCHOR|- TAPE|- SAVE_AT TOTAL OUT_PREFIX A|B [STATE_FILE]
 * Mode A plays straight, saves at SAVE_AT and writes STATE_FILE. Mode B is a fresh process that loads the game, loads
 * STATE_FILE and plays on. Both write one line per frame after SAVE_AT, and a dump of the core's static data right
 * after the save (A) or the load (B): the pieces of machine state a state does not carry show up as differences.
 * GPL-2.0-or-later. */
#define _GNU_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/mman.h>
#include <unistd.h>
#include "libretro.h"
#include "gba_state_bios.h"

extern uint8_t ewram[], iwram[], vram[], bios_rom[], gamepak_backup[];
extern uint16_t io_registers[], palette_ram[], oam_ram[];
extern uint32_t reg[];
extern char __data_start[], _end[];

#ifndef __arm__
/* The host interpreter has no recompiler; the frontend file under test (gba_state_bios.c) names its caches. */
uint8_t *rom_translation_ptr, *last_rom_translation_ptr, *rom_translation_cache, *bios_swi_entrypoint;
uint32_t rom_cache_watermark;
uint8_t *block_lookup_address_arm(uint32_t pc) { (void)pc; return NULL; }
void flush_dynarec_caches(void) {}
#endif

time_t __wrap_time(time_t *out) { if (out) *out = 1700000000; return 1700000000; }

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
	const unsigned char *b = p;
	while (n--) h = (h ^ *b++) * 16777619u;
	return h;
}
static uint32_t picture, sound;
static unsigned long samples;
static unsigned frame_no;      /* the frame being run, 1-based */
static unsigned tape_len;
static unsigned *tape;
static const char *sysdir = ".";
static unsigned retropad;
static bool environment(unsigned c, void *d)
{
	switch (c) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY: *(const char **)d = sysdir; return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT: return *(enum retro_pixel_format *)d == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)d = false; return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = d;
		static const struct retro_variable s[] = {
			{"gpsp_bios", "official"}, {"gpsp_boot_mode", "game"}, {"gpsp_rtc_time_source", "deterministic"},
			{"gpsp_drc", "disabled"}, {"gpsp_color_correction", "disabled"}, {"gpsp_frame_mixing", "disabled"},
			{"gpsp_frameskip", "disabled"}, {"gpsp_serial", "disabled"}, {"gpsp_sound_rate", "32768"}};
		if (!strcmp(v->key, "gpsp_drc") && getenv("DRC")) { v->value = "enabled"; return true; }
		for (unsigned i = 0; i < sizeof s / sizeof *s; i++)
			if (!strcmp(v->key, s[i].key)) { v->value = s[i].value; return true; }
		v->value = NULL;
		return false;
	}
	}
	return false;
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data) return;
	picture = 2166136261u;
	for (unsigned y = 0; y < h; y++) picture = fnv(picture, (const char *)data + y * pitch, w * 2);
}
static FILE *pcm;
static size_t audio(const int16_t *d, size_t f) { sound = fnv(sound, d, f * 4); samples += f; if (pcm) fwrite(d, 4, f, pcm); return f; }
static void sample(int16_t l, int16_t r) { int16_t v[2] = {l, r}; audio(v, 1); }
static void poll(void) {}
static int16_t input(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)index;
	if (port) return 0;
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK) return retropad;
	return device == RETRO_DEVICE_JOYPAD && id < 16 ? retropad >> id & 1 : 0;
}
static void *slurp(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) { perror(path); exit(2); }
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *p = malloc(n ? n : 1);
	if (fread(p, 1, n, f) != (size_t)n) { perror(path); exit(2); }
	fclose(f);
	*size = n;
	return p;
}
static void spit(const char *path, const void *p, size_t n)
{
	FILE *f = fopen(path, "wb");
	if (!f || fwrite(p, 1, n, f) != n) { perror(path); exit(2); }
	fclose(f);
}
/* Find "type, name, 0" in a state's document and return where the name starts (NULL: absent). */
static uint8_t *key_at(uint8_t *state, size_t n, uint8_t type, const char *name)
{
	size_t len = strlen(name) + 2;
	for (size_t i = 0; i + len <= n; i++)
		if (state[i] == type && !memcmp(state + i + 1, name, len - 1)) return state + i + 1;
	return NULL;
}
/* A damaged or hostile state must never make the extension read or write outside the buffer or loop: the state, cut to
 * every kind of length and with bytes changed (mostly in the document's headers), ends exactly at an unmapped page. */
static void fuzz(const uint8_t *state, size_t n)
{
	long page = sysconf(_SC_PAGESIZE);
	size_t map = ((n + page - 1) / page + 1) * page;
	uint8_t *region = mmap(NULL, map, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (region == MAP_FAILED || mprotect(region + map - page, page, PROT_NONE)) { perror("mmap"); exit(2); }
	uint8_t *guard = region + map - page;
	uint64_t x = 0x9E3779B97F4A7C15ull;
	alarm(120);   /* a loop that does not end is a failure too */
	for (unsigned i = 0; i < 20000; i++) {
#define RND() (x ^= x << 13, x ^= x >> 7, x ^= x << 17, x)
		size_t m = i % 5 == 0 ? n : i % 5 == 1 ? n - RND() % 64 : i % 5 == 2 ? RND() % 2048 : i % 5 == 3 ? RND() % n : n - RND() % 40000;
		uint8_t *buf = guard - m;
		memcpy(buf, state, m);
		for (unsigned k = RND() % 6; k && m; k--) buf[RND() % (RND() % 3 ? (m < 700 ? m : 700) : m)] = (uint8_t)RND();
		{ const char *why; gba_state_bios_verdict v = gba_state_bios_check(buf, m, &why); if (v != GBA_STATE_BIOS_REFUSE) gba_state_bios_switch(v); }
		gba_state_bios_stamp(buf, m);
	}
	/* A whole document of its own, ending exactly at the guard page: one "zpadding" element whose length is every value
	 * around a 32-bit wrap (5 + 0xFFFFFFFB .. 0xFFFFFFFF wraps to 0..4) and other huge or tiny numbers. The lookup has to
	 * reach this element (the document is only 32 bytes) and refuse it, never read or write past the guard. */
	{
		static const uint32_t lengths[] = {0xFFFFFFFBu, 0xFFFFFFFCu, 0xFFFFFFFDu, 0xFFFFFFFEu, 0xFFFFFFFFu, 0x80000000u,
		                                   0x7FFFFFFFu, 0x40000u, 0x4000u, 5, 4, 3, 2, 1, 0};
		for (unsigned k = 0; k < sizeof lengths / sizeof *lengths; k++) {
			uint8_t *doc = guard - 32;
			memset(doc, 0, 32);
			doc[0] = 32;                       /* the document's own length */
			doc[4] = 0x05;                     /* a binary element ... */
			memcpy(doc + 5, "zpadding", 9);    /* ... named zpadding */
			memcpy(doc + 14, &lengths[k], 4);  /* ... of this length (little-endian host and target) */
			gba_state_bios_stamp(doc, 32);
			{ const char *why; gba_state_bios_verdict v = gba_state_bios_check(doc, 32, &why); if (v != GBA_STATE_BIOS_REFUSE) gba_state_bios_switch(v); }
			gba_state_bios_stamp(doc, 32);
		}
	}
	munmap(region, map);
	printf("fuzz: 20000 damaged or cut states: no out-of-bounds access, no endless loop\n");
}
/* The state a check remembers for the switch after the load: a second check replaces it, a session end drops it, the
 * switch uses it once; nothing is ever applied from a state other than the one just checked. */
extern uint32_t gba_eeprom_used(uint32_t set, uint32_t value);
static void remembered(const uint8_t *state, size_t n)
{
	uint8_t *s0 = malloc(n), *s1 = malloc(n);
	const char *why;
	memcpy(s0, state, n);
	memcpy(s1, state, n);
	gba_eeprom_used(1, 0);
	gba_state_bios_stamp(s0, n);   /* made with the EEPROM flag 0 */
	gba_eeprom_used(1, 1);
	gba_state_bios_stamp(s1, n);   /* made with the EEPROM flag 1 */
	gba_state_bios_verdict v0, v1;
	/* check A, no switch (a failed load), check B, switch: B's data only */
	gba_eeprom_used(1, 0);
	v0 = gba_state_bios_check(s0, n, &why);
	v1 = gba_state_bios_check(s1, n, &why);
	if (v0 == GBA_STATE_BIOS_REFUSE || v1 == GBA_STATE_BIOS_REFUSE || !gba_state_bios_switch(v1) || gba_eeprom_used(0, 0) != 1) {
		fprintf(stderr, "remembered state: the second check did not replace the first\n"); exit(2);
	}
	/* the switch used it up: a second switch applies nothing */
	gba_eeprom_used(1, 0);
	gba_state_bios_switch(v1);
	if (gba_eeprom_used(0, 0) != 0) { fprintf(stderr, "remembered state: applied twice\n"); exit(2); }
	/* check, then the session ends, then a switch: nothing */
	gba_state_bios_check(s1, n, &why);
	gba_state_bios_session();
	gba_state_bios_switch(v1);
	if (gba_eeprom_used(0, 0) != 0) { fprintf(stderr, "remembered state: applied after the session ended\n"); exit(2); }
	free(s0);
	free(s1);
	printf("remembered state: replaced by the next check, used once, dropped with the session\n");
}
static void run_frame(void)
{
	static const unsigned to_retro[] = {8, 0, 2, 3, 7, 6, 4, 5, 11, 10};   /* GBA key bit -> libretro joypad id */
	unsigned keys = tape ? (frame_no < tape_len ? tape[frame_no] : 0) :
	                (frame_no * 2654435761u >> 7) % 37 < 9 ? ((frame_no / 7) * 2246822519u >> 20) & 0x3ff : 0;   /* bursts */
	retropad = 0;
	for (unsigned i = 0; i < 10; i++) retropad |= (keys >> i & 1) << to_retro[i];
	frame_no++;
	sound = 2166136261u;
	retro_run();
}
static void line(FILE *out)
{
	fprintf(out, "%u smp=%lu pic=%08x snd=%08x ewram=%08x iwram=%08x io=%08x vram=%08x pal=%08x oam=%08x regs=%08x pc=%08x\n", frame_no, samples,
	        picture, sound, fnv(2166136261u, ewram, 0x40000), fnv(2166136261u, iwram + 0x8000, 0x8000),
	        fnv(2166136261u, io_registers, 0x400), fnv(2166136261u, vram, 0x18000), fnv(2166136261u, palette_ram, 0x400),
	        fnv(2166136261u, oam_ram, 0x400), fnv(2166136261u, reg, 17 * 4), reg[15]);
}
int main(int argc, char **argv)
{
	if (argc < 9) { fprintf(stderr, "usage: see source\n"); return 2; }
	size_t rom_size, n;
	void *rom = slurp(argv[1], &rom_size);
	void *bios = strcmp(argv[2], "-") ? slurp(argv[2], &n) : NULL;
	unsigned save_at = atoi(argv[5]), total = atoi(argv[6]);
	char mode = argv[8][0];
	char path[4096];
	if (strcmp(argv[4], "-")) {
		FILE *f = fopen(argv[4], "r");
		unsigned v, cap = 0;
		while (f && fscanf(f, "%u", &v) == 1) {
			if (tape_len == cap) tape = realloc(tape, (cap = cap ? cap * 2 : 1024) * sizeof *tape);
			tape[tape_len++] = v;
		}
		if (f) fclose(f);
	}
	struct retro_game_info info = {.path = argv[1], .data = rom, .size = rom_size};
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample_batch(audio);
	retro_set_audio_sample(sample);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	if (!retro_load_game(&info)) { fprintf(stderr, "load failed\n"); return 2; }
	if (bios) memcpy(bios_rom, bios, 16384);
	size_t ssize = retro_serialize_size();
	uint8_t *state = malloc(ssize);
	if (strcmp(argv[3], "-")) {
		void *anchor = slurp(argv[3], &n);
		if (!retro_unserialize(anchor, n)) { fprintf(stderr, "anchor refused\n"); return 2; }
	}
	snprintf(path, sizeof path, "%s.%c.pcm", argv[7], mode);
	pcm = fopen(path, "wb");
	snprintf(path, sizeof path, "%s.%c.txt", argv[7], mode);
	FILE *out = fopen(path, "w");
	const char *state_file = argc > 9 ? argv[9] : "state.bin";
	if (mode == 'A') {
		while (frame_no < save_at) run_frame();
		if (!retro_serialize(state, ssize)) { fprintf(stderr, "save failed\n"); return 2; }
		gba_state_bios_stamp(state, ssize);   /* as the app's capture wrapper does */
		if (getenv("FUZZ")) { fuzz(state, ssize); remembered(state, ssize); }
		spit(state_file, state, ssize);
		if (getenv("FUTURE")) {   /* a state from a newer version is refused, and the game goes on untouched */
			uint8_t *copy = malloc(ssize), *v;
			memcpy(copy, state, ssize);
			v = key_at(copy, ssize, 0x10, "info-version");
			if (!v) { fprintf(stderr, "no version key\n"); return 2; }
			v += strlen("info-version") + 1;
			v[2] += 1;   /* 0x00010004 -> 0x00020004 */
			if (retro_unserialize(copy, ssize)) { fprintf(stderr, "a future state was accepted\n"); return 2; }
			free(copy);
		}
		snprintf(path, sizeof path, "%s.sav", state_file);
		spit(path, gamepak_backup, 0x20000);   /* the battery file as it stood when the state was made */
	} else {
		static uint8_t before[0x20000];
		const char *b = getenv("BATTERY");   /* the battery file a player's card holds: a path */
		if (b) { void *p = slurp(b, &n); memcpy(gamepak_backup, p, n); }
		memcpy(before, gamepak_backup, sizeof before);
		uint8_t *s = slurp(state_file, &n);
		if (getenv("OLD_STATE")) {   /* a state made before the extension existed: its padding is all zeros */
			uint8_t *k = memmem(s, n, "BBGBAEX1", 8);
			if (!k) { fprintf(stderr, "extension missing\n"); return 2; }
			memset(k, 0, 8);
		}
		if (!retro_unserialize(s, n)) { fprintf(stderr, "state refused\n"); return 2; }
		{ const char *why; gba_state_bios_verdict v = gba_state_bios_check(s, n, &why); if (v == GBA_STATE_BIOS_REFUSE || !gba_state_bios_switch(v)) { fprintf(stderr, "state refused by the BIOS check\n"); return 2; } }   /* as the app's restore wrapper does, after the load */
		fprintf(out, "battery-untouched-by-load=%d\n", !memcmp(before, gamepak_backup, sizeof before));
		frame_no = save_at;
	}
	snprintf(path, sizeof path, "%s.%c.mem", argv[7], mode);
	spit(path, __data_start, _end - __data_start);
	line(out);
	while (frame_no < total) { run_frame(); line(out); }
	snprintf(path, sizeof path, "%s.%c.sav", argv[7], mode);
	spit(path, gamepak_backup, 0x20000);   /* the battery file at the end of the run */
	fclose(out);
	if (pcm) fclose(pcm);
	return 0;
}
