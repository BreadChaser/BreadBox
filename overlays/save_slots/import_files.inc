/* An Import uses Create's two owned directories. The journal keeps its existing
 * size. For this action the two export words hold lengths and the two card
 * digests cover the source and the converted battery, in that order. */
#include "bb_progress_files.h"
#include "../../app/save_convert/save_convert.h"

typedef struct {
	const void *source, *battery;
	size_t source_size, battery_size;
} import_data;

/* When Create also snapshots shared ports it needs both card digests.
 * An imported slot has no name. Keep its payload digests in the unused
 * journal name bytes and clear them before publishing the slot record.
 * Journals without shared cards keep the original on-disk encoding. */
_Static_assert(BB_SLOT_NAME_BYTES >= 2 * (sizeof(uint64_t) + sizeof(uint32_t)), "import digests");
static void save_import_digests(install_note *note)
{
	memcpy(note->record.name, note->card_fnv, sizeof note->card_fnv);
	memcpy(note->record.name + sizeof note->card_fnv, note->card_crc, sizeof note->card_crc);
}

static void restore_import_digests(install_note *note)
{
	memcpy(note->card_fnv, note->record.name, sizeof note->card_fnv);
	memcpy(note->card_crc, note->record.name + sizeof note->card_fnv, sizeof note->card_crc);
	memset(note->record.name, 0, sizeof note->record.name);
}

static bool import_paths(const transaction *tx, const install_note *note, const char *data,
	const char *initial, char paths[3][BBG_PATH])
{
	if (!join(tx, paths[0], initial, "Original save.bin")) return false;
	if (!strcmp(tx->req->game->system, "ps1"))
		return card_path(tx, data, 1, paths[1]);
	char final[BBG_PATH];
	if (!slot_path(tx, BBP_BATTERY, note->target, note->record.generation, final)) return false;
	const char *leaf = strrchr(final, '/');
	return leaf && leaf[1] && join(tx, paths[1], data, leaf + 1) &&
		join(tx, paths[2], data, BBP_BATTERY_SEAL_NAME);
}

/* For a new slot both sides of the launch seal identify the same battery. */
static bbp_battery_seal import_seal(const transaction *tx, const install_note *note)
{
	bbp_battery_seal seal = {
		.prev_size = note->export_count, .next_size = note->export_count,
		.prev_crc = note->card_crc[1], .next_crc = note->card_crc[1],
		.prev_fnv = note->card_fnv[1], .next_fnv = note->card_fnv[1]};
	memcpy(seal.magic, BBP_BATTERY_SEAL_MAGIC, sizeof seal.magic);
	uint64_t ignored;
	tx->io->hash_mem(&seal, offsetof(bbp_battery_seal, crc), &seal.crc, &ignored);
	return seal;
}

/* Before publication put creates exclusively and reads back. After directory
 * renames (including recovery) verify the installed names before Slots.ini. */
static bbg_result import_files(const transaction *tx, const install_note *note,
	const char *data, const char *initial, const import_data *in)
{
	char paths[3][BBG_PATH] = {{0}};
	if (!note->export_id || note->export_id > BB_SC_MAX_INPUT_BYTES || !note->export_count ||
	    note->export_count > BB_SC_GBA_BYTES || !import_paths(tx, note, data, initial, paths)) return BBG_HOLD;
	bbp_battery_seal seal = import_seal(tx, note);
	const size_t sizes[] = {note->export_id, note->export_count, sizeof seal};
	for (unsigned i = 0; i < 3 && paths[i][0]; i++) {
		uint64_t n, fnv, expected_fnv;
		uint32_t crc, expected_crc;
		if (i == 2) tx->io->hash_mem(&seal, sizeof seal, &expected_crc, &expected_fnv);
		else expected_crc = note->card_crc[i], expected_fnv = note->card_fnv[i];
		bbfs_rc rc;
		if (in) {
			const void *bytes = i == 2 ? &seal : i ? in->battery : in->source;
			rc = tx->io->put(paths[i], NULL, bytes, sizes[i], &n, &crc, &fnv);
		} else rc = tx->io->hash(paths[i], &n, &crc, &fnv);
		if (!in && rc == BBFS_ABSENT) return BBG_CHANGED;
		if (rc != BBFS_OK) return result(rc);
		if (n != sizes[i] || crc != expected_crc || fnv != expected_fnv) return in ? BBG_HOLD : BBG_CHANGED;
	}
	return BBG_OK;
}

static bbg_result import_stage(const transaction *tx, const install_note *note, const import_data *in)
{
	char data[BBG_PATH], initial[BBG_PATH];
	if (!join(tx, data, tx->stage, DATA) || !join(tx, initial, tx->stage, INITIAL)) return BBG_FAILED;
	return import_files(tx, note, data, initial, in);
}
