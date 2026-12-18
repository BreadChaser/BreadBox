// Exercise the production CUE reader with synthetic data and audio tracks.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include "../../core/libpcsxcore/cdriso.c"
#undef fprintf

void SysPrintf(const char *fmt, ...) { (void)fmt; }
int LoadSBI(const char *fname, int sector_count) { (void)fname; (void)sector_count; return -1; }
void UnloadSBI(void) {}
int CDR__getStatus(struct CdrStat *stat) { (void)stat; return 0; }

#define CHECK(condition) do { \
	if (!(condition)) { \
		fprintf(stderr, "line %d: %s\n", __LINE__, #condition); \
		exit(1); \
	} \
} while (0)

#define TRACKS 30
#define AUDIO_SECTORS 20

#ifndef HAVE_CHD
static void path_for(char path[512], const char *dir, const char *name)
{
	int n = snprintf(path, 512, "%s/%s", dir, name);
	CHECK(n >= 0 && n < 512);
}

static void put_file(const char *path, unsigned char byte, int sectors)
{
	FILE *f = fopen(path, "wb");
	CHECK(f != NULL);
	unsigned char sector[CD_FRAMESIZE_RAW];
	memset(sector, byte, sizeof(sector));
	for (int s = 0; s < sectors; s++) {
		size_t written = fwrite(sector, 1, sizeof(sector), f);
		CHECK(written == sizeof(sector));
	}
	fclose(f);
}
#endif

static void put_cue(const char *path, const char *cue)
{
	FILE *f = fopen(path, "w");
	CHECK(f != NULL);
	size_t size = strlen(cue);
	size_t written = fwrite(cue, 1, size, f);
	CHECK(written == size);
	fclose(f);
}

static void open_disc(const char *path, int expected)
{
	int rc = ISOopen(path);
	CHECK(rc == expected);
}

static void close_disc(void)
{
	int rc = ISOclose();
	CHECK(rc == 0 && !cdHandle && !track_handle);
}

static void check_sector(unsigned sector, unsigned char byte, int audio, int expected)
{
	unsigned char msf[3], data[CD_FRAMESIZE_RAW];
	sec2msf(sector, msf);
	memset(data, 0xee, sizeof(data));
	int rc = audio ? ISOreadCDDA(msf, data) : ISOreadTrack(msf, data);
	CHECK(rc == expected);
	for (size_t i = 0; i < sizeof(data); i++)
		CHECK(data[i] == byte);
}

#ifndef HAVE_CHD
static void remove_file(const char *path)
{
	int rc = unlink(path);
	CHECK(rc == 0);
}

static void play_track(int track, unsigned char byte, int expected)
{
	check_sector(ti[track].start + 3, byte, 1, expected);
}

static void many_files(const char *dir)
{
	char cue[512], bin[512], name[64];
	path_for(cue, dir, "game.cue");
	FILE *f = fopen(cue, "w");
	CHECK(f != NULL);
	for (int track = 1; track <= TRACKS; track++) {
		snprintf(name, sizeof(name), "game (Track %02d).bin", track);
		path_for(bin, dir, name);
		put_file(bin, track, track == 1 ? 400 : AUDIO_SECTORS);
		int n = fprintf(f, "FILE \"%s\" BINARY\n  TRACK %02d %s\n    INDEX 01 00:00:00\n",
			name, track, track == 1 ? "MODE2/2352" : "AUDIO");
		CHECK(n > 0);
	}
	fclose(f);

	struct rlimit few = { 12, 12 }; // fewer descriptors than tracks
	int rc = setrlimit(RLIMIT_NOFILE, &few);
	CHECK(rc == 0);

	open_disc(cue, 0);
	unsigned char tn[4];
	rc = ISOgetTN(tn);
	CHECK(rc == 0 && tn[0] == 1 && tn[1] == TRACKS);
	for (int track = 2; track <= TRACKS; track++) {
		CHECK(ti[track].length == AUDIO_SECTORS);
		CHECK(ti[track].type == CDRT_CDDA && ti[track].path);
	}
	static const int order[] = { TRACKS, 2, TRACKS, 17 };
	for (size_t i = 0; i < sizeof(order) / sizeof(order[0]); i++) {
		play_track(order[i], order[i], 0);
		CHECK(track_handle_of == order[i]);
	}
	check_sector(ti[1].start + 5, 1, 0, 0);
	close_disc();
	CHECK(!ti[TRACKS].path);

	// An explicitly opened CUE must reject a missing track and free partial state.
	remove_file(bin);
	open_disc(cue, -1);
	CHECK(!cdHandle && !track_handle);
	CHECK(!ti[1].path && !ti[2].path && !ti[TRACKS - 1].path);
	put_file(bin, TRACKS, AUDIO_SECTORS);
	open_disc(cue, 0);
	close_disc();
}

static void mixed_files(const char *dir)
{
	char cue[512], data[512], audio[512], final[512];
	path_for(cue, dir, "mixed.cue");
	path_for(data, dir, "mixed-data.bin");
	path_for(audio, dir, "mixed-audio.bin");
	path_for(final, dir, "mixed-final.bin");
	put_file(data, 0x11, 120);
	put_file(audio, 0x22, 90);
	put_file(final, 0x33, 30);
	put_cue(cue,
		"FILE \"mixed-data.bin\" BINARY\n"
		"  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"  TRACK 02 AUDIO\n    INDEX 00 00:00:35\n    INDEX 01 00:00:40\n    POSTGAP 00:00:05\n"
		"FILE \"mixed-audio.bin\" BINARY\n"
		"  TRACK 03 AUDIO\n    PREGAP 00:00:07\n    INDEX 00 00:00:02\n    INDEX 01 00:00:08\n"
		"  TRACK 04 AUDIO\n    PREGAP 00:00:03\n    INDEX 00 00:00:28\n    INDEX 01 00:00:31\n"
		"FILE \"mixed-final.bin\" BINARY\n"
		"  TRACK 05 AUDIO\n    PREGAP 00:00:04\n    INDEX 00 00:00:04\n    INDEX 01 00:00:11\n");

	// Sector starts and lengths from ISOopen in public 0.9.4 (d6f0306b).
	static const unsigned toc[][2] = { {150, 40}, {190, 80}, {288, 23}, {314, 59}, {384, 19} };
	open_disc(cue, 0);
	CHECK(numtracks == 5);
	for (size_t i = 0; i < sizeof(toc) / sizeof(toc[0]); i++) {
		CHECK(ti[i + 1].start == toc[i][0]);
		CHECK(ti[i + 1].length == toc[i][1]);
	}
	play_track(2, 0x11, 0);
	play_track(3, 0x22, 0);
	play_track(5, 0x33, 0);

	// Once an audio file cannot be reopened, every track sharing it stays silent.
	remove_file(audio);
	play_track(3, 0, -1);
	put_file(audio, 0x22, 90);
	play_track(4, 0, -1);
	play_track(5, 0x33, 0);
	play_track(3, 0, -1);
	close_disc();

	open_disc(cue, 0);
	play_track(3, 0x22, 0);
	play_track(4, 0x22, 0);
	close_disc();
}

static void renamed_bin(const char *dir)
{
	char cue[512], bin[512];
	path_for(cue, dir, "renamed.cue");
	path_for(bin, dir, "renamed.bin");
	put_file(bin, 0x44, 64);
	put_cue(cue,
		"FILE \"original-name.bin\" BINARY\n"
		"  TRACK 01 MODE2/2352\n    INDEX 01 00:00:00\n"
		"  TRACK 02 AUDIO\n    INDEX 00 00:00:14\n    INDEX 01 00:00:20\n");
	open_disc(bin, 0);
	CHECK(numtracks == 2);
	CHECK(ti[1].start == 150 && ti[1].length == 20);
	CHECK(ti[2].start == 170 && ti[2].length == 44);
	check_sector(153, 0x44, 0, 0);
	play_track(2, 0x44, 0);
	close_disc();
}

#else
// The CHD suite links this test against its real decoder and supplies the fixture.
PcsxConfig Config;

static void converted_chd(const char *path)
{
	open_disc(path, 0);
	CHECK(chd_img != NULL && cdimg_read_func == cdread_chd);
	CHECK(numtracks == 1 && ti[1].length == 2);
	check_sector(150, 'K', 0, 0);
	close_disc();
}
#endif

int main(int argc, char **argv)
{
	CHECK(argc == 2);
#ifdef HAVE_CHD
	converted_chd(argv[1]);
	puts("cue tracks: converted CHD with stale CUE sidecar: PASS");
#else
	many_files(argv[1]);
	mixed_files(argv[1]);
	renamed_bin(argv[1]);
	puts("cue tracks: bounded handles, mixed table of contents, removed audio, and renamed BIN: PASS");
#endif
	return 0;
}
