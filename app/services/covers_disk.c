#include "covers_internal.h"
#include "cold_code.h"
#ifdef __3DS__
BB_MENU_OBJECT_TEXT_CONST;
#endif

// A git symlink comes over raw.githubusercontent.com as a few bytes of text: the target's file name.
// true: the file is such a name (no folders, no markup); *out is the name without ".png".
bool covers_link_target(const char *path, char *out, size_t cap)
{
	char b[300];
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	size_t n = fread(b, 1, sizeof(b) - 1, f);
	bool complete = n < sizeof(b) - 1 && feof(f) && !ferror(f);
	fclose(f);
	if (!complete) return false;
	while (n && (b[n - 1] == '\n' || b[n - 1] == '\r' || b[n - 1] == ' ')) n--;
	b[n] = 0;
	if (n < 5 || n >= cap + 4 || strcmp(b + n - 4, ".png") || strstr(b, "..")) return false;
	for (size_t i = 0; i < n; i++)
		if ((unsigned char)b[i] < 0x20 || strchr("/\\<>:*?\"|", b[i])) return false;
	b[n - 4] = 0;
	snprintf(out, cap, "%s", b);
	return true;
}

static void sd_model(size_t bytes)
{
	if (covers_sd_ms)
		svcSleepThread((long long)covers_sd_ms * 1000000LL * bytes / COVER_PACK_BYTES);
}

// A cover's small copy, made from the finished cover. replace: the cover
// changed (a download, the player's PNG); else only if there is none yet.
static int cmp_u64(const void *a, const void *b)
{
	u64 x = *(const u64 *)a, y = *(const u64 *)b;
	return x < y ? -1 : x > y;
}

static u64 own_png_hash_ci(const char *s)
{
	u64 h = 1469598103934665603ull;
	for (; *s; s++) {
		unsigned char c = (unsigned char)*s;
		if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
		h = (h ^ c) * 1099511628211ull;
	}
	return h;
}

static bool own_png_list_push(u64 **list, int *n, int *cap, u64 h)
{
	if (*n == *cap) {
		int next = *cap ? *cap * 2 : 32;
		u64 *m = realloc(*list, (size_t)next * sizeof(*m));
		if (!m) return false;
		*list = m;
		*cap = next;
	}
	(*list)[(*n)++] = h;
	return true;
}

void own_png_dirs_clear_locked(void)
{
	if (!covers_core) return;
	for (int i = 0; i < OWN_PNG_DIR_CACHE; i++) {
		free(covers_core->own_png_dirs[i].stems);
		covers_core->own_png_dirs[i] = (own_png_dir_t){ 0 };
	}
	covers_core->own_png_dir_gen++;
}

// Which games have a PNG of the player's own: one look at Covers/ and each
// system's Covers/<sys>/ folder instead of a failed lookup for every cover
// (a SELECT rescan looks again).
void own_pngs_scan(void)
{
	u64 *list = NULL;
	int n = 0, cap = 0;
	bool alloc_ok = true;
	DIR *d = opendir(COVER_DIR);
	struct dirent *e;
	while (d && alloc_ok && (e = readdir(d))) {
		// a big folder takes seconds on the Old 3DS: the menu never waits for it
		// (covers_stop_wait); looked at again when the worker goes on
		if (covers_paused || covers_quit) {
			closedir(d);
			free(list);
			return;
		}
		size_t len = strlen(e->d_name);
		if (len >= 5 && !strcasecmp(e->d_name + len - 4, ".png")) {
			char name[256];
			snprintf(name, sizeof(name), "%.*s", (int)(len - 4), e->d_name);
			if (!own_png_list_push(&list, &n, &cap, own_png_hash_ci(name)))
				alloc_ok = false;
			continue;
		}
		if (e->d_name[0] == '.' || len >= 16)
			continue;
		char lower[16];
		for (size_t i = 0; i <= len; i++) {
			char c = e->d_name[i];
			lower[i] = (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
		}
		if (!bb_system_by_id(lower))
			continue;
		char sub[PATH_LEN];
		if (!fs_path_join(sub, sizeof(sub), COVER_DIR, e->d_name))
			continue;
		DIR *sd = opendir(sub);
		struct dirent *se;
		while (sd && alloc_ok && (se = readdir(sd))) {
			if (covers_paused || covers_quit) {
				closedir(sd);
				closedir(d);
				free(list);
				return;
			}
			size_t slen = strlen(se->d_name);
			if (slen < 5 || strcasecmp(se->d_name + slen - 4, ".png"))
				continue;
			char name[280];
			snprintf(name, sizeof(name), "%s/%.*s", lower, (int)(slen - 4), se->d_name);
			if (!own_png_list_push(&list, &n, &cap, own_png_hash_ci(name)))
				alloc_ok = false;
		}
		if (sd) closedir(sd);
	}
	if (d) closedir(d);
	if (n > 1)
		qsort(list, (size_t)n, sizeof(*list), cmp_u64);
	covers_lock();
	own_png_dirs_clear_locked();
	free(covers_own_pngs);
	covers_own_pngs = list;
	covers_nown_pngs = n;
	covers_own_pngs_ok = d != NULL && alloc_ok;
	LightLock_Unlock(&covers_list_lock);
}

// false: the player has no PNG for this game in Covers/ or Covers/<sys>/ (true: there may be one)
bool own_png_maybe(const char *key)
{
	char name[256], full[280];
	const char *slash = strchr(key, '/');
	u64 h;
	if (slash && (size_t)(slash - key) < 16) {
		char id[16];
		snprintf(id, sizeof(id), "%.*s", (int)(slash - key), key);
		if (bb_system_by_id(id)) {
			const char *stem = slash + 1;
			if (stem[0] >= '0' && stem[0] <= '9' && stem[1] == '/')
				stem += 2;
			covers_thumb_name(stem, name, sizeof(name));
			snprintf(full, sizeof(full), "%s/%s", id, name);
			h = own_png_hash_ci(full);
		} else {
			covers_thumb_name(key, name, sizeof(name));
			h = own_png_hash_ci(name);
		}
	} else {
		covers_thumb_name(key, name, sizeof(name));
		h = own_png_hash_ci(name);
	}
	covers_lock();
	bool maybe = !covers_own_pngs_ok || covers_slow ||
	             (covers_own_pngs && bsearch(&h, covers_own_pngs, (size_t)covers_nown_pngs, sizeof(*covers_own_pngs), cmp_u64));
	LightLock_Unlock(&covers_list_lock);
	return maybe;
}

// Bounded per-directory PNG cache for ROM-adjacent folders (<rom_dir>/ and <rom_dir>/covers/).
// Scans each unique folder at most once until own_pngs_scan() / rescan / library change.
static bool own_png_dir_maybe(const char *dir, const char *stem)
{
	if (!dir || !dir[0] || !stem || !stem[0] || !covers_core || covers_slow)
		return true;
	u64 dh = covers_name_hash(dir);
	u64 sh = own_png_hash_ci(stem);
	covers_lock();
	for (int i = 0; i < OWN_PNG_DIR_CACHE; i++) {
		own_png_dir_t *e = &covers_core->own_png_dirs[i];
		if (e->valid && e->dir_hash == dh) {
			e->used = ++covers_core->own_png_dir_clock;
			bool hit = e->n > 0 && e->stems && bsearch(&sh, e->stems, (size_t)e->n, sizeof(u64), cmp_u64) != NULL;
			LightLock_Unlock(&covers_list_lock);
			return hit;
		}
	}
	u32 gen = covers_core->own_png_dir_gen;
	LightLock_Unlock(&covers_list_lock);

	u64 *list = NULL;
	int n = 0, cap = 0;
	bool alloc_ok = true;
	DIR *d = opendir(dir);
	struct dirent *de;
	while (d && alloc_ok && (de = readdir(d))) {
		if (covers_paused || covers_quit) {
			closedir(d);
			free(list);
			return true;
		}
		size_t len = strlen(de->d_name);
		if (len < 5 || strcasecmp(de->d_name + len - 4, ".png"))
			continue;
		char base[256];
		snprintf(base, sizeof(base), "%.*s", (int)(len - 4), de->d_name);
		if (!own_png_list_push(&list, &n, &cap, own_png_hash_ci(base)))
			alloc_ok = false;
	}
	if (d) closedir(d);
	if (!alloc_ok) {
		free(list);
		return true;
	}
	if (n > 1)
		qsort(list, (size_t)n, sizeof(*list), cmp_u64);
	bool hit = n > 0 && bsearch(&sh, list, (size_t)n, sizeof(u64), cmp_u64) != NULL;

	covers_lock();
	if (covers_paused || covers_quit || !covers_core || covers_core->own_png_dir_gen != gen) {
		LightLock_Unlock(&covers_list_lock);
		free(list);
		return hit;
	}
	own_png_dir_t *slot = NULL;
	for (int i = 0; i < OWN_PNG_DIR_CACHE; i++) {
		own_png_dir_t *e = &covers_core->own_png_dirs[i];
		if (e->valid && e->dir_hash == dh) {
			e->used = ++covers_core->own_png_dir_clock;
			hit = e->n > 0 && e->stems && bsearch(&sh, e->stems, (size_t)e->n, sizeof(u64), cmp_u64) != NULL;
			LightLock_Unlock(&covers_list_lock);
			free(list);
			return hit;
		}
		if (!slot || (!e->valid && slot->valid) || (e->valid && slot->valid && e->used < slot->used))
			slot = e;
	}
	free(slot->stems);
	*slot = (own_png_dir_t){
		.dir_hash = dh,
		.stems = list,
		.n = n,
		.used = ++covers_core->own_png_dir_clock,
		.valid = true,
	};
	LightLock_Unlock(&covers_list_lock);
	return hit;
}

// Resolve a candidate player-supplied PNG path without stat() probes when folder scans show none exist.
bool own_png_find(const char *key, const char *rom_path, char *own, size_t cap)
{
	if (!own || !cap) return false;
	own[0] = 0;
	if (strchr(key, '/') && rom_path && rom_path[0]) {
		char dir[PATH_LEN], covers_dir[PATH_LEN], stem[256], file[264], cand[PATH_LEN];
		const char *slash = strrchr(rom_path, '/');
		const char *base = slash ? slash + 1 : rom_path;
		snprintf(stem, sizeof(stem), "%.255s", base);
		char *dot = strrchr(stem, '.');
		if (dot) *dot = 0;
		if (stem[0] && snprintf(file, sizeof(file), "%s.png", stem) < (int)sizeof(file)) {
			bool have_covers_dir = false;
			if (!slash) {
				snprintf(dir, sizeof(dir), ".");
				snprintf(covers_dir, sizeof(covers_dir), "covers");
				have_covers_dir = true;
			} else if (bbp_root_slash(rom_path, slash)) {
				size_t dlen = (size_t)(slash - rom_path) + 1;
				if (dlen < sizeof(dir)) {
					memcpy(dir, rom_path, dlen);
					dir[dlen] = 0;
					have_covers_dir = fs_path_join(covers_dir, sizeof(covers_dir), dir, "covers");
				} else {
					dir[0] = 0;
				}
			} else {
				size_t dlen = (size_t)(slash - rom_path);
				if (dlen < sizeof(dir)) {
					memcpy(dir, rom_path, dlen);
					dir[dlen] = 0;
					have_covers_dir = fs_path_join(covers_dir, sizeof(covers_dir), dir, "covers");
				} else {
					dir[0] = 0;
				}
			}
			struct stat st;
			if (dir[0] && own_png_dir_maybe(dir, stem)) {
				bool ok = !slash ? (snprintf(cand, sizeof(cand), "%s", file) < (int)sizeof(cand))
				                 : fs_path_join(cand, sizeof(cand), dir, file);
				if (ok && !stat(cand, &st) && S_ISREG(st.st_mode)) {
					snprintf(own, cap, "%s", cand);
					return true;
				}
			}
			if (have_covers_dir && own_png_dir_maybe(covers_dir, stem) &&
			    fs_path_join(cand, sizeof(cand), covers_dir, file) &&
			    !stat(cand, &st) && S_ISREG(st.st_mode)) {
				snprintf(own, cap, "%s", cand);
				return true;
			}
		}
	}
	if (!own_png_maybe(key))
		return false;
	covers_legacy_path(key, ".png", own, cap);
	return own[0] != 0;
}

// Read covers/thumbs.pk (worker). false: stopped by a pause, try again later.
bool thumbs_load(void)
{
	u64 t0 = osGetTime();
	safe_recover(THUMB_FILE);
	FILE *f = fopen(THUMB_FILE, "rb");
	char *vbuf = f ? malloc(32 * 1024) : NULL;   // 32 KB SD requests, not stdio's 1 KB
	if (vbuf) setvbuf(f, vbuf, _IOFBF, 32 * 1024);
	thumb_head_t head;
	bool ok = f && fread(&head, sizeof(head), 1, f) == 1 && head.magic == THUMB_MAGIC &&
	          head.bytes == COVER_THUMB_BYTES && head.count <= 8192;
	int count = ok ? (int)head.count : 0;
	for (int i = 0; i < count; i++, i % 4 ? (void)0 : safe_sd_lag()) {   // test builds: a 32 KB card request
		if (covers_quit || covers_paused) {
			fclose(f);
			free(vbuf);
			covers_thumbs_free();
			return false;
		}
		thumb_t *t = malloc(sizeof(*t));
		if (!t || fread(t, sizeof(*t), 1, f) != 1 || !t->w || t->w > COVER_TEX || !t->h || t->h > COVER_TEX) {
			free(t);
			log_printf("covers: %s damaged (%d of %d), remade\n", THUMB_FILE, i, count);
			break;
		}
		covers_lock();
		if (!covers_thumb_insert(t)) free(t);
		LightLock_Unlock(&covers_list_lock);
	}
	if (f) fclose(f);
	free(vbuf);
	sd_model((size_t)covers_nthumbs * sizeof(thumb_t));
	covers_lock();
	int loaded = covers_nthumbs;
	covers_thumbs_loaded = true;
	covers_thumbs_dirty = loaded != count;   // damaged or missing: write it again
	covers_thumbs_dirty_at = 0;
	LightLock_Unlock(&covers_list_lock);
	unsigned elapsed = (unsigned)(osGetTime() - t0);
	__atomic_store_n(&covers_thumb_load_ms, elapsed, __ATOMIC_RELAXED);
	log_printf("covers: %d small covers in %ums\n", loaded, elapsed);
	return true;
}

// One record of covers/thumbs.pk by its key (the file is written in key order: a search of a few reads, not the whole
// file). NULL: not there, or the file is missing or damaged.
static thumb_t *thumb_lookup(u64 key)
{
	FILE *f = fopen(THUMB_FILE, "rb");
	if (!f) return NULL;
	thumb_head_t head;
	thumb_t *t = NULL;
	if (fread(&head, sizeof(head), 1, f) == 1 && head.magic == THUMB_MAGIC && head.bytes == COVER_THUMB_BYTES &&
	    head.count <= 8192) {
		long lo = 0, hi = (long)head.count - 1;
		while (lo <= hi && !covers_quit && !covers_paused) {
			long mid = lo + (hi - lo) / 2;
			u64 at = 0;
			safe_sd_lag();   // test builds: one card request
			if (fseek(f, (long)sizeof(head) + mid * (long)sizeof(thumb_t), SEEK_SET) || fread(&at, sizeof(at), 1, f) != 1) break;
			if (at < key) lo = mid + 1;
			else if (at > key) hi = mid - 1;
			else {
				t = malloc(sizeof(*t));
				if (t && (fseek(f, (long)sizeof(head) + mid * (long)sizeof(thumb_t), SEEK_SET) || fread(t, sizeof(*t), 1, f) != 1 ||
				          t->key != key || !t->w || t->w > COVER_TEX || !t->h || t->h > COVER_TEX)) {
					free(t);
					t = NULL;
				}
				break;
			}
		}
	}
	fclose(f);
	return t;
}

// A claimed JOB_COLOR_ONE: a waiting return's visible spine has no colour; its one small cover, if the file has it.
void color_one_read(int want)
{
	covers_lock();
	int game = covers_core->color_want[want].game;
	u64 h = 0;
	bool look = covers_key_hash(game, &h) && !covers_thumbs_loaded && covers_thumb_find(h) < 0;
	LightLock_Unlock(&covers_list_lock);
	thumb_t *t = look ? thumb_lookup(h) : NULL;
	covers_lock();
	if (t && !covers_thumb_insert(t)) free(t);
	// a pause in the middle is not "no small cover": asked again after it
	covers_core->color_want[want].state = !t && look && (covers_paused || covers_quit) ? 1 : 3;
	LightLock_Unlock(&covers_list_lock);
}

// Write covers/thumbs.pk next to the old one, then put it in place (worker).
// A pause throws the new file away; it is written again later.
void thumbs_save(void)
{
	u64 t0 = osGetTime();
	covers_lock();
	int count = covers_nthumbs;
	covers_thumbs_dirty = false;
	LightLock_Unlock(&covers_list_lock);
	FILE *f = safe_begin(THUMB_FILE);
	char *vbuf = f ? malloc(32 * 1024) : NULL;   // 32 KB SD writes, not stdio's 1 KB
	if (vbuf) setvbuf(f, vbuf, _IOFBF, 32 * 1024);
	thumb_head_t head = { THUMB_MAGIC, count, COVER_THUMB_BYTES, 0 };
	bool ok = f && fwrite(&head, sizeof(head), 1, f) == 1;
	for (int i = 0; ok && i < count; i++) {
		if (covers_quit || covers_paused) {
			ok = false;
			break;
		}
		// records only ever get added or replaced, never removed, while the
		// library is open: index i is still a whole record
		covers_lock();
		thumb_t rec = *covers_thumbs[i < covers_nthumbs ? i : covers_nthumbs - 1];
		LightLock_Unlock(&covers_list_lock);
		ok = fwrite(&rec, sizeof(rec), 1, f) == 1;
	}
	if (f) ok = safe_finish(f, THUMB_FILE, ok);
	free(vbuf);
	if (!ok) {
		covers_lock();
		covers_thumbs_dirty = true;
		LightLock_Unlock(&covers_list_lock);
	}
	unsigned elapsed = (unsigned)(osGetTime() - t0);
	__atomic_store_n(&covers_thumb_save_ms, elapsed, __ATOMIC_RELAXED);
	log_printf("covers: %d small covers %s in %ums\n", count, ok ? "saved" : "not saved", elapsed);
}

// ---------------------------------------------------------------- decode

u32 *decode_png(const void *data, size_t size, const char *file, int *w, int *h)
{
	return covers_png_decode(data, size, file, COVER_TEX, w, h);
}

// RGBA8 picture -> a finished cover (consumes nothing; the caller frees px)
bool pack_cover(const u32 *px, int w, int h, cover_t *c)
{
	c->data = covers_buf_alloc();
	if (!c->data)
		return false;
	covers_pack(px, w, h, c->data);
	c->w = w;
	c->h = h;
	c->lowres = false;
	return true;
}

bool read_cv2(const char *path, cover_t *c)
{
	FILE *f = fopen(path, "rb");
	if (!f) return false;
	cv2_head_t head;
	bool ok = fread(&head, sizeof(head), 1, f) == 1 && head.magic == CV2_MAGIC && head.w >= 1 &&
	          head.w <= COVER_TEX && head.h >= 1 && head.h <= COVER_TEX && head.levels == COVER_LEVELS &&
	          head.bytes == COVER_PACK_BYTES;
	c->data = ok ? covers_buf_alloc() : NULL;
	ok = c->data && fread(c->data, 1, COVER_PACK_BYTES, f) == COVER_PACK_BYTES;
	fclose(f);
	sd_model(COVER_PACK_BYTES);
	if (!ok) {
		covers_buf_free(c->data);
		c->data = NULL;
		return false;
	}
	c->w = head.w;
	c->h = head.h;
	c->lowres = false;
	return true;
}

/* The folder a cover-cache file lives in (covers/<id>/), made if missing: every system's covers, logos and shelf file
 * are written whether or not covers_init() made its folder. false: it is not there and could not be made. */
BB_MENU_CODE bool covers_folder_for(const char *path)
{
	char folder[PATH_LEN];
	const char *slash = strrchr(path, '/');
	if (slash && bbp_root_slash(path, slash)) return true;
	if (!slash || (size_t)(slash - path) >= sizeof(folder)) return false;
	memcpy(folder, path, (size_t)(slash - path));
	folder[slash - path] = 0;
	if (!mkdir(folder, 0777)) return true;
	struct stat st;
	if (!stat(folder, &st)) return S_ISDIR(st.st_mode);
	// A parent is missing too. Start below the mounted root.
	for (char *at = strchr(folder, '/'); at; at = strchr(at + 1, '/')) {
		if (bbp_root_slash(folder, at)) continue;
		*at = 0;
		mkdir(folder, 0777);
		*at = '/';
	}
	return !mkdir(folder, 0777) || (!stat(folder, &st) && S_ISDIR(st.st_mode));
}

BB_MENU_CODE FILE *open_cv2(const char *path)
{
	FILE *f = fopen(path, "wb");
	if (f || !covers_folder_for(path)) return f;
	return fopen(path, "wb");
}

// A cache file is written whole under a name of its own and then put in place, so a reader (another lane, the
// menu after a restart, a power cut) never sees a half-written one. The FAT card cannot rename over a file: the old
// one is removed first (a cache: at worst it is made again).
void write_cv2(const char *path, const cover_t *c)
{
	char tmp[PATH_LEN + 16];
	snprintf(tmp, sizeof(tmp), "%s.%u.tmp", path, __atomic_add_fetch(&covers_core->tmp_seq, 1, __ATOMIC_RELAXED));
	FILE *f = open_cv2(tmp);
	if (!f) return;
	void *buffer = safe_output_buffer(f, COVER_PACK_BYTES);
	cv2_head_t head = { CV2_MAGIC, c->w, c->h, COVER_LEVELS, COVER_PACK_BYTES };
	bool ok = fwrite(&head, sizeof(head), 1, f) == 1 && fwrite(c->data, 1, COVER_PACK_BYTES, f) == COVER_PACK_BYTES;
	if (fclose(f)) ok = false;
	free(buffer);
	if (!ok) {
		remove(tmp);   // never leave a short file that looks like a cache
		return;
	}
	remove(path);
	if (rename(tmp, path))
		remove(tmp);
}
