#define _GNU_SOURCE /* memmem */
/* The Add to Home Menu transaction against a fake console. The ledger is a
 * cache: every case checks that the console's own titles decide, that one
 * broken shortcut never blocks another, and that a full card never disables an
 * installed shortcut. */
#include <assert.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bb_forwarder_tx.h"

enum { CIA_SIZE = 57280, TMD = 0x2dc0 };

typedef struct {
	bool present, foreign, unknown, mixed;
	uint8_t identity[32];
	bb_forwarder_content content;
	uint16_t version;
} title;

static struct {
	bb_forwarder_ledger ledger;
	bool ledger_bad, full, fail_finish, finish_mixed, no_room;
	unsigned saves, fail_write, canceled, visible, step, cut;
	title titles[BB_FORWARDER_TITLE_SLOTS];
	bool active;
	size_t written;
	uint8_t incoming[CIA_SIZE];
} *shared;
#define store (*shared)

static void boundary(void)
{
	if (++store.step == store.cut)
		_exit(33);
}

static uint64_t slot_id(unsigned slot) { return BB_FORWARDER_TITLE_FIRST + UINT64_C(0x100) * slot; }
static unsigned slot_of(uint64_t id) { return (unsigned)((id - BB_FORWARDER_TITLE_FIRST) >> 8); }

static bool read_ledger(void *ctx, bb_forwarder_ledger *out)
{
	(void)ctx;
	if (store.ledger_bad)
		return false;
	*out = store.ledger;
	return true;
}

static bool save_ledger(void *ctx, const bb_forwarder_ledger *ledger)
{
	(void)ctx;
	boundary();
	if (store.full)
		return false;   /* the card is full: the old ledger stays */
	store.ledger = *ledger;
	store.ledger_bad = false;
	++store.saves;
	boundary();
	return true;
}

static bool inventory(void *ctx, bool occupied[BB_FORWARDER_TITLE_SLOTS], unsigned *count)
{
	(void)ctx;
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i)
		occupied[i] = store.titles[i].present;
	*count = store.visible;
	return true;
}

static bb_forwarder_presence inspect(void *ctx, uint64_t id, bb_forwarder_content *content,
				     uint16_t *version, uint8_t identity[32])
{
	(void)ctx;
	const title *t = &store.titles[slot_of(id)];
	if (!t->present)
		return BB_FW_TITLE_MISSING;
	if (t->unknown)
		return BB_FW_TITLE_UNKNOWN;
	if (t->foreign)
		return BB_FW_TITLE_FOREIGN;
	*content = t->content;
	if (identity)
		memcpy(identity, t->identity, 32);
	if (version)
		*version = t->version;
	return t->mixed ? BB_FW_TITLE_MIXED : BB_FW_TITLE_READ;
}

static bool begin(void *ctx)
{
	(void)ctx;
	boundary();
	assert(!store.active);
	store.active = true;
	store.written = 0;
	boundary();
	return true;
}

static bool write_bytes(void *ctx, size_t offset, const uint8_t *data, size_t n, size_t *out)
{
	(void)ctx;
	boundary();
	assert(store.active && offset == store.written && data && n && offset + n <= CIA_SIZE);
	memcpy(store.incoming + offset, data, n);
	store.written += n;
	*out = (store.fail_write && offset == 16384) ? n - 1 : n;
	boundary();
	return true;
}

static uint64_t get_be(const uint8_t *p, unsigned n)
{
	uint64_t v = 0;
	while (n--)
		v = v << 8 | *p++;
	return v;
}

/* AM publishes what it was sent: title ID from the TMD, identity from .code. */
static bool finish(void *ctx)
{
	(void)ctx;
	boundary();
	assert(store.active && store.written == CIA_SIZE);
	store.active = false; // AM takes the handle even when it reports failure.
	if (store.fail_finish)
		return false;
	const uint8_t *cia = store.incoming;
	title *t = &store.titles[slot_of(get_be(cia + TMD + 0x18c, 8))];
	uint16_t version = (uint16_t)get_be(cia + TMD + 0x1dc, 2);
	assert(version == (t->present && !t->foreign ? t->version + 1 : 1));
	const uint8_t *arg = memmem(cia, CIA_SIZE, BB_FORWARDER_SLOT_MARKER, BB_FORWARDER_SLOT_MARKER_SIZE);
	assert(arg);
	*t = (title){.present = true, .version = version, .mixed = store.finish_mixed};
	memcpy(t->identity, arg + BB_FORWARDER_SLOT_MARKER_SIZE + BB_FORWARDER_ID_OFFSET, 32);
	bb_forwarder_packed_content(cia, &t->content);
	boundary();
	return true;
}

static void cancel(void *ctx)
{
	(void)ctx;
	assert(store.active);
	store.active = false;
	++store.canceled;
}

static bool room(void *ctx, size_t bytes)
{
	(void)ctx;
	assert(bytes == CIA_SIZE);
	return !store.no_room;
}

static const bb_forwarder_ops ops = {
	.read_ledger = read_ledger, .save_ledger = save_ledger,
	.inventory = inventory, .inspect = inspect, .begin = begin, .write = write_bytes,
	.finish = finish, .cancel = cancel, .room = room,
};

/* The progress card's Cancel button: on screen only while a tap on it can stop the install. */
static struct { bool shown; unsigned shows, hides, tap_after, polls, final_write_polls; bool wrong; } button;
static bool button_begin(void *ctx) { if (button.shown) button.wrong = true; return begin(ctx); }
static bool button_write(void *ctx, size_t offset, const uint8_t *data, size_t n, size_t *out)
{
	bool last = offset + n == CIA_SIZE;
	if (button.shown == last) button.wrong = true;   /* Cancel is up for every write but the final one, which no poll follows */
	if (last) button.final_write_polls = button.polls;   /* nothing reads Cancel from here on */
	return write_bytes(ctx, offset, data, n, out);
}
static bool button_finish(void *ctx) { if (button.shown) button.wrong = true; return finish(ctx); }   /* past the point of no return */
static bool button_canceled(void *ctx)
{
	(void)ctx;
	if (!button.shown) button.wrong = true;   /* polled with the button gone: nothing may be asked here */
	unsigned poll = ++button.polls;
	return button.tap_after && poll > button.tap_after;
}
static void button_set(void *ctx, bool on) { (void)ctx; button.shown = on; on ? button.shows++ : button.hides++; }
static const bb_forwarder_ops button_ops = {
	.read_ledger = read_ledger, .save_ledger = save_ledger, .inventory = inventory, .inspect = inspect,
	.begin = button_begin, .write = button_write, .finish = button_finish, .cancel = cancel,
	.canceled = button_canceled, .cancelable = button_set, .room = room,
};

static uint8_t original[CIA_SIZE], cia[CIA_SIZE];
static uint16_t icon[BB_FORWARDER_ICON_PIXELS];

typedef struct { uint8_t arg[BB_FORWARDER_ARG_SIZE]; } game;

static game make_game(uint8_t id, uint8_t home_slot)
{
	game g = {.arg = "BBFW\1"};
	memcpy(g.arg + BB_FORWARDER_SYSTEM_OFFSET, "ps1", 4);
	g.arg[BB_FORWARDER_ID_OFFSET] = home_slot;   /* the identity's first bytes pick the home slot */
	g.arg[BB_FORWARDER_ID_OFFSET + 31] = id;
	return g;
}

static const uint8_t *identity(const game *g) { return g->arg + BB_FORWARDER_ID_OFFSET; }

static bb_forwarder_result install(const game *g)
{
	memcpy(cia, original, sizeof(cia));
	bb_forwarder_spec spec = {
		.old_mib = 80,
		.short_title = "Game", .long_title = "Game", .publisher = "BreadBox",
		.icon = icon, .icon_pixels = BB_FORWARDER_ICON_PIXELS, .arg = g->arg, .arg_size = sizeof(g->arg),
	};
	return bb_forwarder_install(&ops, cia, sizeof(cia), &spec);
}

static bb_forwarder_result install_with_button(const game *g)
{
	memcpy(cia, original, sizeof(cia));
	bb_forwarder_spec spec = {
		.old_mib = 80,
		.short_title = "Game", .long_title = "Game", .publisher = "BreadBox",
		.icon = icon, .icon_pixels = BB_FORWARDER_ICON_PIXELS, .arg = g->arg, .arg_size = sizeof(g->arg),
	};
	return bb_forwarder_install(&button_ops, cia, sizeof(cia), &spec);
}

static bool owned(const game *g, unsigned slot) { return bb_forwarder_owned(&ops, slot_id(slot), identity(g)); }
static bb_forwarder_inventory checked;
static bool installed(const game *g)
{
	bool present;
	assert(bb_forwarder_refresh(&ops, &checked, NULL));
	assert(bb_forwarder_status_from_inventory(&checked, identity(g), &present));
	return present;
}

static int ledger_slot(const game *g)
{
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i)
		if (!memcmp(store.ledger.owners[i].identity, identity(g), 32))
			return (int)i;
	return -1;
}

static unsigned tiles(const game *g)
{
	unsigned n = 0;
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i)
		n += store.titles[i].present && !memcmp(store.titles[i].identity, identity(g), 32);
	return n;
}

static void reset(void)
{
	memset(&store, 0, sizeof(store));
}

/* The ledger agrees with the console after a refresh. */
static void ledger_matches_console(void)
{
	assert(bb_forwarder_refresh(&ops, &checked, NULL));
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i) {
		const title *t = &store.titles[i];
		const bb_forwarder_owner *o = &store.ledger.owners[i];
		bool ours = t->present && !t->foreign && !t->unknown;
		if (!t->unknown)
			assert(ours ? !memcmp(o->identity, t->identity, 32) : !memcmp(o, &(bb_forwarder_owner){0}, sizeof(*o)));
		if (ours && !t->mixed)
			assert(!memcmp(&o->content, &t->content, sizeof(t->content)));
	}
}

/* Power cut at every step of a fresh install and of an update. Returns the
 * boundaries the run passed; a requested cut inside them must have fired. */
static unsigned crash_at(unsigned cut, bool replacement)
{
	reset();
	game a = make_game(1, 1), other = make_game(2, 5);
	assert(install(&other) == BB_FW_OK);
	if (replacement) {
		assert(install(&a) == BB_FW_OK && store.titles[1].present);
		store.visible = 300;
	}
	store.step = 0;
	store.cut = cut;
	pid_t child = fork();
	assert(child >= 0);
	if (!child) {
		assert(install(&a) == BB_FW_OK);
		_exit(0);
	}
	int status;
	assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
	unsigned steps = store.step;
	assert(WEXITSTATUS(status) == (cut && cut <= steps ? 33 : 0));
	assert(!cut || cut > steps || steps == cut);
	store.cut = 0;
	store.active = false; // importing content is discarded on boot before AM finish
	/* old content, new content: either way the tile launches, and the other shortcut too */
	assert(!replacement || store.titles[1].present);
	assert(owned(&a, 1) == store.titles[1].present && installed(&a) == store.titles[1].present);
	assert(owned(&other, 5) && installed(&other));
	ledger_matches_console();
	assert(install(&a) == BB_FW_OK && tiles(&a) == 1);
	return steps;
}

/* A full card never disables a shortcut or hides it from status. */
static void full_card(void)
{
	reset();
	game a = make_game(1, 1), b = make_game(2, 2);
	assert(install(&a) == BB_FW_OK);
	store.full = true;
	assert(install(&b) == BB_FW_OK);   /* AM had room; the ledger write did not */
	assert(ledger_slot(&b) < 0);
	assert(owned(&a, 1) && owned(&b, 2) && installed(&a) && installed(&b));
	assert(install(&b) == BB_FW_OK && tiles(&b) == 1 && store.titles[2].version == 2);
	assert(bb_forwarder_refresh(&ops, &checked, NULL) && ledger_slot(&b) < 0);   /* nothing saved, nothing lost */
	store.full = false;
	ledger_matches_console();
	assert(ledger_slot(&b) == 2);
}

/* Lost ledger, damaged ledger, and restoration of an older ledger. */
static void lost_ledger(void)
{
	reset();
	game a = make_game(1, 1), b = make_game(2, 2);
	assert(install(&a) == BB_FW_OK && install(&b) == BB_FW_OK);
	bb_forwarder_ledger older = store.ledger;
	memset(&store.ledger, 0, sizeof(store.ledger));   /* file deleted or SD reformatted */
	assert(owned(&a, 1) && installed(&a));
	assert(install(&a) == BB_FW_OK && tiles(&a) == 1 && store.titles[1].version == 2);   /* no second tile */
	/* Edit installs the entire new exheader on the same tile, including both sets of mode flags. */
	assert(!memcmp(store.incoming + 0x3d0c, (uint8_t[]){3, 1, 0x34, 0x30}, 4));
	assert(!memcmp(store.incoming + 0x410c, (uint8_t[]){3, 1, 0x35, 0x18}, 4));
	ledger_matches_console();

	store.ledger_bad = true;   /* no readable copy at all */
	assert(owned(&b, 2) && installed(&b));
	assert(install(&b) == BB_FW_OK && tiles(&b) == 1);
	assert(!store.ledger_bad);
	ledger_matches_console();

	/* an older backup restored: it lists a game whose tile now holds another */
	store.ledger = older;
	memcpy(store.ledger.owners[2].identity, identity(&a), 32);
	memset(&store.ledger.owners[1], 0, sizeof(store.ledger.owners[1]));
	assert(installed(&a) && owned(&a, 1) && owned(&b, 2));   /* status for b waits for the refresh */
	ledger_matches_console();
	assert(ledger_slot(&a) == 1 && ledger_slot(&b) == 2 && installed(&b));
}

/* A tile deleted in Data Management gives its ID back. */
static void deleted_outside(void)
{
	reset();
	game a = make_game(1, 3);
	assert(install(&a) == BB_FW_OK && ledger_slot(&a) == 3);
	store.titles[3].present = false;
	assert(!installed(&a) && !owned(&a, 3));
	ledger_matches_console();
	assert(ledger_slot(&a) < 0);
	store.titles[3] = (title){.present = true, .foreign = true};   /* someone else's title took the ID */
	assert(install(&a) == BB_FW_OK && store.titles[4].present && ledger_slot(&a) == 4);
	assert(store.titles[3].foreign);   /* never overwritten */
}

/* An update AM did not finish lists both contents: still ours, nothing blocked. */
static void both_listed(void)
{
	reset();
	game a = make_game(1, 1), b = make_game(2, 2);
	assert(install(&a) == BB_FW_OK && install(&b) == BB_FW_OK);
	store.titles[1].mixed = true;
	assert(owned(&a, 1) && installed(&a) && owned(&b, 2));
	ledger_matches_console();
	assert(ledger_slot(&a) == 1);
	assert(install(&b) == BB_FW_OK);
	assert(install(&a) == BB_FW_OK && tiles(&a) == 1 && !store.titles[1].mixed);
	store.finish_mixed = true;   /* AM reports success but both stay listed */
	assert(install(&a) == BB_FW_INSTALL_FAILED && owned(&a, 1));
	store.finish_mixed = false;
}

/* A title that cannot be read blocks only itself; nothing foreign is touched. */
static void refusals(void)
{
	reset();
	game a = make_game(1, 1), b = make_game(2, 2), c = make_game(3, 7);
	assert(install(&a) == BB_FW_OK && install(&b) == BB_FW_OK);
	store.titles[1].unknown = true;
	assert(!owned(&a, 1) && owned(&b, 2) && installed(&b));
	bool present;
	assert(!bb_forwarder_status_from_inventory(&checked, identity(&a), &present));
	assert(!bb_forwarder_status_from_inventory(&checked, identity(&c), &present));
	assert(install(&a) == BB_FW_CONFLICT && install(&b) == BB_FW_OK);
	ledger_matches_console();
	assert(ledger_slot(&a) == 1);   /* unreadable: its entry is kept */
	store.titles[1].unknown = false;

	store.titles[7] = (title){.present = true, .foreign = true};
	assert(install(&c) == BB_FW_OK && store.titles[8].present && store.titles[7].foreign);
	/* the marker with another game's identity is never overwritten for this one */
	assert(!owned(&a, 2) && !owned(&b, 1));

	store.fail_finish = true;
	bb_forwarder_content kept = store.titles[1].content;
	assert(install(&a) == BB_FW_INSTALL_FAILED && !store.active && !store.canceled);
	assert(owned(&a, 1) && !memcmp(&kept, &store.titles[1].content, sizeof(kept)));
	store.fail_finish = false;
	store.fail_write = 1;
	assert(install(&a) == BB_FW_INSTALL_FAILED && store.canceled == 1 && owned(&a, 1));
	store.fail_write = 0;

	store.visible = 300;
	game d = make_game(4, 20);
	assert(install(&d) == BB_FW_FULL && !store.titles[20].present);
	assert(install(&a) == BB_FW_OK);   /* an update needs no new slot */

	store.ledger.owners[30] = store.ledger.owners[1];   /* a stale duplicate entry */
	assert(installed(&a));
	store.visible = 0;
	assert(install(&a) == BB_FW_OK && tiles(&a) == 1);
	assert(!memcmp(&store.ledger.owners[30], &(bb_forwarder_owner){0}, sizeof(bb_forwarder_owner)));
}

/* Review high 3: a restored old ledger claims slot x for A while x now holds an
 * unreadable title, and A is verified at y. The verified title wins in both slot orders. */
static void stale_unreadable_claim(unsigned x, unsigned y)
{
	reset();
	game a = make_game(1, (uint8_t)y);
	assert(install(&a) == BB_FW_OK && store.titles[y].present);
	memset(&store.ledger, 0, sizeof(store.ledger));
	memcpy(store.ledger.owners[x].identity, identity(&a), 32);   /* the stale claim */
	store.titles[x] = (title){.present = true, .unknown = true};
	assert(bb_forwarder_refresh(&ops, &checked, NULL) && ledger_slot(&a) == (int)y);
	assert(install(&a) == BB_FW_OK && store.titles[y].version == 2 && tiles(&a) == 1);
	store.visible = 300;   /* at capacity the update still finds its own slot */
	assert(install(&a) == BB_FW_OK && store.titles[y].version == 3);
}

/* A card without room for the package: the plain notice, before AM starts. */
static void no_room(void)
{
	reset();
	game a = make_game(1, 1);
	store.no_room = true;
	assert(install(&a) == BB_FW_STORAGE && !store.titles[1].present && !store.active);
	store.no_room = false;
	assert(install(&a) == BB_FW_OK);
}

static void cancel_button(void)
{
	game a = make_game(1, 1);
	reset();
	memset(&button, 0, sizeof(button));
	/* Untouched: the button is up for the writes only, gone again before the install is finished. */
	assert(install_with_button(&a) == BB_FW_OK && !button.wrong);
	assert(button.shows == 1 && button.hides == 1 && !button.shown && store.titles[1].present);
	/* one poll per chunk, none after the final write started: the cutoff is decided where Cancel goes away */
	assert(button.polls == 4 && button.final_write_polls == 4);
	/* A tap on it during the writes does what B does: the install is cancelled and nothing is left installed. */
	reset();
	memset(&button, 0, sizeof(button));
	button.tap_after = 2;
	assert(install_with_button(&a) == BB_FW_CANCELED && !button.wrong);
	assert(store.canceled == 1 && !store.titles[1].present && !store.active);
	assert(button.shows == 1 && button.hides == 0);   /* the card is replaced by the answer, not drawn again */
	/* a tap seen by the last poll (just before the final write) is honoured: Cancel is still up at that poll */
	reset();
	memset(&button, 0, sizeof(button));
	button.tap_after = 3;
	assert(install_with_button(&a) == BB_FW_CANCELED && !button.wrong);
	assert(store.canceled == 1 && !store.titles[1].present && button.polls == 4 && button.hides == 0);
}

int main(int argc, char **argv)
{
	assert(argc == 2);
	shared = mmap(NULL, sizeof(*shared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	assert(shared != MAP_FAILED);
	FILE *file = fopen(argv[1], "rb");
	assert(file && fread(original, 1, sizeof(original), file) == sizeof(original) && !fclose(file));
	for (int replacement = 0; replacement < 2; ++replacement) {
		unsigned steps = crash_at(0, replacement);   /* no cut: count the boundaries */
		assert(steps == 14);                          /* begin, 4 chunk writes, finish, ledger save: 2 each */
		for (unsigned cut = 1; cut <= steps; ++cut)
			assert(crash_at(cut, replacement) == cut);
	}
	stale_unreadable_claim(3, 9);
	stale_unreadable_claim(9, 3);
	no_room();
	full_card();
	lost_ledger();
	deleted_outside();
	both_listed();
	refusals();
	cancel_button();
	assert(!munmap(shared, sizeof(*shared)));
	puts("forwarder transaction: ok");
}
