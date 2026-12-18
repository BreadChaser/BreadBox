/* Legacy cover cache readers and cooperative background storage migration
 * compiled into the cover worker (resident.bbm on 3DS, direct on host). */

// The 128x128 RGBA8 cache of versions before this one (.bin, 64 KiB).
static bool read_legacy(const char *path, cover_t *c)
{
	const int n = COVER_LEGACY_SIZE * COVER_LEGACY_SIZE;
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	u32 *px = malloc(n * 4);
	bool ok = px && fread(px, 4, n, f) == (size_t)n;
	fclose(f);
	if (ok) {
		for (int i = 0; i < n; i++) {   // flatten like the decoder does
			u32 a = px[i] & 255;
			if (a == 255) continue;
			u32 r = ((px[i] >> 24) * a + COVER_BG_R * (255 - a) + 127) / 255;
			u32 g = ((px[i] >> 16 & 255) * a + COVER_BG_G * (255 - a) + 127) / 255;
			u32 b = ((px[i] >> 8 & 255) * a + COVER_BG_B * (255 - a) + 127) / 255;
			px[i] = r << 24 | g << 16 | b << 8 | 255;
		}
		ok = pack_cover(px, COVER_LEGACY_SIZE, COVER_LEGACY_SIZE, c);
	}
	free(px);
	return ok;
}

static bool read_cv2_or_legacy(const char *key, const char *path, cover_t *c)
{
	if (read_cv2(path, c))
		return true;
	if (!bbp_storage_migration_pending())
		return false;
	char legacy[PATH_LEN];
	covers_legacy_path(key, ".cv2", legacy, sizeof(legacy));
	return read_cv2(legacy, c) || read_cv2(path, c);
}

static bool storage_migrate_due(void)
{
	return !covers_core->storage_migrate_tried && bbp_storage_migration_pending();
}

static bool storage_migrate_stop(void)
{
	if (covers_paused || covers_quit || __atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE))
		return true;
	svcSleepThread(g_new3ds ? 1000000LL : 8000000LL);
	return covers_paused || covers_quit || __atomic_load_n(&covers_core->priming, __ATOMIC_ACQUIRE);
}

static void covers_storage_migrate_work(void)
{
	u64 t0 = osGetTime();
	bb_storage_result res = bbp_storage_finish_background(storage_migrate_stop);
	if (res == BB_STORAGE_PAUSED)
		return;
	covers_lock();
	covers_core->storage_migrate_tried = true;
	if (res == BB_STORAGE_DONE)
		__atomic_store_n(&covers_core->spine_card_state.listed, false, __ATOMIC_RELEASE);
	LightLock_Unlock(&covers_list_lock);
	log_printf("storage: background cache migration %s in %llums\n",
		res == BB_STORAGE_DONE ? "done" : "deferred",
		(unsigned long long)(osGetTime() - t0));
}
