// The Room's light textures never leak, are never freed twice and never leave a lightmap on texture unit 1
// (app/ui/room_light.c). A counting fake stands in for linear memory and the GPU:
// - N loads and releases (a game launched and quit N times) and N draws (Home visited) leave memory where it started;
// - a failure at every allocation in turn (the idle texel, the uv stream, each style's lightmap) leaves nothing of that
//   load behind, a retry works, and a release after a failed reload frees nothing that is not owned
//   (the fake aborts on a delete of a slot that has no texture);
// - after the lightmapped draw, and after a release, unit 1 holds the idle texel, the combiner is the one stage and the
//   layout the three-attribute one; a draw without a loaded room does nothing;
// - the exit path frees the idle texel too: nothing is live.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "room_light.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static struct {
	int live_blocks, live_tex, calls, fail_at;   // fail_at: the n-th allocation (block or texture) of a load fails (-1: none)
	size_t live_bytes;
	bool tex[ROOM_LIGHT_STYLES + 1];
	int unit1, layout, draws;
	bool lit, ready;
} G;

static void *fake_alloc(size_t bytes)
{
	if (G.calls++ == G.fail_at) return NULL;
	size_t *p = malloc(bytes + sizeof(size_t));
	*p = bytes;
	G.live_blocks++; G.live_bytes += bytes;
	return p + 1;
}
static void fake_release(void *p)
{
	size_t *q = (size_t *)p - 1;
	G.live_blocks--; G.live_bytes -= *q;
	free(q);
}
static bool fake_tex_make(int slot, const void *texels, unsigned w, unsigned h, size_t bytes)
{
	assert(slot >= 0 && slot <= ROOM_LIGHT_IDLE && !G.tex[slot] && texels && bytes == (size_t)w * h * 3);
	if (G.calls++ == G.fail_at) return false;
	G.tex[slot] = true; G.live_tex++; G.live_bytes += bytes;
	return true;
}
static void fake_tex_delete(int slot)
{
	if (!G.tex[slot]) { printf("FAIL: slot %d deleted without a texture (a stale pointer freed)\n", slot); abort(); }
	// the idle texel goes only at the app's exit, with the GPU context itself; a lightmap never while unit 1 holds it
	if (G.unit1 == slot && slot != ROOM_LIGHT_IDLE) { printf("FAIL: slot %d freed while texture unit 1 holds it\n", slot); abort(); }
	if (G.unit1 == slot) G.unit1 = -1;
	G.tex[slot] = false; G.live_tex--;
	G.live_bytes -= slot == ROOM_LIGHT_IDLE ? 8 * 8 * 3 : (size_t)ROOM_LIGHT_W * ROOM_LIGHT_H * 3;
}
static void fake_uv_ready(void *uv, size_t bytes, int style) { assert(uv && bytes && style >= 0 && style < ROOM_LIGHT_STYLES); G.ready = true; }
static void fake_bind(int slot) { assert(G.tex[slot]); G.unit1 = slot; }
static void fake_stage(bool lit) { G.lit = lit; }
static void fake_layout(int style) { G.layout = style; }
static void fake_draw(void) { assert(G.lit && G.unit1 == G.layout && G.layout >= 0); G.draws++; }
static const room_light_ops ops = { fake_alloc, fake_release, fake_tex_make, fake_tex_delete, fake_uv_ready, fake_bind, fake_stage, fake_layout, fake_draw };

int main(int argc, char **argv)
{
	setvbuf(stdout, NULL, _IONBF, 0);
	const char *path = argc > 1 ? argv[1] : "assets/romfs/room/room.bbr";
	FILE *fp = fopen(path, "rb");
	if (!fp) { printf("FAIL: no %s\n", path); return 1; }
	fseek(fp, 0, SEEK_END);
	long size = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	void *data = aligned_alloc(16, (size_t)(size + 15) & ~(size_t)15);
	if (fread(data, 1, (size_t)size, fp) != (size_t)size) return 1;
	fclose(fp);
	room_file f;
	char err[64];
	if (!room_parse(&f, data, (size_t)size, err, sizeof(err))) { printf("FAIL: %s\n", err); return 1; }
	int n = (int)f.nstyle;
	room_light l = { 0 };
	G.fail_at = -1; G.unit1 = -1; G.layout = -1;

	// a draw before any load does nothing
	room_light_draw(&l, &ops, 0);
	CHECK(!G.draws && !G.live_blocks && !G.live_tex, "a draw without a room");

	// 20 game launches and quits, Home drawn each time: memory ends where the first Home left it,
	// and only ONE active style lightmap + the idle texel are live at any time.
	CHECK(room_light_load(&l, &ops, &f, data, 0), "the first load");
	size_t start_bytes = G.live_bytes;
	int start_blocks = G.live_blocks, start_tex = G.live_tex;
	CHECK(start_blocks == 1 && start_tex == 2, "one uv stream, one active lightmap and the idle texel: %d blocks, %d textures", start_blocks, start_tex);
	for (int i = 0; i < 20; i++) {
		int s = i % n;
		CHECK(room_light_load(&l, &ops, &f, data, s), "style %d load %d", s, i);
		CHECK(G.live_blocks == 1 && G.live_tex == 2 && G.live_bytes == start_bytes,
			"after style %d load: %d blocks, %d textures, %zu bytes", s, G.live_blocks, G.live_tex, G.live_bytes);
		room_light_draw(&l, &ops, s);
		CHECK(G.unit1 == ROOM_LIGHT_IDLE && !G.lit && G.layout == -1, "after the draw: unit 1 slot %d, lit %d, layout %d", G.unit1, G.lit, G.layout);
		/* Inactive style draws are no-ops. */
		if (n > 1) {
			int before_draws = G.draws;
			room_light_draw(&l, &ops, (s + 1) % n);
			CHECK(G.draws == before_draws, "inactive style drew");
		}
		room_light_release(&l, &ops);
		CHECK(G.live_blocks == 0 && G.live_tex == 1 && G.unit1 == ROOM_LIGHT_IDLE, "in a game: %d blocks, %d textures, unit 1 slot %d", G.live_blocks, G.live_tex, G.unit1);
		room_light_release(&l, &ops);   // a second release frees nothing again
		room_light_draw(&l, &ops, s);   // and a draw of the released room is no draw
		CHECK(room_light_load(&l, &ops, &f, data, s), "reload %d", i);
		CHECK(G.live_blocks == start_blocks && G.live_tex == start_tex && G.live_bytes == start_bytes,
			"after launch %d: %d blocks, %d textures, %zu bytes (started with %d, %d, %zu)", i + 1, G.live_blocks, G.live_tex, G.live_bytes, start_blocks, start_tex, start_bytes);
	}
	CHECK(G.draws == 20, "%d draws", G.draws);
	// a load on top of a load (switching style with no release between) drops the previous style cleanly
	CHECK(room_light_load(&l, &ops, &f, data, n > 1 ? 1 : 0) && G.live_blocks == start_blocks && G.live_tex == start_tex && G.live_bytes == start_bytes, "a second load leaked");
	// atomic style switch: a failed allocation leaves the previous style intact and drawable, and retry succeeds
	if (n > 1) {
		CHECK(room_light_load(&l, &ops, &f, data, 0), "prepare style 0 for switch failure test");
		G.calls = 0; G.fail_at = 0;
		CHECK(!room_light_switch(&l, &ops, &f, data, 1), "failing style switch must return false");
		G.fail_at = -1;
		CHECK(l.made[0] && !l.made[1] && G.tex[0] && !G.tex[1] && G.live_blocks == start_blocks && G.live_tex == start_tex && G.live_bytes == start_bytes,
			"failed style switch corrupted previous style: made=%d/%d tex=%d/%d blocks=%d live_tex=%d", l.made[0], l.made[1], G.tex[0], G.tex[1], G.live_blocks, G.live_tex);
		int prev_draws = G.draws;
		room_light_draw(&l, &ops, 0);
		CHECK(G.draws == prev_draws + 1, "previous style must still draw after failed switch");
		CHECK(room_light_switch(&l, &ops, &f, data, 1), "retry style switch after failure");
		CHECK(!l.made[0] && l.made[1] && !G.tex[0] && G.tex[1] && G.live_blocks == start_blocks && G.live_tex == start_tex && G.live_bytes == start_bytes,
			"succeeded style switch leaked or kept old style");
		room_light_draw(&l, &ops, 1);
		CHECK(G.draws == prev_draws + 2, "new style must draw after switch");
	}
	room_light_exit(&l, &ops);
	CHECK(!G.live_blocks && !G.live_tex && !G.live_bytes, "at exit: %d blocks, %d textures, %zu bytes", G.live_blocks, G.live_tex, G.live_bytes);

	// a failure at every allocation in turn: from nothing, and as a reload after a release (the idle texel is there)
	int tried = 0;
	for (int warm = 0; warm <= 1; warm++)
		for (int k = 0; ; k++) {
			memset(&l, 0, sizeof(l));
			memset(&G, 0, sizeof(G));
			G.fail_at = -1; G.unit1 = -1; G.layout = -1;
			if (warm) {
				CHECK(room_light_load(&l, &ops, &f, data, 0), "the load before the failing reload");
				room_light_release(&l, &ops);
			}
			int keep_tex = G.live_tex;
			G.calls = 0; G.fail_at = k;
			bool ok = room_light_load(&l, &ops, &f, data, 0);
			if (ok) { CHECK(k == G.calls, "load passed with a failure pending"); room_light_exit(&l, &ops); break; }
			tried++;
			CHECK(!G.live_blocks && !l.uv && G.live_tex <= keep_tex + (warm ? 0 : 1), "failure %d (warm %d) left %d blocks, %d textures", k, warm, G.live_blocks, G.live_tex);
			for (int s = 0; s < ROOM_LIGHT_STYLES; s++) CHECK(!l.made[s] && !G.tex[s], "failure %d left style %d's lightmap", k, s);
			room_light_release(&l, &ops);   // what room_scene_open does after a failed load: nothing stale is freed
			room_light_draw(&l, &ops, 0);
			CHECK(!G.draws, "a failed load drew");
			G.fail_at = -1;
			CHECK(room_light_load(&l, &ops, &f, data, 0), "the retry after failure %d", k);
			room_light_exit(&l, &ops);
			CHECK(!G.live_blocks && !G.live_tex && !G.live_bytes, "after failure %d and exit: %d blocks, %d textures", k, G.live_blocks, G.live_tex);
		}
	CHECK(tried == 3 + 2, "%d failure points tried (expected 5)", tried);
	free(data);
	{   // the lightmapped draw's layout: every attribute comes from exactly one stream, a stream is as wide as what it
		// carries (0xC in its order = four bytes skipped: the vertex' colour, which the style's own stream replaces)
		int from[ROOM_LIGHT_ATTRS] = { 0 };
		for (int k = 0; k < ROOM_LIGHT_STREAMS; k++) {
			const room_light_stream *st = &room_light_streams[k];
			int bytes = 0;
			for (int j = 0; j < st->attrs; j++) {
				int id = st->order >> (4 * j) & 15;
				if (id == 0xC) { bytes += 4; continue; }
				if (id >= ROOM_LIGHT_ATTRS) { fails++; printf("FAIL: stream %d names attribute %d\n", k, id); continue; }
				from[id]++;
				bytes += room_light_attrs[id].bytes * room_light_attrs[id].count;
			}
			if (bytes != st->stride) { fails++; printf("FAIL: stream %d carries %d bytes, its stride is %d\n", k, bytes, st->stride); }
		}
		for (int i = 0; i < ROOM_LIGHT_ATTRS; i++)
			if (from[i] != 1) { fails++; printf("FAIL: attribute %d comes from %d streams\n", i, from[i]); }
		if (room_light_streams[ROOM_LIGHT_STREAM_VERTEX].stride != sizeof(room_vertex)) { fails++; printf("FAIL: the vertex stream is not room_vertex\n"); }
	}
	if (!fails) printf("room light PASS: 20 launches leave memory unchanged, %d failure points, unit 1 on the idle texel after every draw and release\n", tried);
	return fails != 0;
}
