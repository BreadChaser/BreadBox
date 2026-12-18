#include <string.h>

#include "bb_forwarder_app.h"

#include "forwarder_context.h"
#include "app_paths.h"

#define IO (bb_forwarder_io)

#define LEDGER BBP_FORWARDER_LEDGER_FILE

typedef struct {
	uint32_t install;
} forwarder_sd;

static bool checked_record(const void *data, size_t bytes)
{
	const uint8_t *p = data;
	uint8_t hash[32];
	return bytes >= 36 && !memcmp(p, "BF\1\0", 4) &&
	       bb_forwarder_digest(p + 36, bytes - 36, hash) && !memcmp(p + 4, hash, 32);
}

// A damaged primary with a good backup reads the backup: the ledger is a
// cache that the console's titles correct, never the only record.
static bool read_ledger(void *ctx, bb_forwarder_ledger *ledger)
{
	(void)ctx;
	memset(ledger, 0, sizeof(*ledger));
	unsigned copies;
	if (IO->candidates(LEDGER, &copies) == SAFE_NAME_UNREADABLE)
		return false;
	if (!(copies & ((1u << SAFE_CURRENT) | (1u << SAFE_BACKUP))))
		return true;
	const safe_format_t format = {.size = 36 + sizeof(*ledger), .deep = checked_record};
	safe_info_t info;
	uint8_t *copy = IO->load(LEDGER, &format, 1u << SAFE_TEMP, &info);
	bool ok = copy && !info.weak;
	if (ok)
		memcpy(ledger, copy + 36, sizeof(*ledger));
	IO->release(copy);
	return ok;
}

static bool save_ledger(void *ctx, const bb_forwarder_ledger *ledger)
{
	(void)ctx;
	const size_t size = sizeof(*ledger);
	uint8_t *copy = IO->alloc(36 + size);
	if (!copy)
		return false;
	memcpy(copy, "BF\1\0", 4);
	memcpy(copy + 36, ledger, size);
	const safe_format_t format = {.size = 36 + size, .deep = checked_record};
	bool ok = bb_forwarder_digest(copy + 36, size, copy + 4) &&
		  IO->write(LEDGER, &format, copy, true) && IO->verify(LEDGER, copy, 36 + size);
	IO->dealloc(copy);
	return ok;
}

// The 300-title limit applies to the visible SD application list. Keep this
// mapping in one place for the White HOME Menu census.
static bool visible_title(bool sd, uint64_t id)
{
	const uint64_t category = id >> 32;
	// DSiWare uses a separate HOME Menu limit.
	return category == 0x00040000 ||
	       (sd && category == 0x00040002);
}

static bool list_titles(bool sd, uint64_t **ids, uint32_t *count)
{
	uint32_t cap = 0, actual = 0;
	*ids = NULL;
	*count = 0;
	if (!IO->title_count(sd, &cap) || cap > 16384)
		return false;
	if (!cap)
		return true;
	uint64_t *list = bb_forwarder_io->alloc(cap * sizeof(*list));
	if (!list)
		return false;
	if (!IO->title_list(sd, cap, list, &actual) || actual != cap) {
		bb_forwarder_io->dealloc(list);
		return false;
	}
	*ids = list;
	*count = actual;
	return true;
}

static bool list_slots(bool *occupied, unsigned *visible, bool *nand, const bool *cancel)
{
	memset(occupied, 0, BB_FORWARDER_TITLE_SLOTS * sizeof(*occupied));
	*visible = 0;
	const bool sd[] = { true, false };
	for (unsigned m = 0; m < 2; ++m) {
		uint64_t *ids;
		uint32_t count;
		if ((cancel && __atomic_load_n(cancel, __ATOMIC_ACQUIRE)) || !list_titles(sd[m], &ids, &count))
			return false;
		for (uint32_t i = 0; i < count; ++i) {
			*visible += visible_title(sd[m], ids[i]);
			uint64_t offset = ids[i] - BB_FORWARDER_TITLE_FIRST;
			if (!(offset & 0xff) && (offset >> 8) < BB_FORWARDER_TITLE_SLOTS) {
				occupied[offset >> 8] = true;
				if (nand && !sd[m]) nand[offset >> 8] = true;
			}
		}
		bb_forwarder_io->dealloc(ids);
	}
	return true;
}

static bool inventory(void *ctx, bool *occupied, unsigned *visible)
{
	(void)ctx;
	return list_slots(occupied, visible, NULL, NULL);
}

static int medium_has_title(bool sd, uint64_t title)
{
	uint64_t *ids;
	uint32_t count;
	if (!list_titles(sd, &ids, &count))
		return -1;
	int found = 0;
	for (uint32_t i = 0; i < count; ++i)
		found |= ids[i] == title;
	bb_forwarder_io->dealloc(ids);
	return found;
}

// The argument a shortcut sends sits after the one slot marker in its .code.
static bool code_identity(const uint8_t *code, size_t size, uint8_t identity[32])
{
	const size_t need = BB_FORWARDER_SLOT_MARKER_SIZE + BB_FORWARDER_ARG_SIZE;
	for (size_t i = 0; size >= need && i <= size - need; ++i) {
		const uint8_t *arg = code + i + BB_FORWARDER_SLOT_MARKER_SIZE;
		if (!memcmp(code + i, BB_FORWARDER_SLOT_MARKER, BB_FORWARDER_SLOT_MARKER_SIZE) &&
		    bb_forwarder_arg_valid(arg, BB_FORWARDER_ARG_SIZE)) {
			memcpy(identity, arg + BB_FORWARDER_ID_OFFSET, 32);
			return true;
		}
	}
	return false;
}

static bb_forwarder_presence read_code(uint64_t id, uint8_t hash[32], uint8_t identity[32])
{
	uint32_t file;
	if (!IO->code_open(id, &file))
		return BB_FW_TITLE_UNKNOWN;

	uint64_t size = 0;
	uint8_t *data = NULL;
	if (IO->code_size(file, &size) >= 0 && size && size <= BB_FORWARDER_CIA_MAX)
		data = bb_forwarder_io->alloc((size_t)size);
	uint32_t count = 0;
	bool ok = data && IO->code_read(file, &count, 0, data, (uint32_t)size) >= 0 &&
		  count == size && bb_forwarder_digest(data, count, hash);
	ok = IO->code_close(file) >= 0 && ok;
	bb_forwarder_presence state = !ok ? BB_FW_TITLE_UNKNOWN :
		code_identity(data, count, identity) ? BB_FW_TITLE_READ : BB_FW_TITLE_FOREIGN;
	bb_forwarder_io->dealloc(data);
	return state;
}

// READ or MIXED only for an SD title with our product code whose .code holds a
// valid argument. MIXED (several contents listed) reports the first content.
static bb_forwarder_presence inspect_sd(uint64_t id, bb_forwarder_content *out,
				       uint16_t *version, uint8_t identity[32])
{
	char product[16] = {0};
	if (!IO->product(id, product))
		return BB_FW_TITLE_UNKNOWN;
	if (memcmp(product, "CTR-P-BBFW", 11))
		return BB_FW_TITLE_FOREIGN;
	uint32_t content_id;
	unsigned index;
	bb_forwarder_presence listed = IO->content(id, &content_id, &index);
	if (listed != BB_FW_TITLE_READ && listed != BB_FW_TITLE_MIXED)
		return listed;
	uint8_t own[32];
	bb_forwarder_presence code = read_code(id, out->code_hash, identity ? identity : own);
	if (code != BB_FW_TITLE_READ)
		return code;
	if (index)
		return BB_FW_TITLE_FOREIGN;
	if (version && !IO->version(id, version))
		return BB_FW_TITLE_UNKNOWN;
	for (unsigned i = 0; i < 4; ++i)
		out->content_id[i] = (uint8_t)(content_id >> (24 - 8 * i));
	return listed;
}

static bb_forwarder_presence inspect(void *ctx, uint64_t id, bb_forwarder_content *out,
				     uint16_t *version, uint8_t identity[32])
{
	(void)ctx;
	int nand = medium_has_title(false, id);
	int sd = medium_has_title(true, id);
	if (nand < 0 || sd < 0)
		return BB_FW_TITLE_UNKNOWN;
	if (nand)
		return BB_FW_TITLE_FOREIGN;
	if (!sd)
		return BB_FW_TITLE_MISSING;
	return inspect_sd(id, out, version, identity);
}

// A shortcut start asks about its sender alone: no title list, so neither a
// list failure nor another install racing the count refuses a good shortcut.
// The sender is the running stub, an SD application title.
static bb_forwarder_presence inspect_sender(void *ctx, uint64_t id, bb_forwarder_content *out,
					    uint16_t *version, uint8_t identity[32])
{
	(void)ctx;
	return inspect_sd(id, out, version, identity);
}

static bool begin(void *arg)
{
	forwarder_sd *sd = arg;
	return !IO->closing() && IO->begin(&sd->install);
}

static bool write_chunk(void *arg, size_t offset, const uint8_t *data, size_t size, size_t *out)
{
	forwarder_sd *sd = arg;
	uint32_t written = 0;
	bool ok = !IO->closing() && IO->write_chunk(sd->install, &written, offset, data, size, 0) >= 0;
	*out = written;
	return ok;
}

static void cancel(void *arg)
{
	forwarder_sd *sd = arg;
	uint32_t handle = sd->install;
	sd->install = 0;
	if (!handle)
		return;
	IO->cancel(handle);
}

static bool finish(void *arg)
{
	forwarder_sd *sd = arg;
	if (IO->closing()) {
		cancel(sd);
		return false;
	}
	// AM moves the handle before processing the request, even if finish fails.
	uint32_t handle = sd->install;
	sd->install = 0;
	return IO->finish(handle) >= 0;
}

static bool install_canceled(void *arg)
{
	(void)arg;
	if (IO->closing() || !IO->menu)
		return IO->closing();
	return IO->menu->cancel_card ? IO->menu->cancel_card() :
	       IO->menu->cancel_search && IO->menu->cancel_search();
}

static void install_cancelable(void *arg, bool on)
{
	(void)arg;
	if (IO->menu && IO->menu->cancelable)
		IO->menu->cancelable(on);
}

// AM needs the new content beside the old one on an update, plus its tickets
// and metadata: twice the package and a megabyte. An unanswered query lets AM decide.
static bool room(void *ctx, size_t cia_bytes)
{
	(void)ctx;
	uint64_t free_bytes;
	return !IO->sd_free(&free_bytes) || free_bytes >= 2 * (uint64_t)cia_bytes + (1u << 20);
}

static const bb_forwarder_ops sd_ops = {
	.read_ledger = read_ledger, .save_ledger = save_ledger,
	.inventory = inventory, .inspect = inspect, .begin = begin,
	.write = write_chunk, .finish = finish, .cancel = cancel, .canceled = install_canceled,
	.cancelable = install_cancelable, .room = room,
};

bb_forwarder_result bb_forwarder_install_sd(uint8_t *cia, size_t size, const bb_forwarder_spec *spec)
{
	bb_forwarder_failed_at = BB_FW_AT_SERVICE;
	if (IO->homebrew() || !IO->writer_begin())
		return BB_FW_UNAVAILABLE;
	if (IO->service_open() < 0) {
		IO->writer_end();
		return BB_FW_UNAVAILABLE;
	}
	forwarder_sd context = {0};
	bb_forwarder_ops ops = sd_ops;
	ops.ctx = &context;
	bb_forwarder_result result = bb_forwarder_install(&ops, cia, size, spec);
	IO->service_close();
	IO->writer_end();
	return result;
}

// Opening needs only one snapshot of both media. Reconcile inspects occupied
// slots only. NAND wins a conflict. Install keeps its independent live probes.
typedef struct {
	const bool *cancel;
	bool nand[BB_FORWARDER_TITLE_SLOTS];
} open_scan;

static bool open_inventory(void *ctx, bool *occupied, unsigned *visible)
{
	open_scan *scan = ctx;
	return list_slots(occupied, visible, scan->nand, scan->cancel);
}

static bb_forwarder_presence open_inspect(void *ctx, uint64_t id, bb_forwarder_content *out,
					  uint16_t *version, uint8_t identity[32])
{
	open_scan *scan = ctx;
	unsigned slot = (unsigned)((id - BB_FORWARDER_TITLE_FIRST) >> 8);
	if (scan->nand[slot])
		return BB_FW_TITLE_FOREIGN;
	return inspect_sd(id, out, version, identity);
}

// Add to Home Menu opens: bring the ledger in line with the console.
bool bb_forwarder_refresh_sd(bb_forwarder_inventory *result, const bool *cancel)
{
	if (IO->homebrew() || !IO->writer_begin())
		return false;
	bool ok = false;
	if (IO->service_open() >= 0) {
		open_scan scan = {.cancel = cancel};
		bb_forwarder_ops ops = sd_ops;
		ops.ctx = &scan;
		ops.inventory = open_inventory;
		ops.inspect = open_inspect;
		ok = bb_forwarder_refresh(&ops, result, cancel);
		IO->service_close();
	}
	IO->writer_end();
	return ok;
}

bool bb_forwarder_installed_owner(uint64_t sender, const uint8_t identity[32])
{
	if (IO->homebrew() || !IO->writer_begin())
		return false;
	bool owned = false;
	if (IO->service_open() >= 0) {
		bb_forwarder_ops ops = sd_ops;
		ops.inspect = inspect_sender;
		owned = bb_forwarder_owned(&ops, sender, identity);
		IO->service_close();
	}
	IO->writer_end();
	return owned;
}
