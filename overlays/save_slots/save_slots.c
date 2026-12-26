/* Verified save-slot publication. The journal is the commit point. The live
 * slot and its initial backup are installed with fenced no-clobber renames. */
#define BB_NEW_GAME_FOLDERS 1
#include "save_slots_overlay.h"
#include "bb_slot_store.h"
#include <string.h>
#include <strings.h>

const bb_save_slots_imports *bb_save_slots_io;

#define STAGE ".bb-slot-build"
#define JOURNAL BBP_SLOT_JOURNAL
#define CARDS "Cards"
#define HIGH_WATER ".bb-slot-generation"
#define DATA "Progress"
#define INITIAL "Initial"
#define ARCHIVED_RECORD "Removed.id"
#define ARCHIVED_RING "History"
enum { JOURNAL_MAGIC = 0x31534c42, COPY_FILES = 256, EXPORT_LIMIT = 48, COPY_RESERVE = 1024 * 1024 };

typedef struct {
	uint32_t magic, revision, target, action, card_mask, export_id, export_count;
	bb_slot_record record;
	uint64_t card_fnv[2];
	uint32_t card_crc[2];
	uint32_t checksum, reserved;
} install_note;
_Static_assert(offsetof(install_note, reserved) + sizeof(uint32_t) == sizeof(install_note), "explicit disk padding");

typedef struct {
	const bb_save_slots_imports *io;
	bb_slot_request *req;
	bbg_dir root;
	char stage[BBG_PATH], aside[BBG_PATH];
} transaction;

static bbg_result result(bbfs_rc rc)
{
	switch (rc) {
	case BBFS_OK: return BBG_OK;
	case BBFS_NOSPACE: return BBG_NO_SPACE;
	case BBFS_EXISTS:
	case BBFS_BAD: return BBG_HOLD;
	default: return BBG_UNKNOWN;
	}
}

static bool join(const transaction *tx, char out[BBG_PATH], const char *parent, const char *leaf)
{
	int n = tx->io->format(out, BBG_PATH, "%s/%s", parent, leaf);
	return n > 0 && n < BBG_PATH;
}

static uint32_t checksum(const install_note *note)
{
	const unsigned char *bytes = (const unsigned char *)note;
	uint32_t hash = 2166136261u;
	for (size_t i = 0; i < offsetof(install_note, checksum); i++) hash = (hash ^ bytes[i]) * 16777619u;
	return hash;
}

static bool slot_path(const transaction *tx, bbp_kind kind, unsigned number, uint32_t generation, char out[BBG_PATH])
{
	bbp_playthrough ref = {tx->req->game, number, generation};
	int n = tx->io->path(out, BBG_PATH, kind, &ref, 0, NULL);
	return n > 0 && n < BBG_PATH;
}

static bbg_result clear_stage(const transaction *tx);

static bbg_result read_record(const transaction *tx, const bbg_dir *dir, const char *leaf, install_note *note)
{
	bbg_result r = tx->io->recover_file(dir, leaf, tx->aside);
	if (r != BBG_OK) return r;
	char *raw;
	size_t len;
	bbfs_rc rc = tx->io->slurp(dir, leaf, sizeof *note, &raw, &len);
	if (rc != BBFS_OK) return result(rc);
	if (len == sizeof *note) memcpy(note, raw, len);
	tx->io->free(raw);
	if (len != sizeof *note || note->magic != JOURNAL_MAGIC || !note->record.generation ||
	    !note->target || note->target > BBP_PLAYTHROUGH_COUNT || note->revision == UINT32_MAX ||
	    (note->action != BB_SLOT_CREATE && note->action != BB_SLOT_IMPORT && note->action != BB_SLOT_REMOVE &&
	     note->action != BB_SLOT_RESTORE && note->action != BB_SLOT_DISCARD && note->action != BB_SLOT_EXPORT) ||
	    (note->action == BB_SLOT_EXPORT && (!note->export_id || !note->export_count || note->export_count > EXPORT_LIMIT)) ||
	    note->card_mask > 3 || (note->card_mask && note->action != BB_SLOT_CREATE && note->action != BB_SLOT_IMPORT) ||
	    note->checksum != checksum(note)) return BBG_HOLD;
	return BBG_OK;
}

static void owner_bytes(const transaction *tx, uint32_t id, unsigned char bytes[4 + BBG_STRONG_MAX])
{
	for (unsigned i = 0; i < 4; i++) bytes[i] = (unsigned char)(id >> (8 * i));
	memcpy(bytes + 4, tx->req->owner->strong, tx->req->owner->strong_len);
}

static bool owned_slot(const transaction *tx, const char *folder, uint32_t generation)
{
	char *actual;
	size_t len;
	unsigned char bytes[4 + BBG_STRONG_MAX];
	owner_bytes(tx, generation, bytes);
	bbg_dir dir = {.state = BBG_DIR_OURS, .is_dir = true};
	if (strlen(folder) >= sizeof dir.path_) return false;
	strcpy(dir.path_, folder);
	if (tx->io->slurp(&dir, BB_SLOT_OWNER, sizeof bytes, &actual, &len) != BBFS_OK) return false;
	bool good = len == 4 + tx->req->owner->strong_len && !memcmp(bytes, actual, len);
	tx->io->free(actual);
	return good;
}

static bbg_result install_folder(const transaction *tx, const char *from, const char *to, uint32_t generation)
{
	bbfs_rc src = tx->io->stat(from, NULL, NULL), dst = tx->io->stat(to, NULL, NULL);
	if (src == BBFS_ABSENT && dst == BBFS_OK)
		return owned_slot(tx, to, generation) ? BBG_OK : BBG_HOLD;
	if (src != BBFS_OK || dst != BBFS_ABSENT)
		return dst == BBFS_OK ? BBG_HOLD : BBG_UNKNOWN;
	if (!owned_slot(tx, from, generation)) return BBG_HOLD;
	bbfs_rc rc = tx->io->rename(from, to);
	if (rc != BBFS_OK) return result(rc);
	return tx->io->fence() ? BBG_OK : BBG_UNKNOWN;
}

static bbg_result end_operation(const transaction *tx)
{
	char journal[BBG_PATH];
	if (!join(tx, journal, tx->req->owner->game_dir, JOURNAL)) return BBG_FAILED;
	bbfs_rc rc = tx->io->unlink(journal);
	if (rc != BBFS_OK) return result(rc);
	if (!tx->io->fence()) return BBG_UNKNOWN;
	return clear_stage(tx);
}

static bool card_path(const transaction *tx, const char *dir, unsigned card, char out[BBG_PATH])
{
	int n = tx->io->format(out, BBG_PATH, "%s/" BBP_PS1_SLOT_CARD_FMT, dir, card);
	return n > 0 && n < BBG_PATH;
}

static bbg_result private_mask(const transaction *tx, unsigned *mask)
{
	*mask = 0;
	bbg_result r = tx->io->recover_file(&tx->root, BBP_PS1_PRIVATE_CARDS, tx->aside);
	if (r == BBG_ABSENT) return BBG_OK;
	if (r != BBG_OK) return r;
	char *raw;
	size_t len;
	bbfs_rc rc = tx->io->slurp(&tx->root, BBP_PS1_PRIVATE_CARDS, 1, &raw, &len);
	if (rc != BBFS_OK) return result(rc);
	if (len == 1 && (unsigned char)raw[0] > 0 && (unsigned char)raw[0] <= 3)
		*mask = (unsigned char)raw[0];
	tx->io->free(raw);
	return *mask ? BBG_OK : BBG_HOLD;
}

static bbg_result finish_private_mask(const transaction *tx, unsigned mask)
{
	unsigned existing;
	bbg_result r = private_mask(tx, &existing);
	if (r != BBG_OK || existing == mask) return r;
	if (existing) return BBG_HOLD;
	unsigned char mode = mask;
	return bb_slot_replace(&tx->root, BBP_PS1_PRIVATE_CARDS, &mode, sizeof mode, tx->aside);
}

static bbg_result finish_cards(const transaction *tx, const install_note *note)
{
	unsigned mask = note->card_mask;
	if (!mask) return BBG_OK;
	char cards[BBG_PATH], slot[BBG_PATH];
	if (!join(tx, cards, tx->stage, CARDS) ||
	    !slot_path(tx, BBP_STATE_BASE, BBP_FIRST_PLAYTHROUGH, BBP_INITIAL_GENERATION, slot))
		return BBG_FAILED;
	for (unsigned card = 1; card <= 2; card++) {
		if (!(mask & (1u << (card - 1)))) continue;
		char from[BBG_PATH], to[BBG_PATH];
		if (!card_path(tx, cards, card, from) || !card_path(tx, slot, card, to)) return BBG_FAILED;
		bbfs_rc src = tx->io->stat(from, NULL, NULL), dst = tx->io->stat(to, NULL, NULL);
		if (!note->card_crc[card - 1] && !note->card_fnv[card - 1]) {   /* a blank card: the game makes it at its first save */
			if (src != BBFS_ABSENT || dst != BBFS_ABSENT) return src == BBFS_ERR || dst == BBFS_ERR ? BBG_UNKNOWN : BBG_HOLD;
			continue;
		}
		bool installed = src == BBFS_ABSENT && dst == BBFS_OK;
		if (!installed && (src != BBFS_OK || dst != BBFS_ABSENT)) return BBG_HOLD;
		uint64_t size, fnv;
		uint32_t crc;
		bbfs_rc rc = tx->io->hash(installed ? to : from, &size, &crc, &fnv);
		if (rc != BBFS_OK) return result(rc);
		if (size != 128 * 1024 || crc != note->card_crc[card - 1] || fnv != note->card_fnv[card - 1])
			return BBG_HOLD;
		if (installed) continue;
		rc = tx->io->rename(from, to);
		if (rc != BBFS_OK) return result(rc);
		if (!tx->io->fence()) return BBG_UNKNOWN;
	}
	return finish_private_mask(tx, mask);
}

#include "import_files.inc"

/* The generation backup already holds the original. Move the failed
 * installation there first, then retire its live journal as the receipt.
 * Either rename can be interrupted. Never replace an existing name. */
static bbg_result quarantine(const transaction *tx, const install_note *note, const char *target,
	const char *backup, const char *failed, bool implicit)
{
	char journal[BBG_PATH], receipt[BBG_PATH];
	if (!join(tx, journal, tx->req->owner->game_dir, JOURNAL) ||
	    !join(tx, receipt, backup, "Failed import.id")) return BBG_FAILED;
	if (!owned_slot(tx, backup, note->record.generation)) return BBG_HOLD;
	bbg_result r = install_folder(tx, target, failed, note->record.generation);
	if (r != BBG_OK) return r;
	if (implicit) {
		r = bb_slot_select(tx->req->owner, 1, BBP_INITIAL_GENERATION, 0);
		if (r != BBG_OK) return r;
	}
	bbfs_rc rc = tx->io->rename(journal, receipt);
	if (rc != BBFS_OK) return result(rc);
	if (!tx->io->fence()) return BBG_UNKNOWN;
	r = clear_stage(tx);
	return r == BBG_OK && tx->req->action != BB_SLOT_RECOVER ? BBG_HOLD : r;
}

static bbg_result finish_install(const transaction *tx, const install_note *note)
{
	const bb_slot_record *record = &note->record;
	char data[BBG_PATH], initial[BBG_PATH], target[BBG_PATH], backup[BBG_PATH];
	if (!join(tx, data, tx->stage, DATA) || !join(tx, initial, tx->stage, INITIAL) ||
	    !slot_path(tx, BBP_STATE_BASE, note->target, record->generation, target) ||
	    !slot_path(tx, BBP_BACKUP_GROUP, note->target, record->generation, backup)) return BBG_FAILED;
	bb_slot_manifest manifest;
	bbg_result r = bb_slot_load(tx->req->owner, &manifest);
	if (r != BBG_OK) return r;
	uint32_t active = manifest.slot[note->target - 1].generation;
	bool installed = manifest.revision == note->revision + 1 && active == record->generation;
	bool aborted = note->action == BB_SLOT_IMPORT && !note->revision && manifest.revision == 1 &&
		manifest.active == 1 && manifest.last_generation == BBP_INITIAL_GENERATION &&
		manifest.slot[0].generation == BBP_INITIAL_GENERATION && !active;
	if (!installed && !aborted && (manifest.revision != note->revision || active ||
	    manifest.last_generation >= record->generation)) return BBG_HOLD;
	char failed[BBG_PATH];
	if (!installed && note->action == BB_SLOT_IMPORT) {
		if (!join(tx, failed, backup, "Failed import")) return BBG_FAILED;
		bbfs_rc rc = tx->io->stat(failed, NULL, NULL);
		if (rc == BBFS_OK || aborted)
			return quarantine(tx, note, target, backup, failed, !manifest.revision);
		if (rc != BBFS_ABSENT) return result(rc);
	}
	bool to_target = note->action == BB_SLOT_IMPORT && note->target == 1;
	r = to_target ? BBG_OK : finish_cards(tx, note);
	if (r == BBG_OK) r = install_folder(tx, initial, backup, record->generation);
	if (r == BBG_OK) r = install_folder(tx, data, target, record->generation);
	install_note payload;
	if (r == BBG_OK && !installed && note->action == BB_SLOT_IMPORT) {
		payload = *note;
		if (note->card_mask) restore_import_digests(&payload);
		record = &payload.record;
		r = import_files(tx, &payload, target, backup, NULL);
		if (r == BBG_CHANGED)
			return quarantine(tx, note, target, backup, failed, !manifest.revision);
	}
	/* Publish private card mode only after the imported Slot 1 verifies, so a quarantined
	 * import never flips the restored original Slot 1 off its shared card. */
	if (r == BBG_OK && to_target && note->card_mask) r = finish_private_mask(tx, note->card_mask);
	if (r == BBG_OK && !installed) r = bb_slot_publish(tx->req->owner, note->target, note->revision, 0, record,
		note->action == BB_SLOT_IMPORT);
	if (r != BBG_OK) return r;
	return end_operation(tx);
}

typedef struct {
	char name[BBG_PATH];
	bool dir, too_long;
} listed_member;

static bool take_member(const char *name, bool dir, void *context)
{
	listed_member *member = context;
	if (strlen(name) >= sizeof member->name) member->too_long = true;
	else strcpy(member->name, name);
	member->dir = dir;
	return false;
}

static bbfs_rc clear_dir(const transaction *tx, const char *dir, unsigned depth)
{
	if (depth > 2) return BBFS_BAD;
	for (;;) {
		listed_member member = {0};
		bbfs_rc rc = tx->io->list(dir, take_member, &member);
		if (rc == BBFS_ABSENT) return BBFS_OK;
		if (rc != BBFS_OK) return rc;
		if (member.too_long) return BBFS_BAD;
		if (!member.name[0]) return tx->io->rmdir(dir);
		char path[BBG_PATH];
		if (!join(tx, path, dir, member.name)) return BBFS_BAD;
		rc = member.dir ? clear_dir(tx, path, depth + 1) : tx->io->unlink(path);
		if (rc != BBFS_OK) return rc;
	}
}

static bbg_result clear_stage(const transaction *tx)
{
	return result(clear_dir(tx, tx->stage, 0));
}

/* Once journal publication starts, recovery owns the stage even on error. */
static bbg_result cancel_stage(const transaction *tx, bbg_result failure)
{
	bbg_result r = clear_stage(tx);
	return r == BBG_OK ? failure : r;
}

static bool archive_path(const transaction *tx, uint32_t generation, char out[BBG_PATH])
{
	static const char prefix[] = BB_PROGRESS_ROOT "/";
	const char *dir = tx->req->owner->game_dir;
	if (strncmp(dir, prefix, sizeof prefix - 1)) return false;
	const char *system = dir + sizeof prefix - 1;
	const char *game = strchr(system, '/');
	if (!game || game == system || !game[1] || strchr(game + 1, '/') ||
	    !strcmp(game + 1, ".") || !strcmp(game + 1, "..") ||
	    (game - system <= 2 && system[0] == '.')) return false;
	int n = tx->io->format(out, BBG_PATH, BBP_PROGRESS_BACKUPS_DIR "/" BBP_REMOVED_SLOTS_NAME "/%s/%lu",
		system, (unsigned long)generation);
	return n > 0 && n < BBG_PATH;
}

static bbg_result parents(const transaction *tx, char path[BBG_PATH])
{
	char *p = path + sizeof(BBP_PROGRESS_BACKUPS_DIR) - 1;
	for (; *p; p++) {
		if (*p != '/') continue;
		*p = 0;
		bbfs_rc rc = tx->io->mkdir(path);
		*p = '/';
		if (rc != BBFS_OK && rc != BBFS_EXISTS) return result(rc);
	}
	return BBG_OK;
}

static bbg_dir inspect_dir(const char *path)
{
	bbg_dir dir = {.state = BBG_DIR_OURS, .is_dir = true};
	strcpy(dir.path_, path); /* all callers use a checked BBG_PATH path */
	return dir;
}

static bbg_result ensure_marker(const transaction *tx, const char *folder, uint32_t generation)
{
	if (owned_slot(tx, folder, generation)) return BBG_OK;
	if (generation != BBP_INITIAL_GENERATION) return BBG_HOLD;
	bbg_dir dir = inspect_dir(folder);
	unsigned char marker[4 + BBG_STRONG_MAX];
	owner_bytes(tx, generation, marker);
	bbg_result r = tx->io->recover_file(&dir, BB_SLOT_OWNER, tx->aside);
	if (r == BBG_OK) return owned_slot(tx, folder, generation) ? BBG_OK : BBG_HOLD;
	if (r != BBG_ABSENT) return r;
	return bb_slot_replace(&dir, BB_SLOT_OWNER, marker, 4 + tx->req->owner->strong_len, tx->aside);
}

static bbfs_rc make_directory(const transaction *tx, const char *path)
{
	bbfs_rc rc = tx->io->mkdir(path);
	if (rc != BBFS_EXISTS) return rc;
	bool directory = false;
	rc = tx->io->stat(path, &directory, NULL);
	return rc == BBFS_OK && !directory ? BBFS_BAD : rc;
}

/* The first generation shares its backup directory with game-level receipts.
 * Only numbered history files belong to that slot. */
static bool take_ring_file(const char *name, bool is_dir, void *arg)
{
	if (is_dir) return true;
	for (unsigned i = 0; i < 8; i++)
		if (name[i] < '0' || name[i] > '9') return true;
	return name[8] == '-' ? take_member(name, false, arg) : true;
}

static bbg_result move_ring(const transaction *tx, const char *from, const char *to, uint32_t generation)
{
	if (generation != BBP_INITIAL_GENERATION) {
		bbfs_rc a = tx->io->stat(from, NULL, NULL), b = tx->io->stat(to, NULL, NULL);
		if (a == BBFS_ABSENT && b == BBFS_ABSENT) return BBG_OK; /* no history yet */
		return install_folder(tx, from, to, generation);
	}
	char pending[BBG_PATH];
	if (!join(tx, pending, from, ".start-over")) return BBG_FAILED;
	if (tx->io->stat(pending, NULL, NULL) != BBFS_ABSENT) return BBG_HOLD;
	bbfs_rc rc = make_directory(tx, to);
	if (rc != BBFS_OK) return result(rc);
	for (;;) {
		listed_member member = {0};
		rc = tx->io->list(from, take_ring_file, &member);
		if (rc == BBFS_ABSENT) return BBG_OK;
		if (rc != BBFS_OK) return result(rc);
		if (member.too_long) return BBG_HOLD;
		if (!member.name[0]) return BBG_OK;
		char src[BBG_PATH], dst[BBG_PATH];
		if (!join(tx, src, from, member.name) || !join(tx, dst, to, member.name)) return BBG_HOLD;
		rc = tx->io->rename(src, dst);
		if (rc != BBFS_OK) return result(rc);
		if (!tx->io->fence()) return BBG_UNKNOWN;
	}
}

static bbg_result record_removal(const transaction *tx, const char *archive, const install_note *note)
{
	bbg_dir dir = inspect_dir(archive);
	install_note current;
	bbg_result r = read_record(tx, &dir, ARCHIVED_RECORD, &current);
	if (r == BBG_OK)
		return !memcmp(note, &current, sizeof current) ? BBG_OK : BBG_HOLD;
	if (r != BBG_ABSENT) return r;
	return bb_slot_replace(&dir, ARCHIVED_RECORD, note, sizeof *note, tx->aside);
}

/* Delete's allocations, before anything moves: the archive folder, its removal record, the slot's owner marker and
 * (unpublished) the new Slots.ini, staged in `leaf`. */
static bbg_result remove_room(const transaction *tx, const install_note *note, const char *archive, const char *slot,
	bool published, char leaf[BBG_REL])
{
	static const bb_slot_record empty;
	char path[BBG_PATH];
	strcpy(path, archive);
	bbg_result r = parents(tx, path);
	if (r != BBG_OK) return r;
	bbfs_rc rc = tx->io->mkdir(archive);
	if (rc != BBFS_OK && rc != BBFS_EXISTS) return result(rc);
	r = record_removal(tx, archive, note);
	if (r != BBG_OK) return r;
	uint32_t id = note->record.generation;
	bbfs_rc present = tx->io->stat(slot, NULL, NULL);
	if (present == BBFS_OK) r = ensure_marker(tx, slot, id);
	else if (present != BBFS_ABSENT) return result(present);
	if (r == BBG_OK && !published) r = bb_slot_stage(tx->req->owner, note->target, note->revision, id, &empty, leaf);
	return r;
}

/* Then the moves and the renames that publish it. A card that refused an allocation while the slot's folder was still
 * in place gets the Delete undone (its archive and journal removed): the slot stays as it was, playable. */
static bbg_result finish_remove(const transaction *tx, const install_note *note, bool published,
	const char *archive, const char *slot, const char *progress, const char *backup, const char *ring)
{
	char leaf[BBG_REL];
	uint32_t id = note->record.generation;
	bool whole = !published && tx->io->stat(slot, NULL, NULL) == BBFS_OK;
	bbg_result r = remove_room(tx, note, archive, slot, published, leaf);
	if (r != BBG_OK) {
		if (!whole) return r;
		bbg_result u = result(clear_dir(tx, archive, 0));
		if (u == BBG_OK) u = end_operation(tx);
		return u == BBG_OK ? r : u;
	}
	r = install_folder(tx, slot, progress, id);
	if (r == BBG_OK) r = move_ring(tx, backup, ring, id);
	if (r == BBG_OK && !published) r = bb_slot_install(tx->req->owner, note->target, leaf);
	return r == BBG_OK ? end_operation(tx) : r;
}

static bbg_result finish_discard(const transaction *tx, const char *archive)
{
	bbfs_rc rc = tx->io->stat(archive, NULL, NULL);
	if (rc == BBFS_OK) {
		rc = tx->io->rename(archive, tx->stage);
		if (rc != BBFS_OK) return result(rc);
		if (!tx->io->fence()) return BBG_UNKNOWN;
	} else if (rc != BBFS_ABSENT) return result(rc);
	bbg_result r = clear_stage(tx);
	return r == BBG_OK ? end_operation(tx) : r;
}

static bbg_result finish_archive(const transaction *tx, const install_note *note)
{
	uint32_t id = note->record.generation;
	char archive[BBG_PATH], progress[BBG_PATH], ring[BBG_PATH], slot[BBG_PATH], backup[BBG_PATH];
	if (!archive_path(tx, id, archive)) return BBG_FAILED;
	if (note->action == BB_SLOT_DISCARD) return finish_discard(tx, archive);
	if (!join(tx, progress, archive, DATA) || !join(tx, ring, archive, ARCHIVED_RING) ||
	    !slot_path(tx, BBP_STATE_BASE, note->target, id, slot) ||
	    !slot_path(tx, BBP_BACKUP_GROUP, note->target, id, backup)) return BBG_FAILED;

	bb_slot_manifest m;
	bbg_result r = bb_slot_load(tx->req->owner, &m);
	if (r != BBG_OK) return r;
	bool removing = note->action == BB_SLOT_REMOVE;
	uint32_t before = removing ? id : 0, after = removing ? 0 : id;
	uint32_t current = m.slot[note->target - 1].generation;
	bool published = m.revision == note->revision + 1 && current == after;
	if (!published && (m.revision != note->revision || current != before)) return BBG_HOLD;
	if (removing) return finish_remove(tx, note, published, archive, slot, progress, backup, ring);
	if (!published) {
		r = install_folder(tx, progress, slot, id);
		if (r == BBG_OK) r = move_ring(tx, ring, backup, id);
		if (r == BBG_OK) r = bb_slot_publish(tx->req->owner, note->target, note->revision, before, &note->record, false);
	}
	if (r == BBG_OK) r = result(clear_dir(tx, archive, 0));
	return r == BBG_OK ? end_operation(tx) : r;
}

static bbg_result finish_export(const transaction *tx, const install_note *note);

static bbg_result finish(const transaction *tx, const install_note *note)
{
	/* Disable the old whole-game resync and implicit Slot 1 launch before
	 * the first directory rename. A slot-aware launch must recover here. */
	bbg_result r = tx->io->recover_file(&tx->root, BBP_SLOT_MANAGED, tx->aside);
	if (r == BBG_ABSENT)
		r = bb_slot_replace(&tx->root, BBP_SLOT_MANAGED, "1", 1, tx->aside);
	if (r != BBG_OK) return r;
	if (note->action == BB_SLOT_CREATE || note->action == BB_SLOT_IMPORT) return finish_install(tx, note);
	if (note->action == BB_SLOT_EXPORT) return finish_export(tx, note);
	return finish_archive(tx, note);
}

static bbg_result removed_room(const transaction *tx);

static bbg_result begin_archive(const transaction *tx, const bb_slot_manifest *m)
{
	const bb_slot_request *req = tx->req;
	if (!req->generation || !req->target || req->target > BBP_PLAYTHROUGH_COUNT || req->revision == UINT32_MAX)
		return BBG_FAILED;
	if (m->revision != req->revision) return BBG_CHANGED;
	if ((req->action == BB_SLOT_REMOVE || req->action == BB_SLOT_DISCARD) && !req->confirmed)
		return BBG_FAILED;
	char archive[BBG_PATH];
	if (!archive_path(tx, req->generation, archive)) return BBG_FAILED;
	install_note note;
	if (req->action == BB_SLOT_REMOVE) {
		bbp_playthrough ref;
		bbg_result r = bb_slot_bind(req->owner, req->game, req->target, &ref);
		if (r != BBG_OK) return r;
		if (ref.generation != req->generation) return BBG_CHANGED;
		r = removed_room(tx);   /* Earlier saves full: refused before anything moves */
		if (r != BBG_OK) return r;
		if (tx->io->stat(archive, NULL, NULL) != BBFS_ABSENT) return BBG_HOLD;
		if (ref.generation == BBP_INITIAL_GENERATION) {
			char backup[BBG_PATH], marker[BBG_PATH];
			if (!slot_path(tx, BBP_BACKUP_GROUP, ref.number, ref.generation, backup) ||
			    !join(tx, marker, backup, ".start-over")) return BBG_FAILED;
			if (tx->io->stat(marker, NULL, NULL) != BBFS_ABSENT) return BBG_HOLD;
		}
		memset(&note, 0, sizeof note);
		note.record = m->slot[req->target - 1];
	} else {
		for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++)
			if (m->slot[i].generation == req->generation) return BBG_CHANGED;
		if (req->action == BB_SLOT_RESTORE) {
			if (m->slot[req->target - 1].generation) return BBG_CHANGED;
			char slot[BBG_PATH];
			if (!slot_path(tx, BBP_STATE_BASE, req->target, req->generation, slot)) return BBG_FAILED;
			if (tx->io->stat(slot, NULL, NULL) != BBFS_ABSENT) return BBG_HOLD;
		}
		bbg_dir dir = inspect_dir(archive);
		bbg_result r = read_record(tx, &dir, ARCHIVED_RECORD, &note);
		if (r != BBG_OK) return r;
		char progress[BBG_PATH];
		if (note.action != BB_SLOT_REMOVE || note.record.generation != req->generation ||
		    !join(tx, progress, archive, DATA) || !owned_slot(tx, progress, req->generation))
			return BBG_HOLD;
	}
	note.magic = JOURNAL_MAGIC;
	note.action = req->action;
	note.target = req->target;
	note.revision = req->revision;
	note.checksum = checksum(&note);
	bbfs_rc rc = make_directory(tx, BBP_PROGRESS_BACKUPS_DIR);
	if (rc != BBFS_OK) return result(rc);
	bbg_result r = bb_slot_replace(&tx->root, JOURNAL, &note, sizeof note, tx->aside);
	return r == BBG_OK ? finish(tx, &note) : r;
}

typedef struct {
	const transaction *tx;
	const char *from, *data, *initial;
	const char *battery;
	uint64_t bytes;
	uint64_t fingerprint;
	unsigned count;
	bbfs_rc status;
} copy_job;

static bool initial_file(const copy_job *job, const char *name)
{
	size_t len = strlen(name);
	return (job->battery && !strcmp(job->battery, name)) ||
		(len > 4 && (!strcasecmp(name + len - 4, ".mcr") || !strcasecmp(name + len - 4, ".mcd"))) ||
		!strcmp(name, "Continue.state") || !strcmp(name, "Continue.state.thm");
}

/* A flat slot contains all primary and recovery copies, including cheat
 * switches. A nested or reserved name requires manual recovery first. */
static bool copy_member(const char *name, bool dir, void *context)
{
	copy_job *job = context;
	const transaction *tx = job->tx;
	if (!strcmp(name, BB_SLOT_OWNER)) {
		if (dir) job->status = BBFS_BAD;
		return !dir;
	}
	char src[BBG_PATH], dst[BBG_PATH];
	if (dir || ++job->count > COPY_FILES || !join(tx, src, job->from, name)) {
		job->status = BBFS_BAD;
		return false;
	}
	uint64_t size, fnv;
	uint32_t crc;
	job->status = tx->io->hash(src, &size, &crc, &fnv);
	if (job->status != BBFS_OK) return false;
	uint64_t bytes = size;
	if (initial_file(job, name)) {
		if (size > UINT64_MAX / 2) { job->status = BBFS_BAD; return false; }
		bytes *= 2;
	}
	if (bytes > UINT64_MAX - job->bytes) { job->status = BBFS_BAD; return false; }
	job->bytes += bytes;
	uint64_t name_hash = 14695981039346656037ull;
	for (const unsigned char *p = (const unsigned char *)name; *p; p++)
		name_hash = (name_hash ^ *p) * 1099511628211ull;
	job->fingerprint += (name_hash ^ fnv ^ size ^ crc) * 1099511628211ull;
	if (!job->data) return true;
	const char *dirs[] = {job->data, job->initial};
	unsigned copies = initial_file(job, name) ? 2 : 1;
	for (unsigned i = 0; i < copies; i++) {
		uint64_t got, digest;
		uint32_t sum;
		if (!join(tx, dst, dirs[i], name)) { job->status = BBFS_BAD; return false; }
		job->status = tx->io->put(dst, src, NULL, 0, &got, &sum, &digest);
		if (job->status != BBFS_OK) return false;
		if (got != size || digest != fnv || sum != crc) { job->status = BBFS_BAD; return false; }
	}
	return true;
}

static bbg_result run_copy(copy_job *job)
{
	bbfs_rc rc = job->tx->io->list(job->from, copy_member, job);
	return result(rc == BBFS_OK ? job->status : rc);
}

static bbg_result stage_copy(const transaction *tx, copy_job plan, uint32_t generation)
{
	char data[BBG_PATH], initial[BBG_PATH];
	if (!join(tx, data, tx->stage, DATA) || !join(tx, initial, tx->stage, INITIAL))
		return BBG_FAILED;
	bbfs_rc rc = tx->io->mkdir(tx->stage);
	if (rc != BBFS_OK) return result(rc);
	const char *dirs[] = {data, initial};
	for (unsigned i = 0; i < sizeof dirs / sizeof *dirs; i++) {
		rc = tx->io->mkdir(dirs[i]);
		if (rc != BBFS_OK) return result(rc);
		char path[BBG_PATH];
		unsigned char bytes[4 + BBG_STRONG_MAX];
		owner_bytes(tx, generation, bytes);
		if (!join(tx, path, dirs[i], BB_SLOT_OWNER)) return BBG_FAILED;
		uint64_t size, digest;
		uint32_t crc;
		rc = tx->io->put(path, NULL, bytes, 4 + tx->req->owner->strong_len, &size, &crc, &digest);
		if (rc != BBFS_OK) return result(rc);
	}
	if (!plan.from) return BBG_OK;
	copy_job write = {.tx = tx, .from = plan.from, .data = data, .initial = initial, .battery = plan.battery};
	bbg_result r = run_copy(&write);
	if (r != BBG_OK) return r;
	copy_job verify = {.tx = tx, .from = plan.from, .battery = plan.battery};
	r = run_copy(&verify);
	if (r != BBG_OK) return r;
	return verify.fingerprint == plan.fingerprint && write.fingerprint == plan.fingerprint &&
		verify.count == plan.count && write.count == plan.count ? BBG_OK : BBG_CHANGED;
}

/* Backups are outside the live game directory and survive whole-game restores.
 * Reserve before publishing a journal. A crash can skip a number safely. */
static bbg_result generation_record(const transaction *tx, uint32_t *id, bool reserve)
{
	bbg_dir dir = {.state = BBG_DIR_OURS, .is_dir = true};
	const bbg_game *g = tx->req->owner;
	if (strlen(g->backup_dir) >= sizeof dir.path_) return BBG_FAILED;
	strcpy(dir.path_, g->backup_dir);
	if (reserve) {
		bbfs_rc rc = make_directory(tx, BBP_PROGRESS_BACKUPS_DIR);
		if (rc == BBFS_OK) rc = make_directory(tx, dir.path_);
		if (rc != BBFS_OK) return result(rc);
		unsigned char bytes[4 + BBG_STRONG_MAX];
		owner_bytes(tx, *id, bytes);
		return bb_slot_replace(&dir, HIGH_WATER, bytes, 4 + g->strong_len, tx->aside);
	}

	bbg_result r = tx->io->recover_file(&dir, HIGH_WATER, tx->aside);
	if (r == BBG_ABSENT) return BBG_OK;
	if (r != BBG_OK) return r;
	char *raw;
	size_t len;
	bbfs_rc rc = tx->io->slurp(&dir, HIGH_WATER, 4 + BBG_STRONG_MAX, &raw, &len);
	if (rc != BBFS_OK) return result(rc);
	bool ours = len == 4 + g->strong_len && !memcmp(raw + 4, g->strong, g->strong_len);
	uint32_t previous = 0;
	if (ours)
		for (unsigned i = 0; i < 4; i++) previous |= (uint32_t)(unsigned char)raw[i] << (8 * i);
	tx->io->free(raw);
	if (!ours || !previous) return BBG_HOLD;
	if (previous > *id) *id = previous;
	return BBG_OK;
}

#include "slot_export.inc"
/* A shared PlayStation card is no game's progress: it stays where 0.9.5 keeps it, and a second playthrough's slot
 * copies it once (the PlayStation card policy, kept out of the shared path header). */
#define PS1_SHARED_CARD_FMT BBP_SAVES_DIR "/pcsx-card%u.mcd"

static bbg_result stage_cards(const transaction *tx, install_note *note, bool duplicate)
{
	unsigned mask = note->card_mask;
	if (!mask) return BBG_OK;
	bool to_target = note->action == BB_SLOT_IMPORT && note->target == 1;
	char cards[BBG_PATH], data[BBG_PATH], initial[BBG_PATH], slot[BBG_PATH];
	if (!join(tx, cards, tx->stage, CARDS) || !join(tx, data, tx->stage, DATA) ||
	    !join(tx, initial, tx->stage, INITIAL) ||
	    !slot_path(tx, BBP_STATE_BASE, BBP_FIRST_PLAYTHROUGH, BBP_INITIAL_GENERATION, slot)) return BBG_FAILED;
	bbfs_rc rc;
	if (!to_target) {
		rc = tx->io->mkdir(cards);
		if (rc != BBFS_OK) return result(rc);
	}
	for (unsigned card = 1; card <= 2; card++) {
		if (!(mask & (1u << (card - 1)))) continue;
		if (to_target && card == 1) {   /* imported Memory card 1.mcr already owns port 1 */
			note->card_crc[0] = 0, note->card_fnv[0] = 0;
			continue;
		}
		char from[BBG_PATH], to[BBG_PATH];
		int n = tx->io->format(from, BBG_PATH, PS1_SHARED_CARD_FMT, card);
		if (n <= 0 || n >= BBG_PATH || !card_path(tx, slot, card, to)) return BBG_FAILED;
		if (tx->io->stat(to, NULL, NULL) != BBFS_ABSENT) return BBG_HOLD;
		uint64_t size, fnv;
		uint32_t crc;
		rc = tx->io->hash(from, &size, &crc, &fnv);
		if (rc == BBFS_ABSENT) {   /* no game ever saved to it: the private card starts blank, unless a copy is left */
			char left[BBG_PATH];
			for (unsigned k = 0; k < 2; k++) {   /* cards.c's backup and its write in progress: never guessed between */
				n = tx->io->format(left, BBG_PATH, "%s%s", from, k ? ".tmp" : ".bak");
				if (n <= 0 || n >= BBG_PATH) return BBG_FAILED;
				rc = tx->io->stat(left, NULL, NULL);
				if (rc != BBFS_ABSENT) return rc == BBFS_OK ? BBG_HOLD : result(rc);
			}
			note->card_crc[card - 1] = 0, note->card_fnv[card - 1] = 0;
			continue;
		}
		if (rc != BBFS_OK) return result(rc);
		if (size != 128 * 1024 || (!crc && !fnv)) return BBG_HOLD;
		note->card_crc[card - 1] = crc;
		note->card_fnv[card - 1] = fnv;
		const char *dirs[3] = {to_target ? data : cards, to_target ? initial : data, initial};
		unsigned copies = to_target ? 2u : (duplicate ? 3u : 1u);
		for (unsigned i = 0; i < copies; i++) {
			uint64_t bytes, digest;
			uint32_t sum;
			if (!card_path(tx, dirs[i], card, to)) return BBG_FAILED;
			rc = tx->io->put(to, from, NULL, 0, &bytes, &sum, &digest);
			if (rc != BBFS_OK) return result(rc);
			if (bytes != size || sum != crc || digest != fnv) return BBG_CHANGED;
		}
	}
	return BBG_OK;
}

static bbg_result shared_snapshot(const transaction *tx, const bb_slot_manifest *manifest, uint32_t *mask)
{
	const bb_slot_request *req = tx->req;
	/* The PlayStation ports on a shared card when the player makes another playthrough (bb_slot_card_ports) or
	 * imports/replaces Slot 1 (BB_SLOT_IMPORT): the new slot gets a private copy of each shared card (port 1 on
	 * Slot 1 import keeps the imported .mcr), and the shared files stay as they are. A port shared only since the
	 * game went private is refused, never converted behind the player's back. */
	if (req->shared_cards) {
		bool slot1_import = req->action == BB_SLOT_IMPORT && req->target == 1;
		if (req->shared_cards > 3 || strcmp(req->game->system, "ps1") || (req->target == 1 && !slot1_import))
			return BBG_FAILED;
		unsigned current;
		bbg_result r = private_mask(tx, &current);
		if (r != BBG_OK) return r;
		if (req->shared_cards & ~current) {
			/* No private ports does not mean this is the first playthrough. A deleted
			 * slot leaves its generation behind, and a restored manifest can be older
			 * than the layout marker. A rename alone leaves both unchanged.
			 * During Slot 1 import, BB_SLOT_REMOVE just cleared gen-1 Slot 1 and wrote
			 * the layout marker immediately before start() runs. */
			bool post_remove_slot1 = slot1_import && !manifest->slot[0].generation &&
				manifest->last_generation == BBP_INITIAL_GENERATION;
			if (current || manifest->last_generation != BBP_INITIAL_GENERATION ||
			    (!post_remove_slot1 && manifest->slot[0].generation != BBP_INITIAL_GENERATION))
				return BBG_HOLD;
			if (!post_remove_slot1) {
				r = tx->io->recover_file(&tx->root, BBP_SLOT_MANAGED, tx->aside);
				if (r != BBG_ABSENT) return r == BBG_OK ? BBG_HOLD : r;
			}
			*mask = req->shared_cards;
		}
	}
	return BBG_OK;
}

static bbg_result start(const transaction *tx, const bb_slot_manifest *manifest, const import_data *in)
{
	const bb_slot_request *req = tx->req;
	if (in) {
		if (req->action != BB_SLOT_IMPORT) return BBG_FAILED;
	} else if (req->action != BB_SLOT_CREATE && req->action != BB_SLOT_COPY) return BBG_FAILED;
	if (!req->target || req->target > BBP_PLAYTHROUGH_COUNT || req->revision == UINT32_MAX) return BBG_FAILED;
	if (req->revision != manifest->revision || manifest->slot[req->target - 1].generation) return BBG_CHANGED;
	uint32_t high = manifest->last_generation;
	bbg_result r = generation_record(tx, &high, false);
	if (r != BBG_OK) return r;
	if (high == UINT32_MAX) return BBG_FAILED;
	install_note note = {.magic = JOURNAL_MAGIC, .revision = req->revision, .target = req->target, .action = BB_SLOT_CREATE};
	copy_job copy = {.tx = tx};
	if (in) {
		note.action = BB_SLOT_IMPORT;
		note.export_id = in->source_size;
		note.export_count = in->battery_size;
		copy.bytes = in->source_size + in->battery_size + sizeof(bbp_battery_seal);
		for (unsigned i = 0; i < 2; i++)
			tx->io->hash_mem(i ? in->battery : in->source, i ? in->battery_size : in->source_size,
				&note.card_crc[i], &note.card_fnv[i]);
	}
	char from[BBG_PATH], battery[BBG_PATH];
	if (req->action == BB_SLOT_COPY) {
		bbp_playthrough ref;
		bbg_result r = bb_slot_bind(req->owner, req->game, req->source, &ref);
		if (r != BBG_OK) return r;
		if (ref.generation != req->generation) return BBG_CHANGED;
		if (!slot_path(tx, BBP_STATE_BASE, ref.number, ref.generation, from)) return BBG_FAILED;
		copy.from = from;
		if (slot_path(tx, BBP_BATTERY, ref.number, ref.generation, battery)) {
			const char *last = strrchr(battery, '/');
			if (last) copy.battery = last + 1;
		}
		note.record = manifest->slot[req->source - 1];
		r = run_copy(&copy);
		if (r != BBG_OK) return r;
	}
	r = shared_snapshot(tx, manifest, &note.card_mask);
	if (r != BBG_OK) return r;
	if (note.card_mask) {
		if (copy.bytes > UINT64_MAX - 6 * 128 * 1024) return BBG_NO_SPACE;
		copy.bytes += 6 * 128 * 1024;
	}
	note.record.generation = high + 1;
	uint64_t room = tx->io->space(req->owner->game_dir);
	if (room < COPY_RESERVE || copy.bytes > room - COPY_RESERVE) return BBG_NO_SPACE;
	char target[BBG_PATH], backup[BBG_PATH];
	if (!slot_path(tx, BBP_STATE_BASE, req->target, note.record.generation, target) ||
	    !slot_path(tx, BBP_BACKUP_GROUP, req->target, note.record.generation, backup)) return BBG_FAILED;
	if (tx->io->stat(target, NULL, NULL) != BBFS_ABSENT || tx->io->stat(backup, NULL, NULL) != BBFS_ABSENT)
		return BBG_HOLD;
	r = stage_copy(tx, copy, note.record.generation);
	if (r == BBG_OK && in) {
		r = import_stage(tx, &note, in);
		if (note.card_mask) save_import_digests(&note);
	}
	if (r == BBG_OK) r = stage_cards(tx, &note, req->action == BB_SLOT_COPY && req->source == 1);
	if (r == BBG_OK && !tx->io->fence()) r = BBG_UNKNOWN;
	if (r == BBG_OK) r = generation_record(tx, &note.record.generation, true);
	if (r != BBG_OK) return cancel_stage(tx, r);
	note.checksum = checksum(&note);
	r = bb_slot_replace(&tx->root, JOURNAL, &note, sizeof note, tx->aside);
	return r == BBG_OK ? finish(tx, &note) : r;
}

static bbg_result run_sub_action(const transaction *tx, bb_slot_action action, unsigned target,
	uint32_t generation, uint32_t revision, bool confirmed)
{
	bb_slot_request sub = *tx->req;
	sub.action = action;
	sub.target = target;
	sub.generation = generation;
	sub.revision = revision;
	sub.confirmed = confirmed;
	transaction sub_tx = *tx;
	sub_tx.req = &sub;
	bb_slot_manifest m;
	bbg_result r = bb_slot_load(sub.owner, &m);
	return r == BBG_OK ? begin_archive(&sub_tx, &m) : r;
}

#include "slot_import.inc"

/* The game's deleted slots: Backups/Removed slots/<system>/<game>/<generation>, each with its removal record and not
 * put back (no slot holds that generation). Read only, beyond a record's own power-cut repair. */
typedef struct {
	uint32_t id[BB_SLOT_REMOVED_LIMIT];
	unsigned n;
} removed_walk;

static bool removed_member(const char *name, bool is_dir, void *context)   /* names only: no I/O while listing */
{
	removed_walk *w = context;
	uint32_t id = 0;
	for (const char *p = name; *p; p++) {
		if (*p < '0' || *p > '9' || id > (UINT32_MAX - 9) / 10) return true;   /* not a generation */
		id = id * 10 + (uint32_t)(*p - '0');
	}
	if (is_dir && id) w->id[w->n++] = id;
	return w->n < BB_SLOT_REMOVED_LIMIT;
}

/* The game's folders of deleted slots (counted up to the limit). */
static bbg_result walk_removed(const transaction *tx, removed_walk *w)
{
	char dir[BBG_PATH];
	w->n = 0;
	if (!archive_path(tx, 1, dir)) return BBG_FAILED;
	*strrchr(dir, '/') = 0;   /* the game's folder of removed slots */
	bbfs_rc rc = tx->io->list(dir, removed_member, w);
	return rc == BBFS_ABSENT ? BBG_OK : result(rc);
}

/* Room for one more deleted slot: BBG_HOLD when the game already keeps the limit. */
static bbg_result removed_room(const transaction *tx)
{
	removed_walk w;
	bbg_result r = walk_removed(tx, &w);
	return r != BBG_OK ? r : w.n >= BB_SLOT_REMOVED_LIMIT ? BBG_HOLD : BBG_OK;
}

static bbg_result list_removed(const transaction *tx, const bb_slot_manifest *m)
{
	bb_slot_request *req = tx->req;
	req->removed_count = 0;
	char archive[BBG_PATH];
	removed_walk w;
	if (!req->removed_out) return BBG_FAILED;
	bbg_result r = walk_removed(tx, &w);
	if (r != BBG_OK) return r;
	for (unsigned k = 0; k < w.n && req->removed_count < req->removed_cap; k++) {
		bool held = false;
		for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++) held = held || m->slot[i].generation == w.id[k];
		install_note note;
		if (held || !archive_path(tx, w.id[k], archive)) continue;   /* put back already */
		bbg_dir d = inspect_dir(archive);
		r = read_record(tx, &d, ARCHIVED_RECORD, &note);
		if (r == BBG_UNKNOWN || r == BBG_NO_SPACE) return r;   /* not read: the screen says so, never a shorter list */
		if (r != BBG_OK || note.action != BB_SLOT_REMOVE || note.record.generation != w.id[k]) continue;
		req->removed_out[req->removed_count++] = (bb_slot_removed){w.id[k], note.target, note.record};
	}
	return BBG_OK;
}

/* The playthrough to launch, verified (its folder and owner record) from the published Slots.ini: one read-only look
 * (bb_slot_read). Nothing is written or finished; pending slot work refuses it (BBG_BUSY). */
static bbg_result play(bb_slot_request *req)
{
	bb_slot_manifest m = {0};
	unsigned number = req->target;
	uint32_t generation = 0;
	bbg_result r = bb_slot_read(req->owner, &number, &generation, &m);
	if (r != BBG_OK) return r;
	req->target = number;
	req->generation = generation;
	if (req->manifest_out) *req->manifest_out = m;
	return BBG_OK;
}

unsigned bb_save_slots_entry(const bb_overlay_imports *imports, void *arg)
{
	if (!imports || imports->abi != BB_SAVE_SLOTS_ABI || imports->size != sizeof(bb_save_slots_imports) ||
	    !imports->table || !arg) return BBG_FAILED;
	bb_slot_request *req = arg;
	const bb_save_slots_imports *io = imports->table;
	bb_save_slots_io = io;
	if (req->action == BB_SLOT_PICTURE) return picture_browse(io, req);
	if (!req->owner || !req->game || !req->game->system || !req->game->progress_dir ||
	    strcmp(req->owner->game_dir, req->game->progress_dir)) return BBG_FAILED;
	if (req->action == BB_SLOT_PLAY) return play(req);   /* a launch: read only */
	/* The screen's QUERY writes nothing of its own. An interrupted manifest replacement or slot action is finished when
	 * it can be; one that cannot (a full card) leaves the published Slots.ini, read as it is, and is finished at the
	 * next slot action. */
	bool lookup = req->action == BB_SLOT_QUERY;
	bb_slot_manifest manifest;
	bbg_result r = bb_slot_load(req->owner, &manifest);
	if (r != BBG_OK && lookup && r != BBG_HOLD && r != BBG_CHANGED && r != BBG_BUSY && r != BBG_ABSENT)
		r = bb_slot_load_published(req->owner, &manifest);
	if (r != BBG_OK) return r;
	transaction tx = {.io = io, .req = req};
	if (io->open_dir(req->owner, req->owner->game_dir, &tx.root) != BBG_DIR_OURS) return BBG_HOLD;
	if (!join(&tx, tx.stage, req->owner->game_dir, STAGE) ||
	    !join(&tx, tx.aside, req->owner->backup_dir, "Replaced")) return BBG_FAILED;
	install_note note;
	r = read_record(&tx, &tx.root, JOURNAL, &note);
	if (r == BBG_OK) {
		r = finish(&tx, &note);
		if (r == BBG_OK) return req->action == BB_SLOT_RECOVER ? BBG_OK : BBG_CHANGED;   /* re-confirmed after it */
		if (!lookup || bb_slot_load_published(req->owner, &manifest) != BBG_OK) return r;
	} else if (r != BBG_ABSENT) {
		if (!lookup) return r;
	} else if (!lookup) {
		r = clear_stage(&tx);
		if (r != BBG_OK || req->action == BB_SLOT_RECOVER) return r;
	}
	if (req->action == BB_SLOT_REMOVE || req->action == BB_SLOT_RESTORE || req->action == BB_SLOT_DISCARD)
		return begin_archive(&tx, &manifest);
	if (req->action == BB_SLOT_QUERY) {
		if (!req->manifest_out) return BBG_FAILED;
		*req->manifest_out = manifest;
		return BBG_OK;
	}
	if (req->action == BB_SLOT_RENAME)
		return bb_slot_rename(req->owner, req->target, req->generation, req->revision, req->name);
	if (req->action == BB_SLOT_SELECT) return bb_slot_select(req->owner, req->target, req->generation, req->revision);
	if (req->action == BB_SLOT_REMOVED) return list_removed(&tx, &manifest);
	if (req->action == BB_SLOT_EXPORT) return begin_export(&tx, &manifest);
	if (req->action == BB_SLOT_COMPARE_EXPORT) return compare_export(&tx, &manifest);
	if (req->action == BB_SLOT_IMPORT) return import_pick(&tx, &manifest);
	return start(&tx, &manifest, NULL);
}
