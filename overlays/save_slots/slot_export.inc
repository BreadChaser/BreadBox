/* The journal commits an export plan after all replacement files have been
 * read back. Each legacy pre-image moves aside before its replacement. */
#define EXPORT_INFO "Export.id"
#define EXPORT_NEW "New"
#define EXPORT_OLD "Previous"

typedef struct {
	uint64_t size, fnv;
	uint32_t crc, present;
} export_image;

typedef struct {
	char target[BBG_PATH];
	export_image before, after;
	uint32_t sum, reserved;
} export_item;
_Static_assert(offsetof(export_item, reserved) + sizeof(uint32_t) == sizeof(export_item), "explicit disk padding");

typedef struct {
	const transaction *tx;
	char folder[BBG_PATH];
} export_job;

static bool safe_leaf(const char *leaf)
{
	if (!leaf || !*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..")) return false;
	for (const unsigned char *p = (const unsigned char *)leaf; *p; p++)
		if (*p < 32 || strchr("/\\:*?\"<>|", *p)) return false;
	return true;
}

static bool legacy_target(const transaction *tx, const char *target)
{
	if (!target) return false;
	const char *leaf;
	if (!strncmp(target, BBP_SAVES_DIR "/", sizeof(BBP_SAVES_DIR)))
		leaf = target + sizeof(BBP_SAVES_DIR);
	else if (!strncmp(target, BBP_STATES_DIR "/", sizeof(BBP_STATES_DIR)))
		leaf = target + sizeof(BBP_STATES_DIR);
	else return false;
	const char *system = tx->req->game->system;
	const char *slash = strchr(leaf, '/');
	if (slash) {
		if ((size_t)(slash - leaf) != strlen(system) || strncmp(leaf, system, slash - leaf)) return false;
		leaf = slash + 1;
	} else if (strcmp(system, "ps1")) return false;
	return safe_leaf(leaf) && strncasecmp(leaf, "pcsx-card", 9);
}

static bool by_number(const transaction *tx, const char *base, const char *dir, unsigned i, char out[BBG_PATH])
{
	int n = tx->io->format(out, BBG_PATH, "%s/%s/%u", base, dir, i);
	return n > 0 && n < BBG_PATH;
}

static bbg_result image_at(const transaction *tx, const char *path, export_image *out)
{
	*out = (export_image){0};
	bbfs_rc rc = tx->io->stat(path, NULL, NULL);
	if (rc == BBFS_ABSENT) return BBG_OK;
	if (rc != BBFS_OK) return result(rc);
	rc = tx->io->hash(path, &out->size, &out->crc, &out->fnv);
	if (rc != BBFS_OK) return result(rc);
	out->present = 1;
	return BBG_OK;
}

static bool same_image(const export_image *a, const export_image *b)
{
	return a->present == b->present && a->size == b->size && a->crc == b->crc && a->fnv == b->fnv;
}

static uint32_t export_sum(const transaction *tx, const export_item *item)
{
	uint32_t crc;
	uint64_t fnv;
	tx->io->hash_mem(item, offsetof(export_item, sum), &crc, &fnv);
	return crc;
}

static bbg_result export_item_load(const export_job *job, unsigned index, export_item *item)
{
	const transaction *tx = job->tx;
	char leaf[24], *raw;
	tx->io->format(leaf, sizeof leaf, "Item-%u", index);
	bbg_dir dir = inspect_dir(job->folder);
	size_t len;
	bbfs_rc rc = tx->io->slurp(&dir, leaf, sizeof *item, &raw, &len);
	if (rc == BBFS_ABSENT) return BBG_ABSENT;
	if (rc != BBFS_OK) return result(rc);
	if (len == sizeof *item) memcpy(item, raw, len);
	tx->io->free(raw);
	if (len != sizeof *item || !memchr(item->target, 0, sizeof item->target) ||
	    !legacy_target(tx, item->target) || item->sum != export_sum(tx, item)) return BBG_HOLD;
	return BBG_OK;
}

static bbg_result fenced_rename(const transaction *tx, const char *from, const char *to)
{
	bbfs_rc rc = tx->io->rename(from, to);
	if (rc != BBFS_OK) return result(rc);
	return tx->io->fence() ? BBG_OK : BBG_UNKNOWN;
}

/* target has already been checked by legacy_target. Only the legacy
 * family root and its optional system directory may be created here. */
static bbg_result make_export_parent(const transaction *tx, const char *target)
{
	const char *root = !strncmp(target, BBP_SAVES_DIR "/", sizeof(BBP_SAVES_DIR)) ?
		BBP_SAVES_DIR : BBP_STATES_DIR;
	bbfs_rc rc = make_directory(tx, root);
	if (rc != BBFS_OK) return result(rc);
	const char *slash = strrchr(target, '/');
	if (slash == target + strlen(root)) return BBG_OK;
	char parent[BBG_PATH];
	size_t len = (size_t)(slash - target);
	memcpy(parent, target, len);
	parent[len] = 0;
	return result(make_directory(tx, parent));
}

static bbg_result apply_export(const export_job *job, unsigned index, const export_item *item)
{
	const transaction *tx = job->tx;
	char staged[BBG_PATH], old[BBG_PATH];
	if (!by_number(tx, job->folder, EXPORT_NEW, index, staged) ||
	    !by_number(tx, job->folder, EXPORT_OLD, index, old)) return BBG_FAILED;
	export_image current, saved, replacement;
	bbg_result r = image_at(tx, item->target, &current);
	if (r == BBG_OK) r = image_at(tx, old, &saved);
	if (r == BBG_OK) r = image_at(tx, staged, &replacement);
	if (r != BBG_OK) return r;
	if (same_image(&current, &item->after) && !replacement.present && same_image(&saved, &item->before))
		return BBG_OK;

	if (!same_image(&replacement, &item->after)) return BBG_HOLD;
	if (saved.present) {
		if (!same_image(&saved, &item->before) || current.present) return BBG_HOLD;
	} else if (!same_image(&current, &item->before)) return BBG_HOLD;

	if (current.present) {
		r = fenced_rename(tx, item->target, old);
		if (r != BBG_OK) return r;
	}
	if (!replacement.present) return BBG_OK;
	r = make_export_parent(tx, item->target);
	/* The rename is only durable after both parent names are durable. */
	if (r == BBG_OK && !tx->io->fence()) r = BBG_UNKNOWN;
	return r == BBG_OK ? fenced_rename(tx, staged, item->target) : r;
}

static bool export_archive(const transaction *tx, uint32_t id, char out[BBG_PATH])
{
	int n = tx->io->format(out, BBG_PATH, "%s/Export-%lu", tx->req->owner->backup_dir, (unsigned long)id);
	return n > 0 && n < BBG_PATH;
}

static bbg_result export_receipt(const export_job *job, install_note *receipt)
{
	bbg_dir dir = inspect_dir(job->folder);
	return read_record(job->tx, &dir, EXPORT_INFO, receipt);
}

static bbg_result finish_export(const transaction *tx, const install_note *note)
{
	char archive[BBG_PATH];
	if (!export_archive(tx, note->export_id, archive)) return BBG_FAILED;
	export_job job = {.tx = tx};
	strcpy(job.folder, tx->stage);
	bbfs_rc saved = tx->io->stat(archive, NULL, NULL);
	if (saved != BBFS_OK && saved != BBFS_ABSENT) return result(saved);
	if (saved == BBFS_OK) strcpy(job.folder, archive);
	install_note receipt;
	bbg_result r = export_receipt(&job, &receipt);
	if (r != BBG_OK || memcmp(note, &receipt, sizeof receipt)) return BBG_HOLD;
	if (saved == BBFS_ABSENT) {
		for (unsigned i = 0; i < note->export_count; i++) {
			export_item item;
			r = export_item_load(&job, i, &item);
			if (r == BBG_ABSENT) return BBG_HOLD;
			if (r != BBG_OK) return r;
			r = apply_export(&job, i, &item);
			if (r != BBG_OK) return r;
		}
		r = fenced_rename(tx, tx->stage, archive);
		if (r != BBG_OK) return r;
	}
	tx->req->export_id = note->export_id;
	return end_operation(tx);
}

static bbg_result prepare_export_file(const export_job *job, const char *source, unsigned i, uint64_t *space)
{
	const transaction *tx = job->tx;
	const bb_slot_export_file *file = &tx->req->export_files[i];
	export_item item = {0};
	if (!legacy_target(tx, file->legacy_path) || strlen(file->legacy_path) >= sizeof item.target)
		return BBG_FAILED;
	for (unsigned j = 0; j < i; j++)
		if (!strcasecmp(tx->req->export_files[j].legacy_path, file->legacy_path)) return BBG_FAILED;
	strcpy(item.target, file->legacy_path);
	bbg_result r = image_at(tx, item.target, &item.before);
	if (r != BBG_OK) return r;
	if (file->source_leaf) {
		char from[BBG_PATH], to[BBG_PATH];
		if (!safe_leaf(file->source_leaf) || !join(tx, from, source, file->source_leaf) ||
		    !by_number(tx, tx->stage, EXPORT_NEW, i, to)) return BBG_FAILED;
		r = image_at(tx, from, &item.after);
		if (r != BBG_OK || !item.after.present) return r == BBG_OK ? BBG_CHANGED : r;
		if (item.after.size > *space) return BBG_NO_SPACE;
		*space -= item.after.size;
		export_image written = {.present = 1};
		bbfs_rc rc = tx->io->put(to, from, NULL, 0, &written.size, &written.crc, &written.fnv);
		if (rc != BBFS_OK) return result(rc);
		if (!same_image(&written, &item.after)) return BBG_CHANGED;
	}
	char leaf[24], path[BBG_PATH];
	tx->io->format(leaf, sizeof leaf, "Item-%u", i);
	if (!join(tx, path, tx->stage, leaf)) return BBG_FAILED;
	item.sum = export_sum(tx, &item);
	uint64_t len, hash;
	uint32_t crc;
	return result(tx->io->put(path, NULL, &item, sizeof item, &len, &crc, &hash));
}

static bbg_result begin_export(const transaction *tx, const bb_slot_manifest *m)
{
	const bb_slot_request *req = tx->req;
	if (!req->confirmed || !req->export_files || !req->export_count || req->export_count > EXPORT_LIMIT ||
	    !req->target || req->target > BBP_PLAYTHROUGH_COUNT || req->revision == UINT32_MAX) return BBG_FAILED;
	if (req->revision != m->revision || m->slot[req->target - 1].generation != req->generation) return BBG_CHANGED;
	bbp_playthrough ref;
	bbg_result r = bb_slot_bind(req->owner, req->game, req->target, &ref);
	if (r != BBG_OK) return r;
	uint32_t id = m->last_generation;
	r = generation_record(tx, &id, false);
	if (r != BBG_OK) return r;
	if (id == UINT32_MAX) return BBG_FAILED;
	id++;
	char source[BBG_PATH], path[BBG_PATH];
	if (!slot_path(tx, BBP_STATE_BASE, ref.number, ref.generation, source) ||
	    !export_archive(tx, id, path)) return BBG_FAILED;
	if (tx->io->stat(path, NULL, NULL) != BBFS_ABSENT) return BBG_HOLD;
	uint64_t space = tx->io->space(req->owner->game_dir);
	if (space < COPY_RESERVE) return BBG_NO_SPACE;
	space -= COPY_RESERVE;
	if (!join(tx, path, tx->stage, EXPORT_NEW)) return BBG_FAILED;
	bbfs_rc rc = tx->io->mkdir(tx->stage);
	if (rc == BBFS_OK) rc = tx->io->mkdir(path);
	if (rc != BBFS_OK) return cancel_stage(tx, result(rc));
	if (!join(tx, path, tx->stage, EXPORT_OLD)) return cancel_stage(tx, BBG_FAILED);
	rc = tx->io->mkdir(path);
	if (rc != BBFS_OK) return cancel_stage(tx, result(rc));
	install_note note = {.action = BB_SLOT_EXPORT, .magic = JOURNAL_MAGIC, .revision = m->revision,
		.target = ref.number, .record = m->slot[ref.number - 1], .export_id = id, .export_count = req->export_count};
	note.checksum = checksum(&note);
	export_job job = {.tx = tx};
	for (unsigned i = 0; i < req->export_count; i++) {
		r = prepare_export_file(&job, source, i, &space);
		if (r != BBG_OK) return cancel_stage(tx, r);
	}
	bbg_dir stage = inspect_dir(tx->stage);
	r = bb_slot_replace(&stage, EXPORT_INFO, &note, sizeof note, tx->aside);
	if (r != BBG_OK) return cancel_stage(tx, r);
	r = generation_record(tx, &id, true);
	if (r != BBG_OK) return cancel_stage(tx, r);
	if (!tx->io->fence()) return cancel_stage(tx, BBG_UNKNOWN);
	r = bb_slot_replace(&tx->root, JOURNAL, &note, sizeof note, tx->aside);
	return r == BBG_OK ? finish(tx, &note) : r;
}

static bbg_result compare_export(const transaction *tx, const bb_slot_manifest *m)
{
	if (!tx->req->export_id) return BBG_FAILED;
	export_job job = {.tx = tx};
	if (!export_archive(tx, tx->req->export_id, job.folder)) return BBG_FAILED;
	install_note receipt;
	bbg_result r = export_receipt(&job, &receipt);
	if (r != BBG_OK) return r;
	if (receipt.action != BB_SLOT_EXPORT || receipt.export_id != tx->req->export_id) return BBG_HOLD;
	tx->req->generation = receipt.record.generation;
	tx->req->revision = m->revision;
	tx->req->target = 0;
	for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++)
		if (m->slot[i].generation == receipt.record.generation) tx->req->target = i + 1;
	for (unsigned i = 0; i < receipt.export_count; i++) {
		export_item item;
		r = export_item_load(&job, i, &item);
		if (r == BBG_ABSENT) return BBG_HOLD;
		if (r != BBG_OK) return r;
		export_image now;
		r = image_at(tx, item.target, &now);
		if (r != BBG_OK) return r;
		if (!same_image(&now, &item.after)) return BBG_CHANGED;
	}
	return BBG_OK;
}
