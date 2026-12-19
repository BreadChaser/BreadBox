// Regression: a hands track that outlives its file. Starting a game frees the menu's
// hands file; coming back loads it into a new buffer while the shelf's track still
// holds a clip of the old one. After a Home Menu shortcut's "pull sound from game" and
// install, the first shelf frame set the track to the reloaded clip, which moved the
// freed clip into the blend's `from`, and sampled it at once (a crash on a New 3DS).
// Built with AddressSanitizer: reading the old clip is a heap-use-after-free.
#include "hands.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *load(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *p = aligned_alloc(16, ((size_t)n + 15) & ~(size_t)15);
	if (p && fread(p, 1, (size_t)n, f) != (size_t)n) { free(p); p = NULL; }
	fclose(f);
	*size = (size_t)n;
	return p;
}

int main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "assets/romfs/room/case-motion.bbh";
	size_t size;
	void *old_data = load(path, &size), *new_data = load(path, &size);
	hands_file old_file, now_file;
	char err[64];
	if (!old_data || !new_data || !hands_parse(&old_file, old_data, size, err, sizeof(err)) ||
	    !hands_parse(&now_file, new_data, size, err, sizeof(err))) {
		printf("FAIL: cannot read %s\n", path);
		return 1;
	}
	unsigned loop = 0;   // a looping clip: the shelf's held box (the crash sampled one)
	while (loop < now_file.nclip && !(now_file.clip[loop].loop && now_file.clip[loop].frames > 2)) loop++;
	if (loop == now_file.nclip) { printf("FAIL: no looping clip in %s\n", path); return 1; }

	hands_track track = { 0 };
	hands_track_set(&track, &old_file.clip[loop], .3f, 10);   // the shelf before the game
	hands_free(&old_file);
	free(old_data);                                             // the game frees the menu's hands
	hands_track_set(&track, &now_file.clip[loop], .3f, 10);    // reloaded; the clock does not move

	hands_frame fresh, out;
	hands_sample(&now_file, &now_file.clip[loop], .3f, &fresh);
	hands_track_sample(&now_file, &track, 10, &out);   // the blend would sample the freed clip
	if (memcmp(&fresh, &out, sizeof(out))) { printf("FAIL: a track with a freed clip did not show the current clip\n"); return 1; }

	hands_track gone = { 0 };   // both clips of a freed file: nothing is sampled from it
	void *again = load(path, &size);
	hands_file freed;
	if (!again || !hands_parse(&freed, again, size, err, sizeof(err))) return 1;
	hands_track_set(&gone, &freed.clip[loop], .3f, 10);
	hands_free(&freed);
	free(again);
	hands_track_sample(&now_file, &gone, 10, &out);
	hands_frame none;
	memset(&none, 0, sizeof(none));
	if (memcmp(&none, &out, sizeof(out))) { printf("FAIL: a track of a freed file drew a frame\n"); return 1; }

	// releasing a file clears the tracks that point into it (hands_free)
	hands_track held = { 0 };
	hands_track_set(&held, &now_file.clip[loop], .3f, 10);
	hands_file spare = now_file;   // the same tables; hands_free of this copy only drops its prepared rests
	spare.rest = NULL; spare.rest_first = NULL; spare.rest_done = NULL; spare.rest_key = NULL;
	hands_free(&spare);
	if (held.c || held.from || track.c || track.from) { printf("FAIL: releasing a hands file left a track holding its clips\n"); return 1; }

	// a stale clip that lands inside the new table off a clip boundary (a reload shifted by 16 bytes)
	hands_track shifted = { .c = &now_file.clip[loop], .t = .3f, .since = 10,
		.from = (const hands_clip *)((const uint8_t *)&now_file.clip[loop] + 16), .from_t = .3f };
	hands_track_sample(&now_file, &shifted, 10, &out);
	if (memcmp(&fresh, &out, sizeof(out))) { printf("FAIL: a clip pointer off the table's clip boundary was blended from\n"); return 1; }

	// a released file: no clip table at all
	hands_file empty;
	memset(&empty, 0, sizeof(empty));
	empty.data = now_file.data; empty.fps = now_file.fps;
	hands_track any = { .c = &now_file.clip[loop], .t = .3f, .since = 10 };
	hands_track_sample(&empty, &any, 10, &out);
	if (memcmp(&none, &out, sizeof(out))) { printf("FAIL: a released file (no clip table) was sampled\n"); return 1; }

	hands_free(&now_file);
	free(new_data);
	printf("hands stale track: ok\n");
	return 0;
}
