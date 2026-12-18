#include <stdlib.h>
#include <string.h>

#include "bb_forwarder_tx.h"

#ifdef BB_FORWARDER_OVERLAY_BUILD
#include "forwarder_context.h"
#define malloc bb_forwarder_io->alloc
#define free bb_forwarder_io->dealloc
#endif

#define FAIL(at, result) return (bb_forwarder_failed_at = (at), (result))

static bool has_owner(const bb_forwarder_owner *owner)
{
	return memcmp(owner->identity, (uint8_t[32]){0}, 32) != 0;
}

static uint64_t slot_id(unsigned slot)
{
	return BB_FORWARDER_TITLE_FIRST + UINT64_C(0x100) * slot;
}

static bool ours(bb_forwarder_presence state)
{
	return state == BB_FW_TITLE_READ || state == BB_FW_TITLE_MIXED;
}

// The title in this slot is our shortcut for this game, read from the console.
static bool holds(const bb_forwarder_ops *ops, unsigned slot, const uint8_t identity[32])
{
	bb_forwarder_content found;
	uint8_t embedded[32];
	return ours(ops->inspect(ops->ctx, slot_id(slot), &found, NULL, embedded)) &&
	       !memcmp(embedded, identity, 32);
}

static int listed_at(const bb_forwarder_ledger *ledger, const uint8_t identity[32])
{
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i)
		if (!memcmp(ledger->owners[i].identity, identity, 32))
			return (int)i;
	return -1;
}

static bool listed(const bb_forwarder_ledger *ledger, const uint8_t identity[32])
{
	return listed_at(ledger, identity) >= 0;
}

static bool stopped(const bool *cancel)
{
	return cancel && __atomic_load_n(cancel, __ATOMIC_ACQUIRE);
}

// Make the ledger say what the console holds. Retires entries whose title is
// gone or foreign, corrects content after an update, adopts shortcuts the
// ledger lost. A title that cannot be read keeps its entry. Returns false on cancel or
// title list failure; *changed says the ledger needs a save.
static bool reconcile(const bb_forwarder_ops *ops, bb_forwarder_ledger *ledger,
		      bool *occupied, unsigned *visible, bool *changed, bool *unknown, const bool *cancel)
{
	void *ctx = ops->ctx;
	*changed = false;
	if (!ops->read_ledger(ctx, ledger)) {
		memset(ledger, 0, sizeof(*ledger));
		*changed = true;
	}
	if (stopped(cancel) || !ops->inventory(ctx, occupied, visible))
		return false;
	bb_forwarder_owner *owners = ledger->owners;
	// Pass 1 checks every entry; pass 2 adopts titles no entry claims, after
	// pass 1 so a verified entry keeps its slot over a duplicate tile.
	for (unsigned pass = 0; pass < 2; ++pass) {
		for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i) {
			bb_forwarder_owner *owner = &owners[i];
			if (has_owner(owner) == (pass == 1))
				continue;
			if (!occupied[i]) {
				if (has_owner(owner)) {
					memset(owner, 0, sizeof(*owner));
					*changed = true;
				}
				continue;
			}
			if (stopped(cancel)) return false;
			bb_forwarder_owner seen = {0};
			bb_forwarder_presence state = ops->inspect(ctx, slot_id(i), &seen.content, NULL, seen.identity);
			if (state == BB_FW_TITLE_UNKNOWN) {
				if (unknown) unknown[i] = true;
				continue;
			}
			if (!ours(state) || !has_owner(&seen)) {
				if (has_owner(owner)) {
					memset(owner, 0, sizeof(*owner));
					*changed = true;
				}
				continue;
			}
			if (state == BB_FW_TITLE_MIXED && has_owner(owner))
				seen.content = owner->content;
			if (!memcmp(owner, &seen, sizeof(seen)))
				continue;
			bb_forwarder_owner keep = *owner;
			memset(owner, 0, sizeof(*owner));
			// A verified title wins over a claim whose title cannot be read
			// (a stale ledger restored over a reused slot).
			int claim = pass == 1 ? listed_at(ledger, seen.identity) : -1;
			bb_forwarder_content unused;
			if (stopped(cancel)) return false;
			if (claim >= 0 && ops->inspect(ctx, slot_id((unsigned)claim), &unused, NULL, NULL) == BB_FW_TITLE_UNKNOWN) {
				memset(&owners[claim], 0, sizeof(owners[claim]));
				*changed = true;
			}
			if (!listed(ledger, seen.identity))
				*owner = seen;
			*changed |= memcmp(owner, &keep, sizeof(keep)) != 0;
		}
	}
	return true;
}

static bb_forwarder_result install(const bb_forwarder_ops *ops, uint8_t *cia,
				   size_t size, const bb_forwarder_spec *input,
				   bb_forwarder_ledger *ledger, bb_forwarder_slot *slots, bool *occupied)
{
	void *ctx = ops->ctx;
	if (!input || !bb_forwarder_arg_valid(input->arg, input->arg_size))
		FAIL(BB_FW_AT_ARG, BB_FW_BAD_PACKAGE);
	unsigned visible;
	bool changed;
	if (!reconcile(ops, ledger, occupied, &visible, &changed, NULL, NULL))
		FAIL(BB_FW_AT_LIST, BB_FW_UNAVAILABLE);
	if (changed)
		ops->save_ledger(ctx, ledger); // a cache: a full card must not stop the install

	const uint8_t *identity = input->arg + BB_FORWARDER_ID_OFFSET;
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i) {
		bb_forwarder_owner *owner = &ledger->owners[i];
		slots[i] = occupied[i] || has_owner(owner) ? BB_FORWARDER_SLOT_OCCUPIED : BB_FORWARDER_SLOT_FREE;
		if (!memcmp(owner->identity, identity, 32))
			slots[i] = BB_FORWARDER_SLOT_OWNED;
	}
	uint64_t id = bb_forwarder_title_id(identity, slots);
	if (!id)
		FAIL(BB_FW_AT_SLOT, BB_FW_NO_SLOT);
	unsigned slot = (unsigned)((id - BB_FORWARDER_TITLE_FIRST) >> 8);
	bb_forwarder_content found;
	uint8_t embedded[32];
	uint16_t version = 0;
	bb_forwarder_presence state = ops->inspect(ctx, id, &found, &version, embedded);
	bool replace = ours(state) && !memcmp(embedded, identity, 32);
	if (state != BB_FW_TITLE_MISSING && !replace)
		FAIL(BB_FW_AT_CONFLICT, BB_FW_CONFLICT);
	if (visible >= 300 && !replace)
		FAIL(BB_FW_AT_FULL, BB_FW_FULL);

	bb_forwarder_spec spec = *input;
	spec.title_id = id;
	if (replace) {
		if (version == UINT16_MAX)
			FAIL(BB_FW_AT_VERSION, BB_FW_BAD_PACKAGE);
		spec.version = version + 1;
		spec.previous_content_id = found.content_id;
	}
	if (!bb_forwarder_pack(cia, size, &spec))
		return BB_FW_BAD_PACKAGE; // the packer named its check
	if (ops->room && !ops->room(ctx, size))
		FAIL(BB_FW_AT_ROOM, BB_FW_STORAGE);
	if (!ops->begin(ctx))
		FAIL(BB_FW_AT_BEGIN, BB_FW_INSTALL_FAILED);
	if (ops->cancelable)
		ops->cancelable(ctx, true);

	for (size_t at = 0; at < size;) {
		if (ops->canceled && ops->canceled(ctx)) {
			ops->cancel(ctx);
			FAIL(BB_FW_AT_CANCELED, BB_FW_CANCELED);
		}
		size_t left = size - at;
		size_t bytes = left < 16384 ? left : 16384;
		// The one cutoff: the poll above was the last that can abort. The card loses Cancel before the final
		// write, so a tap that lands during it is not one the player could see a button for, and nothing after
		// this reads Cancel.
		if (bytes == left && ops->cancelable)
			ops->cancelable(ctx, false);
		size_t written = 0;
		if (!ops->write(ctx, at, cia + at, bytes, &written) || written != bytes) {
			ops->cancel(ctx);
			FAIL(BB_FW_AT_WRITE, BB_FW_INSTALL_FAILED);
		}
		at += bytes;
	}
	if (!ops->finish(ctx))
		FAIL(BB_FW_AT_FINISH, BB_FW_INSTALL_FAILED);
	bb_forwarder_owner *owner = &ledger->owners[slot];
	bb_forwarder_packed_content(cia, &owner->content);
	memcpy(owner->identity, identity, 32);
	if (ops->inspect(ctx, id, &found, NULL, embedded) != BB_FW_TITLE_READ ||
	    memcmp(&found, &owner->content, sizeof(found)) || memcmp(embedded, identity, 32))
		FAIL(BB_FW_AT_VERIFY, BB_FW_INSTALL_FAILED);
	ops->save_ledger(ctx, ledger); // the next refresh adopts it if this fails
	return BB_FW_OK;
}

bb_forwarder_result bb_forwarder_install(const bb_forwarder_ops *ops, uint8_t *cia,
					 size_t size, const bb_forwarder_spec *spec)
{
	bb_forwarder_ledger *ledger = malloc(sizeof(*ledger));
	bb_forwarder_slot *slots = malloc(BB_FORWARDER_TITLE_SLOTS * sizeof(*slots));
	bool *occupied = malloc(BB_FORWARDER_TITLE_SLOTS * sizeof(*occupied));
	bb_forwarder_result result = BB_FW_NO_MEMORY;
	bb_forwarder_failed_at = BB_FW_AT_MEMORY;
	if (ledger && slots && occupied) {
		bb_forwarder_failed_at = BB_FW_AT_NONE;
		result = install(ops, cia, size, spec, ledger, slots, occupied);
	}
	free(occupied);
	free(slots);
	free(ledger);
	return result;
}

bool bb_forwarder_refresh(const bb_forwarder_ops *ops, bb_forwarder_inventory *result, const bool *cancel)
{
	bool *occupied = malloc(BB_FORWARDER_TITLE_SLOTS * sizeof(*occupied));
	unsigned visible;
	bool changed = false;
	memset(result->unknown, 0, sizeof(result->unknown));
	bool ok = occupied && reconcile(ops, &result->ledger, occupied, &visible, &changed, result->unknown, cancel) &&
	          !stopped(cancel);
	if (ok && changed)
		ops->save_ledger(ops->ctx, &result->ledger);
	free(occupied);
	return ok;
}

bool bb_forwarder_owned(const bb_forwarder_ops *ops, uint64_t id, const uint8_t identity[32])
{
	if (id < slot_id(0) || id >= slot_id(BB_FORWARDER_TITLE_SLOTS) || (id & 0xff) ||
	    !memcmp(identity, (uint8_t[32]){0}, 32))
		return false;
	return holds(ops, (unsigned)((id - slot_id(0)) >> 8), identity);
}

bool bb_forwarder_status_from_inventory(const bb_forwarder_inventory *result,
				       const uint8_t identity[32], bool *installed)
{
	if (!memcmp(identity, (uint8_t[32]){0}, 32))
		return false;
	int slot = listed_at(&result->ledger, identity);
	*installed = slot >= 0 && !result->unknown[slot];
	// An unrelated broken shortcut cannot hide a verified match. An
	// unreadable slot could be this game's only copy, so never guess Add.
	return *installed || !memchr(result->unknown, true, sizeof(result->unknown));
}
