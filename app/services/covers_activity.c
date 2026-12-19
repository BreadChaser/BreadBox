/* Progress published by cover lanes and read by the notebook and shelf. */
#include "covers_activity.h"
#include "covers_png.h"
#include "safefile.h"
#include "cold_code.h"
#include "ui_fit.h"

BB_MENU_CODE void covers_lane_transfer(cover_lane *lane, cover_job job, const lane_work *work)
{
	cover_transfer_state *transfer = &covers_core->transfers[lane->index];
	transfer->transfer_kind = BB_ART_NO_TRANSFER;
	transfer->transfer_title = NULL;
	if (job == JOB_COVER || job == JOB_SPINE_NET || job == JOB_FILL) {
		if (work->cache_only || !work->item) return;
		transfer->transfer_kind = job == JOB_SPINE_NET ? BB_ART_SPINE_TRANSFER : BB_ART_BOX_TRANSFER;
		transfer->transfer_game = job == JOB_FILL ? work->filled : work->game;
		transfer->transfer_title = work->record.title;
	} else if (job == JOB_MARK_NET && !work->cached_logo) {
		transfer->transfer_kind = BB_ART_SYSTEM_TRANSFER;
		transfer->transfer_game = -1;
		transfer->transfer_title = bb_systems[work->logo]->name;
	} else if (job == JOB_DATA_PACK) {
		transfer->transfer_kind = BB_ART_DATA_TRANSFER;
		transfer->transfer_game = -1;
	}
	__atomic_store_n(&transfer->transfer_bytes, 0, __ATOMIC_RELAXED);
}

BB_MENU_CODE bool covers_transfers(bb_art_transfer out[BB_COVER_TRANSFERS])
{
	if (!covers_core) {
		memset(out, 0, COVER_LANES * sizeof(*out));
		return true;
	}
	if (LightLock_TryLock(&covers_list_lock)) return false;
	for (int i = 0; i < COVER_LANES; i++) {
		const cover_transfer_state *transfer = &covers_core->transfers[i];
		u64 bytes = __atomic_load_n(&transfer->transfer_bytes, __ATOMIC_RELAXED);
		out[i] = (bb_art_transfer){.kind = transfer->transfer_kind, .game = transfer->transfer_game,
			.bytes = (unsigned)bytes, .size = (unsigned)(bytes >> 32)};
		if (transfer->transfer_title) ui_fit_copy(out[i].title, sizeof(out[i].title), transfer->transfer_title, sizeof(out[i].title) - 1);
	}
	LightLock_Unlock(&covers_list_lock);
	return true;
}

BB_MENU_CODE bool covers_selected_status(int game,bb_cover_status *status,int *percent,unsigned *ahead)
{
	if (covers_core && LightLock_TryLock(&covers_list_lock)) {
		if (covers_core->selected_progress.game != game) return false;
		*status = covers_core->selected_progress.status;
		*percent = covers_core->selected_progress.percent;
		*ahead = covers_core->selected_progress.ahead;
		return true;
	}
	*status = BB_COVER_READY;
	*percent = -1;
	*ahead = 0;
	if (!covers_core) return true;
	int selected = SLOTS;
	for (int i = 0; game >= 0 && i < SLOTS; i++) {
		const slot_t *slot = &covers_slots[i];
		if (slot->game != game || slot->cache_only || slot->shown) continue;
		if (slot->state == 4 && slot->confirmed_miss) *status = BB_COVER_NO_MATCH;
		if (slot->state == 1 || slot->state == 5) {
			*status = sw_nonet || __atomic_load_n(&covers_core->offline_now, __ATOMIC_RELAXED) ? BB_COVER_OFFLINE : BB_COVER_QUEUED;
			selected = i;
		}
		break;
	}
	for (int i = 0; *status == BB_COVER_QUEUED && i < COVER_LANES; i++) {
		const cover_transfer_state *transfer = &covers_core->transfers[i];
		if (transfer->transfer_kind != BB_ART_BOX_TRANSFER || transfer->transfer_game != game) continue;
		*status = BB_COVER_GETTING;
		u64 fraction = __atomic_load_n(&transfer->transfer_bytes, __ATOMIC_RELAXED);
		unsigned size = fraction >> 32, bytes = (unsigned)fraction;
		if (size && bytes <= size) *percent = (int)((uint64_t)bytes * 100 / size);
	}
	if (*status == BB_COVER_QUEUED) {
		const slot_t *target = &covers_slots[selected];
		u64 now = osGetTime();
		for (int i = 0; i < SLOTS; i++) {
			const slot_t *slot = &covers_slots[i];
			if (slot->state != 1 || slot->cache_only || slot->retry_at > now ||
			    covers_slot_stale(slot)) continue;
			if (slot->rank > target->rank || (slot->rank == target->rank && i >= selected)) continue;
			bool active = false;
			for (int j = 0; j < COVER_LANES; j++)
				active |= covers_core->transfers[j].transfer_kind == BB_ART_BOX_TRANSFER && covers_core->transfers[j].transfer_game == slot->game;
			if (!active) (*ahead)++;
		}
	}
	covers_core->selected_progress.game = game;
	covers_core->selected_progress.status = *status;
	covers_core->selected_progress.percent = *percent;
	covers_core->selected_progress.ahead = *ahead;
	LightLock_Unlock(&covers_list_lock);
	return true;
}

BB_MENU_CODE void covers_lane_clear_transfer(cover_lane *lane)
{
	covers_lock();
	covers_lane_transfer(lane, JOB_NONE, NULL);
	LightLock_Unlock(&covers_list_lock);
}

BB_MENU_CODE size_t write_transfer_progress(void *p, size_t sz, size_t n, void *ud)
{
	cover_file_t *m = ud;
	if (!m->len && m->lane) {
		curl_off_t size = 0;
		if (curl_easy_getinfo(m->easy, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &size) == CURLE_OK &&
		    size > 0 && (uint64_t)size <= m->limit)
			m->size = (unsigned)size;
	}
	size_t wrote = write_transfer_chunk(p, sz, n, ud);
	if (m->lane)
		__atomic_store_n(&covers_core->transfers[m->lane->index].transfer_bytes, (u64)m->size << 32 | m->len, __ATOMIC_RELAXED);
	return wrote;
}

BB_MENU_CODE u32 *covers_publish_downloaded_logo(u32 *px, const char *path, const char *tmp)
{
	if (px) {
		remove(path);
		if (rename(tmp, path)) {
			free(px);
			px = NULL;
		}
	}
	remove(tmp);
	return px;
}

BB_MENU_CODE u32 *covers_load_cached_logo(const bb_system_t *system, char *path, size_t cap, int *w, int *h)
{
	safe_sd_lag();
	u32 *px = covers_mark_decode(path, LOGO_MAX, w, h);
	if (!px) {
		snprintf(path, cap, BBP_LEGACY_LOGO_FMT, system->id);
		px = covers_mark_decode(path, LOGO_MAX, w, h);
	}
	return px;
}
