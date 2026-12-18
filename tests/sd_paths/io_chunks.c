/* Regression test: count fread/fwrite/setvbuf calls and bytes for bbm_fingerprint,
 * bbm_copy_and_verify, bbg_hash and bbg_put, including 256/64/4 KiB OOM fallbacks. */
#define _GNU_SOURCE
#include "bb_move_internal.h"
#include "bb_gen_internal.h"
#include "bb_paths.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>
#include "../common/test_tmpdir.h"

enum { STATE = 4456448, K = 1024 };
static unsigned char image[STATE];
static struct {
	unsigned reads, writes, unbuf, iofbf;
	unsigned long long in_bytes, out_bytes, req_bytes;
} io;
static bool counting;
static size_t malloc_limit = (size_t)-1;

void log_printf(const char *fmt, ...) { (void)fmt; }

size_t __real_fread(void *, size_t, size_t, FILE *);
size_t __wrap_fread(void *p, size_t s, size_t n, FILE *f)
{
	size_t got = __real_fread(p, s, n, f);
	if (counting) {
		io.reads++;
		io.req_bytes += (unsigned long long)s * n;
		io.in_bytes += (unsigned long long)s * got;
	}
	return got;
}

size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *p, size_t s, size_t n, FILE *f)
{
	size_t put = __real_fwrite(p, s, n, f);
	if (counting) { io.writes++; io.out_bytes += (unsigned long long)s * put; }
	return put;
}

int __real_setvbuf(FILE *, char *, int, size_t);
int __wrap_setvbuf(FILE *f, char *buf, int mode, size_t size)
{
	if (counting) {
		if (!buf && mode == _IONBF && size == 0) io.unbuf++;
		else if (buf && mode == _IOFBF) io.iofbf++;
	}
	return __real_setvbuf(f, buf, mode, size);
}

void *__real_malloc(size_t);
void *__wrap_malloc(size_t size)
{
	if (counting && size > malloc_limit) return NULL;
	return __real_malloc(size);
}

static void begin(size_t limit)
{
	memset(&io, 0, sizeof io);
	malloc_limit = limit;
	counting = true;
}

static bbg_result empty_slot(const char *dir, void *context)
{
	char path[BBG_PATH];
	(void)context;
	return bbg_path(path, dir, "game.id") && bbm_write_stage_verified(path, image, 36) &&
		bbm_write_clean_receipt(dir) ? BBG_OK : BBG_FAILED;
}

/* After the ROM cache is allocated, even a small manifest must fit the remaining heap. */
static void first_battery_path(void)
{
	const char *dir = BB_PROGRESS_ROOT "/Game Boy Advance/First Game [GAME-12345678]";
	bbg_game g;
	assert(!mkdir("sdmc:", 0700) && !mkdir(BBP_PARENT_DIR, 0700) && !mkdir(BBP_ROOT, 0700));
	assert(bbg_boot(BB_PROGRESS_ROOT));
	assert(bbm_gen_game_address(&g, dir, "test", BBP_PROGRESS_BACKUPS_DIR "/test"));
	assert(!mkdir(g.system_dir, 0700));
	strcpy(g.save_name, "First Game");
	assert(bbg_set_strong(&g, image, 36));
	g.lease = bbg_lease_take(g.owner);
	assert(g.lease && bbg_swap(&g, &(bbg_source){.kind=BBG_KIND_MOVE, .fill=empty_slot}) == BBG_OK);
	bbp_game game = {.system="gba", .key="test", .progress_dir=dir};
	char path[512], expected[512];
	snprintf(expected, sizeof expected, "%s/Slot 1/First Game.sav", dir);
	begin(64 * K);
	assert(bbp_path(path, sizeof path, BBP_BATTERY, &game, 0, NULL) > 0);
	counting = false;
	assert(io.in_bytes && !strcmp(path, expected) && access(path, F_OK) != 0);
	bbg_lease_drop(g.owner, g.lease);
}

int main(void)
{
	char tmp[4096];
	assert(test_mkdtemp(tmp, sizeof tmp, "io-chunks") && !chdir(tmp));
	for (unsigned i = 0; i < STATE; i++) image[i] = (unsigned char)(i * 19 + i / 257);
	first_battery_path();
	FILE *f = fopen("src.state", "wb");
	assert(f && fwrite(image, 1, STATE, f) == STATE && !fclose(f));

	/* 1. bbm_fingerprint(4.45 MiB): 256 KiB aligned unbuffered reads -> 18 reads (17 + EOF, down from 69 split reads). */
	uint32_t c1 = 0, c2 = 0, c3 = 0;
	uint64_t f1 = 0, f2 = 0, f3 = 0;
	begin((size_t)-1);
	assert(bbm_fingerprint("src.state", STATE, &c1, &f1));
	counting = false;
	assert(io.reads == 18 && io.unbuf == 1 && io.in_bytes == STATE);
	printf("bbm_fingerprint(256K): reads=%u unbuf=%u bytes=%llu\n", io.reads, io.unbuf, io.in_bytes);

	/* Fallbacks: 64 KiB -> 69; 4 KiB stack -> 1089; identical hashes. */
	begin(64 * K);
	assert(bbm_fingerprint("src.state", STATE, &c2, &f2));
	counting = false;
	assert(io.reads == 69 && c2 == c1 && f2 == f1);

	begin(0);
	assert(bbm_fingerprint("src.state", STATE, &c2, &f2));
	counting = false;
	assert(io.reads == 1089 && c2 == c1 && f2 == f1);

	/* 2. bbm_copy_and_verify(4.45 MiB): 17 reads + 17 writes (256 KiB buffered) + 18 reads (256 KiB verify + EOF). */
	begin((size_t)-1);
	assert(bbm_copy_and_verify("src.state", "dst.state", STATE, &c3, &f3));
	counting = false;
	assert(c3 == c1 && f3 == f1 && io.reads == 35 && io.writes == 17 && io.unbuf == 2 && io.iofbf == 1);
	printf("bbm_copy_and_verify: reads=%u writes=%u unbuf=%u iofbf=%u\n", io.reads, io.writes, io.unbuf, io.iofbf);

	/* 3. bbg_hash(4.45 MiB): 256 KiB unbuffered -> <=18 reads (down from 69 split reads). */
	uint64_t gsz = 0, gf = 0;
	uint32_t gc = 0;
	begin((size_t)-1);
	assert(bbg_hash("src.state", &gsz, &gc, &gf) == BBFS_OK);
	counting = false;
	assert(gsz == STATE && gc == c1 && gf == f1 && io.reads <= 18 && io.unbuf == 1 && io.req_bytes == STATE + 1);
	printf("bbg_hash(256K): reads=%u unbuf=%u bytes=%llu req=%llu\n", io.reads, io.unbuf, io.in_bytes, io.req_bytes);

	/* bbg_hash OOM fallback to 64 KiB succeeds when heap refuses 256 KiB. */
	begin(64 * K);
	assert(bbg_hash("src.state", &gsz, &gc, &gf) == BBFS_OK);
	counting = false;
	assert(gsz == STATE && gc == c1 && gf == f1 && io.reads == 69);

	/* 4. bbg_put(4.45 MiB): <=18 copy reads + 17 writes + <=18 verify reads = <=36 reads (down from 138). */
	begin((size_t)-1);
	assert(bbg_put("gen.state", "src.state", NULL, 0, &gsz, &gc, &gf) == BBFS_OK);
	counting = false;
	assert(gsz == STATE && gc == c1 && gf == f1 && io.reads <= 36 && io.writes == 17 && io.unbuf == 2);
	printf("bbg_put(256K): reads=%u writes=%u unbuf=%u\n", io.reads, io.writes, io.unbuf);

	/* 5. Tiny control files: bbfs_read clamps unbuffered requests to fstat size (no 256 KiB over-reads). */
	unsigned char tiny_id[36], tiny_man[300];
	memset(tiny_id, 'I', sizeof tiny_id);
	memset(tiny_man, 'M', sizeof tiny_man);
	f = fopen("game.id", "wb");
	assert(f && fwrite(tiny_id, 1, sizeof tiny_id, f) == sizeof tiny_id && !fclose(f));
	f = fopen("manifest.txt", "wb");
	assert(f && fwrite(tiny_man, 1, sizeof tiny_man, f) == sizeof tiny_man && !fclose(f));
	f = fopen("empty.txt", "wb");
	assert(f && !fclose(f));

	begin((size_t)-1);
	assert(bbg_hash("game.id", &gsz, &gc, &gf) == BBFS_OK);
	counting = false;
	assert(gsz == sizeof tiny_id && io.reads == 1 && io.in_bytes == sizeof tiny_id && io.req_bytes == sizeof tiny_id);

	begin((size_t)-1);
	assert(bbg_put("game_out.id", NULL, tiny_id, sizeof tiny_id, &gsz, &gc, &gf) == BBFS_OK);
	counting = false;
	assert(gsz == sizeof tiny_id && io.reads == 1 && io.in_bytes == sizeof tiny_id && io.req_bytes == sizeof tiny_id);

	bbfs_file *bf = NULL;
	unsigned char slurp[65537];
	size_t got = 0, total = 0;
	begin((size_t)-1);
	assert(bbfs_open_read("manifest.txt", &bf) == BBFS_OK);
	for (;;) {
		assert(bbfs_read(bf, slurp, sizeof slurp, &got) == BBFS_OK);
		if (!got) break;
		total += got;
	}
	assert(bbfs_close(bf) == BBFS_OK);
	counting = false;
	assert(total == sizeof tiny_man && io.reads == 2 && io.in_bytes == sizeof tiny_man && io.req_bytes == sizeof tiny_man + 1);

	begin((size_t)-1);
	assert(bbfs_open_read("empty.txt", &bf) == BBFS_OK);
	assert(bbfs_read(bf, slurp, sizeof slurp, &got) == BBFS_OK && got == 0);
	assert(bbfs_close(bf) == BBFS_OK);
	counting = false;
	assert(io.reads == 1 && io.in_bytes == 0 && io.req_bytes == 1);
	printf("tiny_files: clamped ok\n");

	/* 6. bbm_fingerprint on small/medium legacy files (180 B .id, 128 KiB card): clamped unbuffered reads, no over-read. */
	unsigned char tiny_card[128 * K];
	for (unsigned i = 0; i < sizeof tiny_card; i++) tiny_card[i] = (unsigned char)(i * 7 + 3);
	f = fopen("tiny.id", "wb");
	assert(f && fwrite(tiny_card, 1, 180, f) == 180 && !fclose(f));
	f = fopen("card.srm", "wb");
	assert(f && fwrite(tiny_card, 1, sizeof tiny_card, f) == sizeof tiny_card && !fclose(f));

	begin((size_t)-1);
	assert(bbm_fingerprint("tiny.id", 180, &c2, &f2));
	counting = false;
	assert(io.reads == 1 && io.in_bytes == 180 && io.req_bytes == 181);
	assert(!bbm_fingerprint("tiny.id", 179, &c2, &f2));   /* trailing byte beyond expected size must fail */

	begin((size_t)-1);
	assert(bbm_fingerprint("card.srm", sizeof tiny_card, &c2, &f2));
	counting = false;
	assert(io.reads == 2 && io.in_bytes == sizeof tiny_card && io.req_bytes == sizeof tiny_card + 1);
	assert(!bbm_fingerprint("card.srm", sizeof tiny_card - 1, &c2, &f2));
	assert(c2 == (uint32_t)crc32(0, tiny_card, sizeof tiny_card) && f2 == bbm_fnv1a64_step(14695981039346656037ull, tiny_card, sizeof tiny_card));
	printf("bbm_fingerprint(small): clamped ok\n");

	puts("io_chunks: PASS");
	return 0;
}
