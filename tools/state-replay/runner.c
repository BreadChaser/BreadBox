// Save-state replay check for the PS1 core as the 3DS runs it (ARM dynarec,
// PICA renderer with the simulator's fakes), under qemu-arm.
//   runner <cue> <state|-> <frames> <options.ini>
// Environment: TRIPS=f,f,...   save then load the state before these frames
//              KEYS=file       "first end mask" lines (libretro joypad mask)
//              STATE_OUT=path, STATE_OUT_AT=f   write the state before frame f
// Prints one line per frame: the digests a player could notice (picture,
// sound, guest memory, VRAM, CPU cycle) and the whole serialized state.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "libpcsxcore/r3000a.h"
bool pica_init(const void *shbin, unsigned size);
bool pica_game_begin(bool small);
void pica_frame_started(void);
void pica_frame_ended(void);
void renderer_flush_queues(void);
unsigned sim_c3d_draws;
extern unsigned long long pica_sim_hash __attribute__((weak));
#ifdef APP_STATE
// The app's save-state path (systems/ps1/statefile.c, state_ext.c), linked
// with retro_serialize/retro_unserialize wrapped as in the app.
#include "state_ext.h"
#include "statefile.h"
void log_printf(const char *fmt, ...) { (void)fmt; }
#endif

static char opt_k[128][96], opt_v[128][64];
static int nopt;
static uint16_t *keys;
static unsigned nkeys, mask;
static uint64_t pic, aud;

static uint64_t fnv(uint64_t h, const void *v, size_t n)
{
	const unsigned char *b = v;
	while (n--)
		h = (h ^ *b++) * 1099511628211ull;
	return h;
}
#define FNV0 1469598103934665603ull

static void core_log(enum retro_log_level level, const char *fmt, ...) { (void)level; (void)fmt; }
static bool env(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_CAN_DUPE: *(bool *)data = true; return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = getenv("BIOSDIR") ? getenv("BIOSDIR") : "."; return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return *(enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_RGB565;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		for (int i = 0; i < nopt; i++)
			if (!strcmp(opt_k[i], v->key)) { v->value = opt_v[i]; return true; }
		v->value = NULL;
		return false;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE: *(bool *)data = false; return true;
	case RETRO_ENVIRONMENT_GET_INPUT_BITMASKS: return true;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = core_log;
		return true;
	}
	return false;
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data)
		return;
	uint64_t x = fnv(fnv(FNV0, &w, 4), &h, 4);
	for (unsigned y = 0; y < h; y++)
		x = fnv(x, (const char *)data + y * pitch, w * 2);
	pic = x;
}
static size_t audiob(const int16_t *d, size_t n) { aud = fnv(aud, d, n * 4); return n; }
static void audio1(int16_t l, int16_t r) { int16_t p[2] = { l, r }; audiob(p, 1); }
static void poll(void) {}
static int16_t input(unsigned port, unsigned dev, unsigned idx, unsigned id)
{
	if (port || dev != RETRO_DEVICE_JOYPAD || idx)
		return 0;
	return id == RETRO_DEVICE_ID_JOYPAD_MASK ? (int16_t)mask : id < 16 ? (mask >> id) & 1 : 0;
}
static void *read_all(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	*len = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *b = malloc(*len);
	if (b && fread(b, 1, *len, f) != *len) { free(b); b = NULL; }
	fclose(f);
	return b;
}
static bool listed(const char *list, unsigned f)
{
	for (const char *s = list; s && *s; s = strchr(s, ',') ? strchr(s, ',') + 1 : NULL)
		if ((unsigned)strtoul(s, NULL, 10) == f)
			return true;
	return false;
}
// The serialized state, without the core's own count of saves (misc.c
// save_counter, in the hardware page) which every save changes.
static uint64_t state_digest(void *buf, size_t n)
{
	const size_t counter = 32 + 4 + sizeof(boolean) + 128 * 96 * 3 + 0x200000 + 0x80000 + 0xf024;
	if (!retro_serialize(buf, n)) { fprintf(stderr, "serialize failed\n"); exit(2); }
	memset((char *)buf + counter, 0, 4);
#ifdef APP_STATE
	memset((char *)buf + n - sizeof(state_trailer_t), 0, sizeof(state_trailer_t));   // time and id of the save
#endif
	return fnv(FNV0, buf, n);
}

int main(int argc, char **argv)
{
	if (argc < 5) { fprintf(stderr, "usage: runner cue state|- frames options.ini\n"); return 1; }
	unsigned frames = strtoul(argv[3], NULL, 10);
	unsigned start = getenv("START") ? strtoul(getenv("START"), NULL, 10) : 0;
	FILE *f = fopen(argv[4], "r");
	char line[200];
	while (f && fgets(line, sizeof(line), f) && nopt < 128) {
		char *eq = strchr(line, '=');
		if (!eq || line[0] == '#')
			continue;
		*eq = 0;
		eq[strcspn(eq + 1, "\r\n") + 1] = 0;
		snprintf(opt_k[nopt], 96, "%s", line);
		snprintf(opt_v[nopt], 64, "%s", eq + 1);
		nopt++;
	}
	if (f)
		fclose(f);
	nkeys = start + frames;
	keys = calloc(nkeys, sizeof(*keys));
	if (getenv("KEYS") && (f = fopen(getenv("KEYS"), "r"))) {
		unsigned a, b, m;
		while (fscanf(f, "%u %u %x", &a, &b, &m) == 3)
			for (unsigned i = a; i < b && i < nkeys; i++)
				keys[i] = m;
		fclose(f);
	}
#ifdef APP_STATE
	state_stream_install();
	if (getenv("NO_STATE_EXT"))
		state_ext_hooks = NULL;
#endif
	retro_set_environment(env);
	retro_set_video_refresh(video);
	retro_set_audio_sample(audio1);
	retro_set_audio_sample_batch(audiob);
	retro_set_input_poll(poll);
	retro_set_input_state(input);
	retro_init();
	struct retro_game_info gi = { .path = argv[1] };
	if (!retro_load_game(&gi)) { fprintf(stderr, "load failed\n"); return 1; }
	retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
	static unsigned shbin[1];
	pica_init(shbin, 4);
	pica_game_begin(true);
	size_t n = retro_serialize_size();
	void *buf = malloc(n), *trip = malloc(n);
	if (strcmp(argv[2], "-")) {
		size_t len;
		void *s = read_all(argv[2], &len);
		if (!s || !retro_unserialize(s, len < n ? len : n)) { fprintf(stderr, "state load failed\n"); return 1; }
		free(s);
	}
	const char *trips = getenv("TRIPS"), *out = getenv("STATE_OUT");
	unsigned out_at = getenv("STATE_OUT_AT") ? strtoul(getenv("STATE_OUT_AT"), NULL, 10) : ~0u;
	extern unsigned char gpu[];
	const void *vram = *(void **)(gpu + 64);   // gpulib's VRAM pointer follows its 16 registers
	printf("frame cycle pic aud ram vram state pica\n");
	for (unsigned fr = start; fr < start + frames; fr++) {
		if (listed(trips, fr)) {
			if (!retro_serialize(trip, n) || !retro_unserialize(trip, n)) { fprintf(stderr, "trip failed\n"); return 2; }
		}
		if (out && fr == out_at) {
			FILE *o = fopen(out, "wb");
			if (!o || !retro_serialize(buf, n) || fwrite(buf, 1, n, o) != n || fclose(o)) return 2;
		}
		mask = keys[fr];
		aud = FNV0;
		pic = 0;
		pica_frame_started();
		retro_run();
		renderer_flush_queues();
		pica_frame_ended();
		printf("%u %u %016llx %016llx %016llx %016llx %016llx %016llx\n", fr, psxRegs.cycle,
			(unsigned long long)pic, (unsigned long long)aud,
			(unsigned long long)fnv(FNV0, psxRegs.ptrs.psxM, 0x200000),
			(unsigned long long)fnv(FNV0, vram, 1024 * 512 * 2),
			(unsigned long long)state_digest(buf, n),
			(unsigned long long)(&pica_sim_hash ? pica_sim_hash : 0));
	}
	return 0;
}
