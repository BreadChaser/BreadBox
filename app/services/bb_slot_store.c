/* Metadata for numbered playthroughs. The game's move transaction owns the
 * implicit first generation. All later identities require a slot owner record. */
#include "bb_slot_store.h"

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#pragma GCC optimize("Oz")
#include "bb_gen_internal.h"
#include "bb_progress_owner.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

#include "bb_slot_wire.h"

static void put32(unsigned char *p, uint32_t v)
{
	for (unsigned i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (i * 8));
}

static void encode(unsigned char wire[WIRE_BYTES], const bbg_game *g, const bb_slot_manifest *m)
{
	memset(wire, 0, WIRE_BYTES);
	memcpy(wire, "BBSLOTS3", 8);
	put32(wire + 8, m->revision);
	put32(wire + 12, m->last_generation);
	wire[16] = g->strong_len;
	memcpy(wire + 17, g->strong, g->strong_len);
	for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++) {
		unsigned char *p = wire + HEADER_BYTES + i * RECORD_BYTES;
		const bb_slot_record *r = &m->slot[i];
		put32(p, r->generation);
		put32(p + 8, r->seconds);
		memcpy(p + 12, r->name, sizeof r->name);
	}
	put32(wire + WIRE_ACTIVE, m->active);
	uint32_t crc;
	uint64_t fnv;
	bbg_hash_mem(wire, WIRE_BYTES - 4, &crc, &fnv);
	put32(wire + WIRE_BYTES - 4, crc);
}

static bool decode(const unsigned char *wire, size_t len, const bbg_game *g, bb_slot_manifest *m)
{
	if (len != WIRE_BYTES || wire[16] != g->strong_len || memcmp(wire + 17, g->strong, g->strong_len))
		return false;
	return bb_slot_decode_body(wire, len, m);
}

static bbg_result open_game(const bbg_game *g, bbg_dir *dir)
{
	if (!g || !g->strong_len || g->strong_len > BBG_STRONG_MAX) return BBG_FAILED;
	if (!bbg_lease_valid(g->owner, g->lease)) return BBG_BUSY;
	bbg_game settled = *g;
	settled.slot_management = true;
	settled.dirs = NULL; /* A managed game can have no Slot 1. Its selected directory is checked at bind. */
	bbg_result r = bbg_recover(&settled);
	if (r != BBG_OK) return r;
	switch (bbg_open_dir(g, g->game_dir, dir)) {
	case BBG_DIR_OURS: return BBG_OK;
	case BBG_DIR_FOREIGN: return BBG_FOREIGN;
	default: return BBG_UNKNOWN;
	}
}

/* Slots.ini as it is on the card: whole, checksummed and the owner's. */
static bbg_result read_file(const bbg_game *g, const bbg_dir *dir, bb_slot_manifest *m)
{
	char *bytes = NULL;
	size_t len;
	bbfs_rc rc = bbg_dir_slurp(dir, BBP_SLOT_MANIFEST_NAME, WIRE_BYTES, &bytes, &len);
	if (rc != BBFS_OK) return rc == BBFS_BAD ? BBG_HOLD : rc == BBFS_ABSENT ? BBG_ABSENT : BBG_UNKNOWN;
	bool valid = decode((const unsigned char *)bytes, len, g, m);
	free(bytes);
	return valid ? BBG_OK : BBG_HOLD;
}

static bbg_result load(const bbg_game *g, const bbg_dir *dir, const char *aside, bb_slot_manifest *m)
{
	int receipt = bbp_slot_receipt_state(g->game_dir);
	if (receipt != 1) return receipt < 0 ? BBG_HOLD : BBG_ABSENT;
	bbg_result r = bbg_recover_file(dir, BBP_SLOT_MANIFEST_NAME, aside);
	if (r == BBG_ABSENT) {
		*m = (bb_slot_manifest){.last_generation = BBP_INITIAL_GENERATION,
			.slot = {{.generation = BBP_INITIAL_GENERATION}}};
		return BBG_OK;
	}
	if (r != BBG_OK) return r;
	return read_file(g, dir, m);
}

static bool aside_of(const bbg_game *g, char aside[BBG_PATH])   /* where a replaced Slots.ini is set aside */
{
	return snprintf(aside, BBG_PATH, "%s/Replaced", g->backup_dir) < BBG_PATH;
}

static bbg_result checked_load(const bbg_game *g, bbg_dir *dir, char aside[BBG_PATH], bb_slot_manifest *m)
{
	bbg_result r = open_game(g, dir);
	if (r != BBG_OK) return r;
	return aside_of(g, aside) ? load(g, dir, aside, m) : BBG_FAILED;
}

static bbg_result slot_owner(const bbg_game *g, const bbg_dir *dir, unsigned number, uint32_t generation)
{
	char leaf[48];
	const char *prefix = "Slot ";
	memcpy(leaf, prefix, 5);
	leaf[5] = '0' + number;
	leaf[6] = 0;
	bool is_dir = false;
	bbfs_rc rc = bbg_dir_stat(dir, leaf, &is_dir);
	if (rc != BBFS_OK || !is_dir) return rc == BBFS_ERR ? BBG_UNKNOWN : BBG_HOLD;
	memcpy(leaf + 6, "/" BB_SLOT_OWNER, sizeof "/" BB_SLOT_OWNER);
	char *bytes = NULL;
	size_t len;
	rc = bbg_dir_slurp(dir, leaf, 4 + BBG_STRONG_MAX, &bytes, &len);
	if (rc == BBFS_ABSENT && number == BBP_FIRST_PLAYTHROUGH && generation == BBP_INITIAL_GENERATION)
		return BBG_OK;
	if (rc != BBFS_OK) return rc == BBFS_ERR ? BBG_UNKNOWN : BBG_HOLD;
	bool valid = len == 4 + g->strong_len && get32((const unsigned char *)bytes) == generation &&
		!memcmp(bytes + 4, g->strong, g->strong_len);
	free(bytes);
	return valid ? BBG_OK : BBG_HOLD;
}

bbg_result bb_slot_load(const bbg_game *game, bb_slot_manifest *out)
{
	if (!out) return BBG_FAILED;
	bbg_dir dir;
	char aside[BBG_PATH];
	bbg_result r = checked_load(game, &dir, aside, out);
	if (r != BBG_OK) *out = (bb_slot_manifest){0};
	return r;
}

/* The new Slots.ini staged (every allocation, its Backups parent included); bbg_install_file publishes it. */
static bbg_result stage(const bbg_game *game, const bbg_dir *dir, const bb_slot_manifest *manifest, char leaf[BBG_REL])
{
	bbfs_rc rc = bbfs_mkdir(BBP_PROGRESS_BACKUPS_DIR);
	if (rc == BBFS_EXISTS) {
		bool directory = false;
		rc = bbfs_stat(BBP_PROGRESS_BACKUPS_DIR, &directory, NULL);
		if (rc == BBFS_OK && !directory) return BBG_HOLD;
	}
	if (rc != BBFS_OK) return rc == BBFS_NOSPACE ? BBG_NO_SPACE : BBG_UNKNOWN;
	unsigned char wire[WIRE_BYTES];
	encode(wire, game, manifest);
	return bbg_stage_file(dir, BBP_SLOT_MANIFEST_NAME, wire, sizeof wire, leaf);
}

static bbg_result commit(const bbg_game *game, const bbg_dir *dir, const char *aside, bb_slot_manifest *manifest)
{
	char leaf[BBG_REL];
	bbg_result r = stage(game, dir, manifest, leaf);
	return r == BBG_OK ? bbg_install_file(dir, BBP_SLOT_MANIFEST_NAME, leaf, aside) : r;
}

/* A row's new record checked against the card and staged (leaf). An emptied row (Delete) is staged before its slot's
 * folder moves (moved: false), so a card without room refuses the Delete with the slot still whole; installing it
 * (bb_slot_install) only renames. */
static bbg_result stage_row(const bbg_game *game, bbg_dir *dir, unsigned number, uint32_t revision, uint32_t expected,
	const bb_slot_record *record, bool moved, bool importing, char leaf[BBG_REL])
{
	if (!record || (!record->generation && (!expected || record->seconds || record->name[0])) || !number || number > BBP_PLAYTHROUGH_COUNT ||
	    revision == UINT32_MAX || !valid_name(record->name)) return BBG_FAILED;
	bb_slot_manifest m;
	char aside[BBG_PATH];
	bbg_result r = checked_load(game, dir, aside, &m);
	if (r != BBG_OK) return r;
	if (m.revision != revision || m.slot[number - 1].generation != expected)
		return BBG_CHANGED;
	if (record->generation) {
		for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++)
			if (m.slot[i].generation == record->generation) return BBG_CHANGED;
		r = slot_owner(game, dir, number, record->generation);
		if (r != BBG_OK) return r;
	} else if (moved) {
		char slot[] = "Slot 0";
		slot[5] += number;
		if (bbg_dir_stat(dir, slot, NULL) != BBFS_ABSENT) return BBG_HOLD;
	}
	/* Resolve the fallback before a lower-numbered import can change it. */
	if (importing && !m.active) {
		unsigned prior = bb_slot_active(&m);
		m.active = m.slot[prior - 1].generation ? prior : number;
	}
	m.slot[number - 1] = *record;
	if (!record->generation && m.active == number) m.active = 0;   /* the Active slot deleted: none chosen now */
	if (m.last_generation < record->generation) m.last_generation = record->generation;
	m.revision++;
	return stage(game, dir, &m, leaf);
}

bbg_result bb_slot_stage(const bbg_game *game, unsigned number, uint32_t revision, uint32_t expected,
	const bb_slot_record *record, char *leaf)
{
	bbg_dir dir;
	return stage_row(game, &dir, number, revision, expected, record, false, false, leaf);
}

bbg_result bb_slot_install(const bbg_game *game, unsigned number, const char *leaf)
{
	bbg_dir dir;
	char aside[BBG_PATH], slot[] = "Slot 0";
	slot[5] += number;
	bbg_result r = open_game(game, &dir);
	if (r != BBG_OK) return r;
	if (bbg_dir_stat(&dir, slot, NULL) != BBFS_ABSENT) return BBG_HOLD;   /* only an emptied row, its folder moved */
	return aside_of(game, aside) ? bbg_install_file(&dir, BBP_SLOT_MANIFEST_NAME, leaf, aside) : BBG_FAILED;
}

/* Overlay publication after it has fenced and verified the new directory. */
bbg_result bb_slot_publish(const bbg_game *game, unsigned number, uint32_t revision, uint32_t expected, const bb_slot_record *record, bool importing)
{
	bbg_dir dir;
	char leaf[BBG_REL], aside[BBG_PATH];
	bbg_result r = stage_row(game, &dir, number, revision, expected, record, true, importing, leaf);
	if (r == BBG_OK && !aside_of(game, aside)) r = BBG_FAILED;
	return r == BBG_OK ? bbg_install_file(&dir, BBP_SLOT_MANIFEST_NAME, leaf, aside) : r;
}

bbg_result bb_slot_rename(const bbg_game *game, unsigned number, uint32_t generation,
	uint32_t revision, const char *name)
{
	if (!name || !valid_name(name) || !number || number > BBP_PLAYTHROUGH_COUNT || !generation)
		return BBG_FAILED;
	bbg_dir dir;
	bb_slot_manifest m;
	char aside[BBG_PATH];
	bbg_result r = checked_load(game, &dir, aside, &m);
	if (r != BBG_OK) return r;
	bb_slot_record *record = &m.slot[number - 1];
	if (m.revision != revision || record->generation != generation) return BBG_CHANGED;
	r = slot_owner(game, &dir, number, generation);
	if (r != BBG_OK || !strcmp(record->name, name)) return r;
	if (m.revision == UINT32_MAX) return BBG_FAILED;
	memset(record->name, 0, sizeof record->name);
	memcpy(record->name, name, strlen(name));
	m.revision++;
	return commit(game, &dir, aside, &m);
}

bbg_result bb_slot_select(const bbg_game *game, unsigned number, uint32_t generation, uint32_t revision)
{
	if (!number || number > BBP_PLAYTHROUGH_COUNT || !generation) return BBG_FAILED;
	bbg_dir dir;
	bb_slot_manifest m;
	char aside[BBG_PATH];
	bbg_result r = checked_load(game, &dir, aside, &m);
	if (r != BBG_OK) return r;
	if (m.revision != revision || m.slot[number - 1].generation != generation) return BBG_CHANGED;
	r = slot_owner(game, &dir, number, generation);
	if (r != BBG_OK || m.active == number) return r;   /* already Active: nothing written */
	if (m.revision == UINT32_MAX) return BBG_FAILED;
	m.active = number;
	m.revision++;
	return commit(game, &dir, aside, &m);
}

bbg_result bb_slot_load_published(const bbg_game *game, bb_slot_manifest *out)
{
	bbg_dir dir;
	bbg_result r = out ? open_game(game, &dir) : BBG_FAILED;
	if (r == BBG_OK) {
		int receipt = bbp_slot_receipt_state(game->game_dir);
		r = receipt != 1 ? (receipt < 0 ? BBG_HOLD : BBG_ABSENT) : read_file(game, &dir, out);
		if (r == BBG_ABSENT && receipt == 1) {   /* no Slots.ini: the implicit Slot 1, as bb_slot_load */
			*out = (bb_slot_manifest){.last_generation = BBP_INITIAL_GENERATION,
				.slot = {{.generation = BBP_INITIAL_GENERATION}}};
			r = BBG_OK;
		}
	}
	if (r != BBG_OK && out) *out = (bb_slot_manifest){0};
	return r;
}

/* A launch's look (BB_SLOT_PLAY): the published Slots.ini (a folder without one: the implicit Slot 1) and the slot's
 * folder and owner record. Nothing is written or finished here: slot work left pending (a journal, or a replacement
 * that left no Slots.ini) is BBG_BUSY until a slot action on the Save Slots screen finishes it. *number: 0 = the
 * Active slot; answered with its generation. */
/* The folder's slot work left pending, from one listing: a journal (or its stage, which recovery would publish), and
 * a manifest replacement or layout marker (bad only while no Slots.ini is in place). */
typedef struct { bool journal, manifest_work; } slot_work;
static bool work_visit(const char *name, bool is_dir, void *context)
{
	(void)is_dir;
	slot_work *w = context;
	if (!strncmp(name, BBP_SLOT_JOURNAL, sizeof(BBP_SLOT_JOURNAL) - 1)) w->journal = true;
	else if (!strcmp(name, BBP_SLOT_MANAGED) || (!strncmp(name, BBP_SLOT_MANIFEST_NAME ".", sizeof(BBP_SLOT_MANIFEST_NAME))))
		w->manifest_work = true;
	return !w->journal;
}

static bbg_result read_slot(const bbg_game *game, unsigned *number, uint32_t *generation, bb_slot_manifest *out, bool donor)
{
	bbg_dir dir;
	if (!game || !game->strong_len || game->strong_len > BBG_STRONG_MAX || !number || !generation || !out)
		return BBG_FAILED;
	if (!bbg_lease_valid(game->owner, game->lease)) return BBG_BUSY;
	if (bbg_open_dir(game, game->game_dir, &dir) != BBG_DIR_OURS) return BBG_UNKNOWN;
	int receipt = bbp_slot_receipt_state(game->game_dir);
	if (receipt != 1) return receipt < 0 ? BBG_HOLD : BBG_ABSENT;
	slot_work work = {false, false};
	if (bbfs_list(game->game_dir, work_visit, &work) != BBFS_OK) return BBG_UNKNOWN;
	if (work.journal) return BBG_BUSY;
	bbg_result r = read_file(game, &dir, out);
	if (r == BBG_ABSENT) {   /* the implicit Slot 1, unless a slot action left the folder without its Slots.ini */
		if (work.manifest_work) return BBG_BUSY;
		*out = (bb_slot_manifest){.last_generation = BBP_INITIAL_GENERATION,
			.slot = {{.generation = BBP_INITIAL_GENERATION}}};
		r = BBG_OK;
	}
	if (r != BBG_OK) return r;
	unsigned n = *number ? *number : bb_slot_active(out);
	if (n > BBP_PLAYTHROUGH_COUNT) return BBG_FAILED;
	if (!out->slot[n - 1].generation) {
		/* The Active lookup falls back to an empty row only after checking every generation. */
		if (!donor) return BBG_HOLD;
		*generation = 0;
		return BBG_OK;
	}
	r = slot_owner(game, &dir, n, out->slot[n - 1].generation);
	if (r == BBG_OK) *number = n, *generation = out->slot[n - 1].generation;
	return r;
}

bbg_result bb_slot_read(const bbg_game *game, unsigned *number, uint32_t *generation, bb_slot_manifest *out)
{
	return read_slot(game, number, generation, out, false);
}

bbg_result bb_slot_donor(const bbg_game *game, unsigned *number, uint32_t *generation)
{
	bb_slot_manifest m;
	if (!number) return BBG_FAILED;
	*number = 0;
	return read_slot(game, number, generation, &m, true);
}

bbg_result bb_slot_bind(const bbg_game *owner, const bbp_game *game, unsigned number, bbp_playthrough *out)
{
	if (!out) return BBG_FAILED;
	*out = (bbp_playthrough){0};
	if (!game || !number || number > BBP_PLAYTHROUGH_COUNT) return BBG_FAILED;
	if (!game->progress_dir) {
		if (number != BBP_FIRST_PLAYTHROUGH) return BBG_ABSENT;
		*out = (bbp_playthrough){game, number, 0};
		return BBG_OK;
	}
	if (!owner || !game->system || !*game->system ||
	    strcmp(owner->game_dir, game->progress_dir)) return BBG_FAILED;
	bbg_dir dir;
	char aside[BBG_PATH];
	bb_slot_manifest m;
	bbg_result r = checked_load(owner, &dir, aside, &m);
	if (r != BBG_OK) return r;
	uint32_t generation = m.slot[number - 1].generation;
	if (!generation) return BBG_ABSENT;
	r = slot_owner(owner, &dir, number, generation);
	if (r == BBG_OK) *out = (bbp_playthrough){game, number, generation};
	return r;
}
#endif
