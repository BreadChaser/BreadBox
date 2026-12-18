/* The ledger file through the real safe-file helper: a damaged primary with a
 * readable backup reads the backup, a missing ledger reads as
 * empty, and only a ledger with no good copy reads as unusable. */
#include <assert.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "../../app/services/bb_forwarder_sd.c"

const bb_forwarder_platform *bb_forwarder_io;

static void *alloc(size_t n) { return malloc(n); }
static void dealloc(void *p) { free(p); }

static bool no(void) { return false; }
static bool homebrew(void) { return false; }
static int32_t service_refused(void) { return -1; }
static void nothing(void) {}
static bool writer_refused;
static bool writer_begin(void) { return !writer_refused; }

static const bb_forwarder_platform io = {
	.homebrew = homebrew, .closing = no, .writer_begin = writer_begin, .writer_end = nothing,
	.service_open = service_refused,
	.candidates = safe_candidates, .name = safe_name, .load = safe_load, .release = safe_release,
	.write = safe_write, .verify = safe_verify, .alloc = alloc, .dealloc = dealloc,
};

static bb_forwarder_ledger *with_entry(uint8_t mark)
{
	static bb_forwarder_ledger ledger;
	memset(&ledger, 0, sizeof(ledger));
	ledger.owners[mark].identity[0] = mark;
	return &ledger;
}

static void damage(const char *path)
{
	FILE *f = fopen(path, "r+b");
	assert(f && !fseek(f, 100, SEEK_SET) && fputc(0x5a, f) != EOF && !fclose(f));
}

// Simulate Back arriving during a slow product read. Include a foreign ID
// and an SD/NAND collision that must never reach the product reader.
static unsigned counts, lists, products, stop_at;
static bool back;
static int32_t service_ok(void) { return 0; }
static bool count_titles(bool sd, uint32_t *n)
{
	++counts;
	*n = sd ? 10 : 1;
	return true;
}
static bool list(bool sd, uint32_t cap, uint64_t *ids, uint32_t *n)
{
	++lists;
	assert(cap == (sd ? 10u : 1u));
	for (unsigned i = 0; i < cap; ++i)
		ids[i] = BB_FORWARDER_TITLE_FIRST + 256 * i;
	if (sd) ids[9] = BB_FORWARDER_TITLE_FIRST - 256;
	*n = cap;
	return true;
}
static bool product(uint64_t id, char *out)
{
	assert(id == BB_FORWARDER_TITLE_FIRST + 256 * (++products));
	memset(out, 0, 16);
	if (products == stop_at) {
		usleep(1000);
		__atomic_store_n(&back, true, __ATOMIC_RELEASE);
	}
	return true;
}

static void scan(void)
{
	bb_forwarder_platform fake = io;
	fake.service_open = service_ok;
	fake.service_close = nothing;
	fake.title_count = count_titles;
	fake.title_list = list;
	fake.product = product;
	bb_forwarder_io = &fake;
	static bb_forwarder_inventory result;
	for (stop_at = 3; stop_at <= 9; ++stop_at) {
		back = false;
		counts = lists = products = 0;
		assert(bb_forwarder_refresh_sd(&result, &back) == (stop_at == 9));
		assert(counts == 2 && lists == 2 && products == (back ? stop_at : 8));
		// The corrupt cache needs repair. Even Back on the final product
		// read must leave it untouched. Only the completed scan repairs it.
		assert(read_ledger(NULL, &result.ledger) == !back);
	}
	bb_forwarder_io = &io;
}

int main(void)
{
	bb_forwarder_io = &io;
	assert(!mkdir(BBP_ROOT, 0777));
	static bb_forwarder_ledger read;

	read.owners[0].identity[0] = 9;
	assert(read_ledger(NULL, &read));   /* no ledger yet: empty */
	assert(!read.owners[0].identity[0]);

	assert(save_ledger(NULL, with_entry(1)));
	assert(save_ledger(NULL, with_entry(2)));   /* entry 1 becomes the backup */
	assert(read_ledger(NULL, &read) && read.owners[2].identity[0] == 2);

	damage(LEDGER);
	assert(read_ledger(NULL, &read) && read.owners[1].identity[0] == 1 && !read.owners[2].identity[0]);

	assert(save_ledger(NULL, with_entry(3)));   /* the damaged copy never becomes the backup */
	assert(read_ledger(NULL, &read) && read.owners[3].identity[0] == 3);

	char backup[SAFE_PATH_CAP];
	assert(safe_candidate_path(backup, LEDGER, SAFE_BACKUP));
	damage(LEDGER);
	damage(backup);
	assert(!read_ledger(NULL, &read));   /* no good copy: the console decides (bb_forwarder_refresh) */
	/* The AM service or the SD writer admission refusing is named as such, not as the title list. */
	uint8_t cia[16] = {0};
	bb_forwarder_failed_at = BB_FW_AT_NONE;
	assert(bb_forwarder_install_sd(cia, sizeof(cia), NULL) == BB_FW_UNAVAILABLE && bb_forwarder_failed_at == BB_FW_AT_SERVICE);
	scan();
	writer_refused = true;
	bb_forwarder_failed_at = BB_FW_AT_NONE;
	assert(bb_forwarder_install_sd(cia, sizeof(cia), NULL) == BB_FW_UNAVAILABLE && bb_forwarder_failed_at == BB_FW_AT_SERVICE);
	puts("forwarder ledger file: ok");
	return 0;
}
