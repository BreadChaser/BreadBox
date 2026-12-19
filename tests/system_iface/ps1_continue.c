#include "bb_system.h"
#include "cold_code.h"
#include "library.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static game_t rows[] = {
	{ .title = "Moved", .cover_key = "Moved (Disc 1)", .ndiscs = 2,
	  .discs = {"disc1.chd", "disc2.chd"}, .disc_no = {1, 2} },
	{ .title = "Moved", .cover_key = "Another edition", .ndiscs = 1,
	  .discs = {"another.chd"}, .disc_no = {1} },
};
static int catalog_size = 1;
static bool worker;

int library_count(void)
{
	assert(!worker);
	return catalog_size;
}

const game_t *library_get(int row)
{
	assert(!worker && row >= 0 && row < catalog_size);
	return &rows[row];
}

const char *library_launch_path(const game_t *g, char *path, size_t cap)
{
	assert(worker && g->ndiscs && g->disc_no[0] == 1);
	if (g->ndiscs == 2)
		assert(g->disc_no[1] == 2 && !strcmp(g->discs[1], "disc2.chd"));
	int n = snprintf(path, cap, "%s", g->discs[0]);
	return n >= 0 && n < (int)cap ? path : NULL;
}

#include "continue_capture.inc"

static void resolve_snapshot(bb_path_snapshot *snap, const char *expected)
{
	char path[64];
	worker = true;
	assert(snap->resolve(snap->data, path, sizeof path));
	worker = false;
	assert(!strcmp(path, expected));
	snap->release(snap->data);
}

int main(void)
{
	bb_path_snapshot snap = {0};
	assert(continue_capture("Moved", NULL, &snap));
	resolve_snapshot(&snap, "disc1.chd");

	catalog_size = 2;
	assert(!continue_capture("Moved", NULL, &snap));
	assert(!continue_capture("Moved", "missing cover key", &snap));
	assert(continue_capture("Moved", "Another edition", &snap));
	rows[1].discs[0] = "changed.chd";
	resolve_snapshot(&snap, "another.chd");

	rows[1].cover_key = rows[0].cover_key;
	assert(!continue_capture("Moved", "Moved (Disc 1)", &snap));
	rows[1].cover_key = NULL;
	assert(continue_capture("Moved", "Moved (Disc 1)", &snap));
	resolve_snapshot(&snap, "disc1.chd");
	puts("PlayStation Continue: captured both discs, matched the cover key, refused ambiguous titles");
}
