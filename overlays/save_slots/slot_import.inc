/* Synchronous, under the verified owner's lease. No pointers survive the
 * overlay. All questions precede Create, including the last source check. */
#include "../../app/save_convert/import_metadata_gb.h"
#include "../../app/save_convert/import_metadata_nes.h"
#include "../../app/save_convert/import_refusals.h"
#include "../../app/save_convert/ps1_card_owner.h"
#include "../../systems/nes/nes_header.h"

static const char *import_reason(bb_sc_status status, size_t size)
{
	switch (bb_sc_import_refusal(status, size)) {
	case BB_SC_REFUSAL_NONE: return NULL;
	case BB_SC_REFUSAL_WRONG_SIZE: return "This save is the wrong size for this game.";
	case BB_SC_REFUSAL_WRONG_CHIP: return "This game uses a different kind of save.";
	case BB_SC_REFUSAL_DAMAGED: return "This save looks damaged.";
	case BB_SC_REFUSAL_CARD_OWNER: return "BreadBox couldn't find a save for this game on the card.";
	case BB_SC_REFUSAL_NO_BATTERY: return "This game doesn't support in-game saves.";
	case BB_SC_REFUSAL_TOO_LARGE: return "This file is too large.";
	default: return "This file isn't a supported in-game save.";
	}
}

#include "../../app/services/bb_gen_internal.h"
#include "ui_words.h"
#include "import_browser.inc"
#include "import_details.h"

static bool import_read(const bb_save_slots_imports *io, const char *path, void *data, size_t n, bool exact)
{
	bbfs_file *file;
	if (io->open_read(path, &file) != BBFS_OK) return false;
	size_t got;
	unsigned char tail;
	bool ok = io->read(file, data, n, &got) == BBFS_OK && got == n;
	if (ok && exact) ok = io->read(file, &tail, 1, &got) == BBFS_OK && !got;
	return io->close(file) == BBFS_OK && ok;
}

static bool side_absent(const bb_save_slots_imports *io, const char *path, const char *suffix)
{
	char name[BBG_PATH];
	bool dir;
	uint64_t size;
	int n = io->format(name, sizeof name, "%s%s", path, suffix);
	return n > 0 && n < BBG_PATH && io->stat(name, &dir, &size) == BBFS_ABSENT;
}

/* The settled owner's old key comes from the move descriptor. Never search by
 * title or code. Its flat owner must still match game.id in full. */
static bool old_owner(const transaction *tx, const char *path)
{
	const bb_save_slots_imports *io = tx->io;
	const bbg_game *owner = tx->req->owner;
	unsigned char record[BBP_OWNER_ID_BYTES + sizeof(uint32_t)];
	char name[BBG_PATH];
	const char *ext = strrchr(path, '.');
	if (!ext || strcmp(ext, BBP_BATTERY_EXT) || owner->strong_len != sizeof record ||
	    !side_absent(io, path, ".tmp")) return false;
	int n = io->format(name, sizeof name, "%.*s.owner", (int)(ext - path), path);
	return n > 0 && n < BBG_PATH && import_read(io, name, record, sizeof record, true) &&
		!memcmp(record, owner->strong, sizeof record);
}

/* Verify the primary itself with the same owner and seal checks as a restore.
 * A fallback can open Save Slots, but cannot prove which battery was moved. */
static bool changed_since_move(const transaction *tx, const char *path, const void *source)
{
	const bb_save_slots_imports *io = tx->io;
	const bbg_game *owner = tx->req->owner;
	char file[BBG_PATH], *raw = NULL;
	bool dir;
	uint64_t size;
	size_t len, checked;
	void *copy;
	if (!owner->carry_receipt || !join(tx, file, owner->game_dir, BBG_RECEIPT) ||
	    io->stat(file, &dir, &size) != BBFS_OK || dir || !size || size > BBG_RECEIPT_MAX ||
	    io->slurp(&tx->root, BBG_RECEIPT, size, &raw, &len) != BBFS_OK) return false;
	bool ok = len == size && owner->carry_receipt(owner, raw, len, &copy, &checked);
	io->free(raw);
	if (!ok) return false;

	/* note_file_tag writes F size stamp crc fnv path<TAB>destination. Only a
	 * unique copied primary qualifies. Skip the SD timestamp entirely. */
	uint32_t crc;
	uint64_t fnv;
	io->hash_mem(source, BB_SC_GBA_BYTES, &crc, &fnv);
	char prefix[24], digest[32];
	int n = io->format(prefix, sizeof prefix, "F %u ", (unsigned)BB_SC_GBA_BYTES);
	int d = io->format(digest, sizeof digest, "%08x %016llx ", (unsigned)crc, (unsigned long long)fnv);
	bool changed = false;
	size_t key = strlen(path);
	char *end = (char *)copy + checked, *next;
	for (char *p = copy; p < end && *p; p = next + 1) {
		next = memchr(p, '\n', end - p);
		if (!next) { changed = false; break; }
		*next = 0;
		const char *tab = strchr(p, '\t');
		if (!tab || (size_t)(tab - p) <= key) continue;
		const char *name = tab - key;
		if (name[-1] != ' ' || memcmp(name, path, key)) continue;
		if (changed) { changed = false; break; }
		if (n <= 0 || d != 26 || name - p <= n + d + 1 || memcmp(p, prefix, n)) break;
		const char *stamp = p + n, *hash = name - d;
		const char *hex = "0123456789abcdef";
		if (stamp + strspn(stamp, "0123456789") != hash - 1 || hash[-1] != ' ' ||
		    strspn(hash, hex) != 8 || hash[8] != ' ' || strspn(hash + 9, hex) != 16) break;
		changed = memcmp(hash, digest, d) != 0;
		if (!changed) break;
	}
	io->free(copy);
	return changed;
}

/* Read only for Import. A missing slot battery is normal (no in-game save
 * yet). Unreadable bytes or an interrupted write cannot prove a difference. */
static void *old_battery(const transaction *tx, const bb_slot_manifest *m, char path[BBG_PATH], bool *cancel)
{
	const bb_save_slots_imports *io = tx->io;
	bbp_game flat = *tx->req->game;
	if (strcmp(flat.system, "gba")) return NULL;
	flat.progress_dir = NULL;
	bbp_playthrough ref = {&flat, BBP_FIRST_PLAYTHROUGH, 0};
	int n = io->path(path, BBG_PATH, BBP_BATTERY, &ref, 0, NULL);
	bool dir;
	uint64_t size;
	if (n <= 0 || n >= BBG_PATH || io->stat(path, &dir, &size) != BBFS_OK || dir ||
	    size != BB_SC_GBA_BYTES || !old_owner(tx, path)) return NULL;
	void *source = io->alloc(BB_SC_GBA_BYTES), *slot = NULL;
	bool offer = false;
	if (!source || !import_read(io, path, source, BB_SC_GBA_BYTES, true) ||
	    !changed_since_move(tx, path, source)) goto done;
	for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++) {
		if (!m->slot[i].generation) continue;
		if (io->reading && !io->reading(i, BBP_PLAYTHROUGH_COUNT)) {
			*cancel = true;
			goto done;
		}
		char file[BBG_PATH];
		if (!slot_path(tx, BBP_BATTERY, i + 1, m->slot[i].generation, file) ||
		    !side_absent(io, file, ".tmp")) goto done;
		bbfs_rc rc = io->stat(file, &dir, &size);
		if (rc == BBFS_ABSENT && side_absent(io, file, ".bak")) continue;
		if (rc != BBFS_OK || dir || size != BB_SC_GBA_BYTES) goto done;
		if (!slot) slot = io->alloc(BB_SC_GBA_BYTES);
		if (!slot || !import_read(io, file, slot, BB_SC_GBA_BYTES, true) ||
		    !memcmp(source, slot, BB_SC_GBA_BYTES)) goto done;
	}
	offer = true;
done:
	io->free(slot);
	if (offer) return source;
	io->free(source);
	return NULL;
}

static const char *import_options(const transaction *tx, bb_sc_options *options, char serial[10])
{
	const bb_save_slots_imports *io = tx->io;
	const char *system = tx->req->game->system, *rom = tx->req->picker->rom;
	if (!strcmp(system, "ps1")) {
		char name[512];
		const bbg_game *owner = tx->req->owner;
		if (!io->identity || !io->identity(rom, NULL, name, sizeof name, serial) || !serial[0] ||
		    owner->strong_len != 4 + strlen(name) || memcmp(owner->strong, "ps1:", 4) ||
		    memcmp(owner->strong + 4, name, owner->strong_len - 4))
			return "BreadBox couldn't check this game's disc number.";
		*options = (bb_sc_options){.target = BB_SC_PS1};
		return NULL;
	}
	uint8_t header[0x150];
	uint64_t size;
	bool nes = !strcmp(system, "nes"), dir;
	if (!nes && strcmp(system, "gb")) return "This game can't import saves yet.";
	const char *ext = strrchr(rom, '.');
	if (nes && ext && !strcasecmp(ext, ".zip")) {
		if (!io->cart_header || !io->cart_header(rom, header))
			return "BreadBox couldn't read the game inside this ZIP file.";
		return import_reason(bb_sc_nes_import_options(header, 16, options), 0);
	}
	if (io->stat(rom, &dir, &size) != BBFS_OK || dir ||
	    !import_read(io, rom, header, nes ? 16 : sizeof header, false))
		return "BreadBox couldn't read the game file.";
	if (nes) {
		bb_nes_header cart;
		if (!bb_nes_header_read(header, 16, size, &cart) || !bb_nes_layout_supported(&cart))
			return "BreadBox couldn't check the game file.";
		return import_reason(bb_sc_nes_import_options(header, 16, options), 0);
	} else {
		uint8_t check = 0;
		for (unsigned i = 0x134; i <= 0x14c; i++) check -= header[i] + 1;
		if (check != header[0x14d]) return "BreadBox couldn't check the game file.";
		bb_sc_gb_metadata meta;
		bb_sc_status status = bb_sc_gb_import_metadata(header[0x147], header[0x149], &meta);
		if (status == BB_SC_UNSUPPORTED) return "This game can't import saves yet.";
		if (status == BB_SC_HEADER) return "BreadBox couldn't check the game file.";
		if (status != BB_SC_OK) return import_reason(status, 0);
		if (!meta.options.ram_bytes) return "This cartridge has no save memory.";
		*options = meta.options;
		options->discard_footer_clock = true;
	}
	return NULL;
}

#include "import_gba.inc"

static const char *import_convert(const transaction *tx, import_data *in, void *out)
{
	if (!strcmp(tx->req->game->system, "gba")) return import_gba(tx, in, out);
	bb_sc_options options;
	char serial[10] = {0};
	const char *why = import_options(tx, &options, serial);
	if (why) return why;
	bb_sc_result r = bb_save_convert_detect(&options, in->source, in->source_size);
	if (r.status != BB_SC_OK) return import_reason(r.status, in->source_size);
	unsigned char clock[BB_SC_GB_RTC_BYTES];
	r = bb_save_convert(&options, in->source, in->source_size, r.format, out, BB_SC_GBA_BYTES, clock, sizeof clock);
	if (r.status != BB_SC_OK) return "BreadBox couldn't read this save.";
	if (options.target == BB_SC_PS1) {
		const char *disc = serial;
		why = import_reason(bb_sc_ps1_card_owner(out, r.battery_bytes, &disc, 1), 0);
		if (why) return why;
	}
	in->battery = out;
	in->battery_size = r.battery_bytes;
	return NULL;
}

/* Reopen only the chosen file. Even a source replaced after stat cannot
 * make this read unbounded or change the original supplied to Create. */
static bool import_unchanged(const bb_save_slots_imports *io, const char *path, const import_data *in)
{
	bbfs_file *file;
	if (io->open_read(path, &file) != BBFS_OK) return false;
	unsigned char buf[2048];
	size_t got, pos = 0;
	while (pos < in->source_size) {
		size_t n = in->source_size - pos;
		if (n > sizeof buf) n = sizeof buf;
		if (io->read(file, buf, n, &got) != BBFS_OK || got != n ||
		    memcmp(buf, (const unsigned char *)in->source + pos, n)) break;
		pos += n;
	}
	bool ok = pos == in->source_size && io->read(file, buf, 1, &got) == BBFS_OK && !got;
	return io->close(file) == BBFS_OK && ok;
}

/* The shared question has six 64-byte message rows. Keep the final
 * separator even when either name wraps. Use the same label on both cards. */
static void import_label(const bb_save_slots_imports *io, char *out, size_t cap,
	const char *label, const char *value)
{
	size_t n = strlen(value);
	for (;;) {
		int len = io->format(out, cap, "%s: %.*s%s", label, (int)n, value, value[n] ? "..." : "");
		if (!n || (len > 0 && (size_t)len < cap && (!io->wrap || io->wrap(out, NULL, 64, 0, 2) <= 1))) return;
		do { n--; } while (n && ((unsigned char)value[n] & 0xc0) == 0x80);
	}
}

static void import_summary(const bb_save_slots_imports *io, char out[64], const char *path, unsigned size, unsigned number)
{
	char date[24];
	if (!io->date || !io->date(path, date)) strcpy(date, UI_IMPORT_NO_DATE);
	import_details(io->format, out, size, date, number);
}

typedef struct {
	const bb_save_slots_imports *io;
	const char *path, *file, *details;
	size_t prefix;
	bool match;
} import_duplicate;

/* Only a shortened or substituted name can collide. Check all windows,
 * reading metadata only for another name that renders identically. */
static bool import_same_label(const char *leaf, bool dir, void *arg)
{
	import_duplicate *d = arg;
	char path[BBG_PATH], file[104], details[64];
	if (dir || !import_leaf(leaf) || !strcmp(leaf, d->path + d->prefix) ||
	    d->prefix + strlen(leaf) >= sizeof path) return true;
	import_label(d->io, file, sizeof file, "File", leaf);
	if (strcmp(file, d->file)) return true;
	memcpy(path, d->path, d->prefix);
	strcpy(path + d->prefix, leaf);
	uint64_t size;
	if (d->io->stat(path, &dir, &size) == BBFS_OK && !dir) {
		if (size > BB_SC_MAX_INPUT_BYTES) return true;
		import_summary(d->io, details, path, size, 0);
		if (strcmp(details, d->details)) return true;
	}
	d->match = true;
	return true;
}

static const char *import_confirm(const transaction *tx, const bb_slot_manifest *m,
	const char *name, const char *path, unsigned number, const import_data *in, bool old, bbg_result *answer)
{
	const bb_slot_picker *ui = tx->req->picker;
	char labels[3][32], message[320], title[48];
	const char *rows[3];
	for (unsigned i = 0; i < 3; i++) {
		tx->io->format(labels[i], sizeof labels[i], "Slot %u\t%s", i+1,
			m->slot[i].generation ? "In use" : "Empty");
		rows[i] = labels[i];
	}
	char file[104], game[104];
	import_label(tx->io, file, sizeof file, "File", name);
	tx->io->format(message, sizeof message, "%s\n\n", file);
	int pick = ui->pick("Choose a save slot", message, rows, 3, 0);
	if (pick < 0 || pick >= 3) return NULL;
	if (m->slot[pick].generation) {
		const char *back[] = {"Back"};
		ui->pick("Slot in use", "This slot already has progress. Choose an empty slot.\n\n", back, 1, 0);
		return NULL;
	}
	char battery[BBG_PATH];
	if (strcmp(tx->req->game->system, "ps1") && !slot_path(tx, BBP_BATTERY, pick + 1, 1, battery))
		return "BreadBox couldn't find this game's save file name.";
	tx->req->shared_cards = 0;
	if (!strcmp(tx->req->game->system, "ps1")) {
		unsigned mask;
		bool switch_mode;
		if (!tx->io->import_ports || !tx->io->import_ports(tx->req->game->progress_dir, &mask, &switch_mode) || mask > 3)
			return "BreadBox couldn't read Memory card 1 and Memory card 2 in Options.";
		if (pick) tx->req->shared_cards = mask;
		tx->req->target = pick + 1;
		uint32_t snapshot = 0;
		bbg_result mode = shared_snapshot(tx, m, &snapshot);
		if (mode == BBG_HOLD)
			return mask == 2 ? "Check Memory card 2 in Options. This game can't use a new shared card." :
				"Check Memory card 1 and Memory card 2 in Options. This game can't use a new shared card.";
		if (mode != BBG_OK) return "BreadBox couldn't check this game's memory cards.";
		if (switch_mode) {
			const char *choices[] = {"Continue", "Back"};
			if (ui->pick("Memory card 1", "To play this save, set Memory card 1 to Libretro (Default) in Options.\n\n",
			             choices, 2, 1) != 0) return NULL;
		}
	}
	tx->req->target = pick + 1;
	tx->req->revision = m->revision;
	tx->io->format(title, sizeof title, "Import into Slot %d?", pick + 1);
	import_label(tx->io, game, sizeof game, "Game", ui->title);
	char details[64], parent[BBG_PATH], location[64];
	import_summary(tx->io, details, path, in->source_size, 0);
	const char *slash = strrchr(path, '/');
	size_t length = slash - path;
	memcpy(parent, path, length);
	parent[length] = 0;
	if (import_non_ascii(file)) import_summary(tx->io, details, path, in->source_size, number);
	else if (strchr(file, '?') || !strcmp(file + strlen(file) - 3, "...")) {
		import_duplicate d = {tx->io, path, file, details, length + 1, false};
		const char *folder = length == sizeof IMPORT_ROOT - 2 ? IMPORT_ROOT : parent;
		if (tx->io->list(folder, import_same_label, &d) != BBFS_OK || d.match)
			import_summary(tx->io, details, path, in->source_size, number);
	}
	const char *relative = length == sizeof IMPORT_ROOT - 2 ? "SD card" : parent + sizeof IMPORT_ROOT - 1;
	const char *plain = relative;
	import_label(tx->io, location, sizeof location, UI_IMPORT_FOLDER, plain);
	if (import_non_ascii(plain) || strcmp(location + sizeof UI_IMPORT_FOLDER + 1, plain)) {
		/* Distinguish paths shortened or reduced to placeholders. */
		uint32_t crc;
		uint64_t ignored;
		tx->io->hash_mem(parent, length, &crc, &ignored);
		char label[32];
		tx->io->format(label, sizeof label, UI_IMPORT_FOLDER " %08X", (unsigned)crc);
		plain = strrchr(parent, '/') + 1;
		import_label(tx->io, location, sizeof location, label, plain);
	}
	int n = tx->io->format(message, sizeof message, "%s\n%s\n%s\n%s\n%s\n\n",
		!strcmp(tx->req->game->system, "ps1") ? "Copy the whole card?" : "Same game and version?",
		file, details, old ? IMPORT_OLD : location, game);
	if (n < 0 || n >= (int)sizeof message) return "Shorten the file name and try again.";
	const char *answers[] = {"Import", "Back"};
	if (ui->pick(title, message, answers, 2, 1) != 0) return NULL;
	if ((old && (!old_owner(tx, path) || !changed_since_move(tx, path, in->source))) ||
	    !import_unchanged(tx->io, path, in))
		return "The file changed or couldn't be read. Try again.";
	bb_slot_manifest current;
	*answer = bb_slot_load(tx->req->owner, &current);
	if (*answer == BBG_OK) *answer = start(tx, &current, in);
	tx->req->confirmed = *answer == BBG_OK;
	return NULL;
}

static bbg_result import_pick(const transaction *tx, const bb_slot_manifest *manifest)
{
	const bb_slot_picker *ui = tx->req->picker;
	const bb_save_slots_imports *io = tx->io;
	if (!ui || !ui->pick || !ui->alert || !ui->rom || !ui->title || !io->alloc ||
	    !io->open_read || !io->read || !io->close) return BBG_FAILED;
	import_list *list = io->alloc(sizeof *list);
	void *source = NULL, *out = NULL;
	bbg_result answer = BBG_OK;
	const char *why = NULL;
	tx->req->target = 0;
	tx->req->confirmed = false;
	if (!list) return BBG_FAILED;
	char path[BBG_PATH], name[BBG_PATH];
	unsigned number = 0;
	bool cancel = false;
	source = old_battery(tx, manifest, list->old, &cancel);
	if (!source) list->old[0] = 0;
	bool found = !cancel && import_find(tx, list, path, name, &number);
	bool old = found && list->picked_old;
	io->free(list);
	if (old) {
		/* Already native. Keep the exact bytes, including EEPROM order and padding. */
		import_data in = {source, source, BB_SC_GBA_BYTES, BB_SC_GBA_BYTES};
		why = import_confirm(tx, manifest, name, path, number, &in, true, &answer);
	} else if (found) {
		io->free(source);
		source = NULL;
		uint64_t size;
		bool dir;
		if (io->stat(path, &dir, &size) != BBFS_OK || dir) why = "BreadBox couldn't find that file.";
		else if (!size || size > BB_SC_MAX_INPUT_BYTES) why = "This file is empty or too large.";
		else if (!(source = io->alloc(size)) || !(out = io->alloc(BB_SC_GBA_BYTES)))
			why = "There isn't enough memory to import this save.";
		else if (!import_read(io, path, source, size, true)) why = "BreadBox couldn't read that file.";
		else {
			import_data in = {.source = source, .source_size = size};
			why = import_convert(tx, &in, out);
			if (!why && in.battery) why = import_confirm(tx, manifest, name, path, number, &in, false, &answer);
		}
	}
	io->free(out);
	io->free(source);
	if (why) ui->alert("Can't import save", why, false);
	return answer;
}
