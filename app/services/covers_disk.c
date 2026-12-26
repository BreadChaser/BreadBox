#include "covers_internal.h"
#include "box_picker.h"
#include "cold_code.h"
#include "box_rows.h"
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

/* Supported player cover extensions in priority order (index 0 wins). */
static const char *const own_cover_exts[4] = { ".png", ".jpg", ".jpeg", ".bmp" };

static int own_cover_ext_id(const char *name, size_t len, size_t *stem_len)
{
	for (int i = 0; i < 4; i++) {
		size_t el = strlen(own_cover_exts[i]);
		if (len > el && !strcasecmp(name + len - el, own_cover_exts[i])) {
			if (stem_len) *stem_len = len - el;
			return i;
		}
	}
	return -1;
}

static u64 own_cover_key(const char *s, int fmt)
{
	return (own_png_hash_ci(s) & ~3ull) | (u64)(fmt & 3);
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

// Which games have a custom cover of the player's own (.png/.jpg/.jpeg/.bmp):
// one look at Covers/ and each system's Covers/<sys>/ folder instead of a failed
// lookup for every cover (a SELECT rescan looks again).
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
		size_t len = strlen(e->d_name), stem_len = 0;
		int fmt = own_cover_ext_id(e->d_name, len, &stem_len);
		if (fmt >= 0) {
			char name[256];
			snprintf(name, sizeof(name), "%.*s", (int)stem_len, e->d_name);
			if (!own_png_list_push(&list, &n, &cap, own_cover_key(name, fmt)))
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
			size_t slen = strlen(se->d_name), sstem = 0;
			int sfmt = own_cover_ext_id(se->d_name, slen, &sstem);
			if (sfmt < 0)
				continue;
			char name[280];
			snprintf(name, sizeof(name), "%s/%.*s", lower, (int)sstem, se->d_name);
			if (!own_png_list_push(&list, &n, &cap, own_cover_key(name, sfmt)))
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

static u64 own_png_base_hash(const char *key)
{
	char name[256], full[280];
	const char *slash = strchr(key, '/');
	if (slash && (size_t)(slash - key) < 16) {
		char id[16];
		snprintf(id, sizeof(id), "%.*s", (int)(slash - key), key);
		if (bb_system_by_id(id)) {
			const char *stem = slash + 1;
			if (stem[0] >= '0' && stem[0] <= '9' && stem[1] == '/')
				stem += 2;
			covers_thumb_name(stem, name, sizeof(name));
			snprintf(full, sizeof(full), "%s/%s", id, name);
			return own_png_hash_ci(full) & ~3ull;
		}
	}
	covers_thumb_name(key, name, sizeof(name));
	return own_png_hash_ci(name) & ~3ull;
}

static unsigned own_png_mask(const char *key)
{
	u64 base = own_png_base_hash(key);
	covers_lock();
	unsigned mask = 0;
	if (!covers_own_pngs_ok || covers_slow) {
		mask = 0x0fu;
	} else if (covers_own_pngs) {
		for (int i = 0; i < 4; i++) {
			u64 h = base | (u64)i;
			if (bsearch(&h, covers_own_pngs, (size_t)covers_nown_pngs, sizeof(*covers_own_pngs), cmp_u64))
				mask |= 1u << i;
		}
	}
	LightLock_Unlock(&covers_list_lock);
	return mask;
}

// false: the player has no custom cover for this game in Covers/ or Covers/<sys>/ (true: there may be one)
bool own_png_maybe(const char *key)
{
	return own_png_mask(key) != 0;
}

// Bounded per-directory cover cache for ROM-adjacent folders (<rom_dir>/ and <rom_dir>/covers/).
// Scans each unique folder at most once until own_pngs_scan() / rescan / library change.
// Returns a bitmask of matching formats (bit i = own_cover_exts[i]).
static unsigned own_png_dir_mask(const char *dir, const char *stem)
{
	if (!dir || !dir[0] || !stem || !stem[0] || !covers_core || covers_slow)
		return 0x0fu;
	u64 base = own_png_hash_ci(stem) & ~3ull;
	u64 dh = covers_name_hash(dir);
	covers_lock();
	for (int i = 0; i < OWN_PNG_DIR_CACHE; i++) {
		own_png_dir_t *e = &covers_core->own_png_dirs[i];
		if (e->valid && e->dir_hash == dh) {
			e->used = ++covers_core->own_png_dir_clock;
			unsigned mask = 0;
			if (e->n > 0 && e->stems) {
				for (int f = 0; f < 4; f++) {
					u64 h = base | (u64)f;
					if (bsearch(&h, e->stems, (size_t)e->n, sizeof(u64), cmp_u64))
						mask |= 1u << f;
				}
			}
			LightLock_Unlock(&covers_list_lock);
			return mask;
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
			return 0x0fu;
		}
		size_t len = strlen(de->d_name), stem_len = 0;
		int fmt = own_cover_ext_id(de->d_name, len, &stem_len);
		if (fmt < 0 && !strcmp(dir, BBP_CONFIG_DIR) && len > 4 && !strcmp(de->d_name + len - 4, ".art")) {
			fmt = 0;
			stem_len = len - 4;
		}
		if (fmt < 0)
			continue;
		char name[256];
		snprintf(name, sizeof(name), "%.*s", (int)stem_len, de->d_name);
		if (!own_png_list_push(&list, &n, &cap, own_cover_key(name, fmt)))
			alloc_ok = false;
	}
	if (d) closedir(d);
	if (!alloc_ok) {
		free(list);
		return 0x0fu;
	}
	if (n > 1)
		qsort(list, (size_t)n, sizeof(*list), cmp_u64);
	unsigned mask = 0;
	if (n > 0) {
		for (int f = 0; f < 4; f++) {
			u64 h = base | (u64)f;
			if (bsearch(&h, list, (size_t)n, sizeof(u64), cmp_u64))
				mask |= 1u << f;
		}
	}

	covers_lock();
	if (covers_paused || covers_quit || !covers_core || covers_core->own_png_dir_gen != gen) {
		LightLock_Unlock(&covers_list_lock);
		free(list);
		return mask;
	}
	own_png_dir_t *slot = NULL;
	for (int i = 0; i < OWN_PNG_DIR_CACHE; i++) {
		own_png_dir_t *e = &covers_core->own_png_dirs[i];
		if (e->valid && e->dir_hash == dh) {
			e->used = ++covers_core->own_png_dir_clock;
			mask = 0;
			if (e->n > 0 && e->stems) {
				for (int f = 0; f < 4; f++) {
					u64 h = base | (u64)f;
					if (bsearch(&h, e->stems, (size_t)e->n, sizeof(u64), cmp_u64))
						mask |= 1u << f;
				}
			}
			LightLock_Unlock(&covers_list_lock);
			free(list);
			return mask;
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
	return mask;
}

static bool own_dir_join(const char *dir, const char *file, char *out, size_t cap)
{
	if (!strcmp(dir, "."))
		return snprintf(out, cap, "%s", file) < (int)cap;
	return fs_path_join(out, cap, dir, file);
}

static bool own_dir_probe_stem(const char *dir, const char *stem, unsigned mask, char *own, size_t cap)
{
	if (!dir[0] || !stem[0] || !mask)
		return false;
	struct stat st;
	char file[268], cand[PATH_LEN];
#ifndef __3DS__
	size_t target_len = strlen(stem);
#endif
	for (int f = 0; f < 4; f++) {
		if (!(mask & (1u << f)))
			continue;
		if (snprintf(file, sizeof(file), "%s%s", stem, own_cover_exts[f]) < (int)sizeof(file) &&
		    own_dir_join(dir, file, cand, sizeof(cand)) &&
		    !stat(cand, &st) && S_ISREG(st.st_mode)) {
			snprintf(own, cap, "%s", cand);
			return true;
		}
#ifdef __3DS__
		continue; // FAT lookup already ignores case.
#else
		/* Case-insensitive fallback for hosts with case-sensitive filesystems (e.g. .JPG / .BMP). */
		DIR *d = opendir(dir);
		if (!d)
			continue;
		struct dirent *de;
		bool found = false;
		while ((de = readdir(d))) {
			size_t len = strlen(de->d_name), slen = 0;
			if (own_cover_ext_id(de->d_name, len, &slen) != f || slen != target_len)
				continue;
			if (strncasecmp(de->d_name, stem, slen) != 0)
				continue;
			if (own_dir_join(dir, de->d_name, cand, sizeof(cand)) &&
			    !stat(cand, &st) && S_ISREG(st.st_mode)) {
				snprintf(own, cap, "%s", cand);
				found = true;
				break;
			}
		}
		closedir(d);
		if (found)
			return true;
#endif
	}
	return false;
}

static bool own_key_stem(const char *key, char *sys_out, size_t sys_cap, char *stem_out, size_t stem_cap)
{
	sys_out[0] = 0;
	stem_out[0] = 0;
	const char *slash = strchr(key, '/');
	const char *stem = key;
	if (slash && (size_t)(slash - key) < sys_cap) {
		char id[16];
		snprintf(id, sizeof(id), "%.*s", (int)(slash - key), key);
		if (bb_system_by_id(id)) {
			snprintf(sys_out, sys_cap, "%s", id);
			stem = slash + 1;
			if (stem[0] >= '0' && stem[0] <= '9' && stem[1] == '/')
				stem += 2;
		}
	}
	snprintf(stem_out, stem_cap, "%s", stem);
	return stem_out[0] != 0;
}

static bool own_global_probe(const char *key, char *own, size_t cap)
{
	unsigned mask = own_png_mask(key);
	if (!mask)
		return false;
	char base_png[PATH_LEN];
	base_png[0] = 0;
	covers_legacy_path(key, ".png", base_png, sizeof(base_png));
	if (!base_png[0])
		return false;
	size_t blen = strlen(base_png);
	if (blen < 5 || strcmp(base_png + blen - 4, ".png"))
		return false;
	base_png[blen - 4] = 0;
	char *slash = strrchr(base_png, '/');
	if (!slash)
		return false;
	*slash = 0;
	return own_dir_probe_stem(base_png, slash + 1, mask, own, cap);
}

// Enumerate in the same order as automatic discovery, with original casing.
void box_local_files(const char *game, enum box_face face, box_files *files)
{
	const char *slash = strrchr(game, '/'), *base = slash ? slash + 1 : game;
	const char *dot = strrchr(base, '.');
	int len = dot ? (int)(dot - base) : (int)strlen(base);
	char dir[PATH_LEN], sub[PATH_LEN], name[PATH_LEN];
	if (!*base || (unsigned)face > BOX_BACK || len <= 0) return;
	if (snprintf(name, sizeof(name), "%.*s%s", len, base,
	    face == BOX_FRONT ? "" : face == BOX_SPINE ? ".spine" : ".back") >= (int)sizeof(name)) return;
	if (!slash) strcpy(dir, ".");
	else {
		size_t n = slash - game + bbp_root_slash(game, slash);
		if (n >= sizeof(dir)) return;
		memcpy(dir, game, n);
		dir[n] = 0;
	}
	for (int i = 0; i < 2; i++) {
		if (i && !fs_path_join(sub, sizeof(sub), dir, "covers")) break;
		const char *folder = i ? sub : dir;
		unsigned mask = own_png_dir_mask(folder, name);
		for (int f = 0; f < 4 && files->count < BOX_FILES; f++)
			if (own_dir_probe_stem(folder, name, mask & (1u << f), files->files[files->count], PATH_LEN))
				files->count++;
	}
}

// Index preferences with the directory cache. A missing preference costs no
// per-game SD probes. The full path in the record guards against hash collisions.
static void face_key(const char *game, enum box_face face, char stem[32], char path[PATH_LEN])
{
	snprintf(stem, 32, "box-%016llx-%u", (unsigned long long)own_png_hash_ci(game), (unsigned)face);
	snprintf(path, PATH_LEN, BBP_BOX_ART_FMT, stem);
}

bool box_face_save(const char *game, enum box_face face, const char *picture)
{
	if (!game || !*game || !picture || (unsigned)face > BOX_BACK ||
	    strlen(game) >= PATH_LEN || strlen(picture) >= PATH_LEN ||
	    strpbrk(game, "\r\n") || strpbrk(picture, "\r\n")) return false;
	char path[PATH_LEN], stem[32];
	face_key(game, face, stem, path);
	FILE *f = safe_begin(path);
	if (!f || !safe_finish(f, path, fprintf(f, "%s\n%s\n", game, picture) > 0)) return false;
	covers_lock();
	own_png_dirs_clear_locked();
	LightLock_Unlock(&covers_list_lock);
	return true;
}

static bool face_read_line(FILE *file, char *out, size_t cap)
{
	if (!fgets(out, cap, file)) return false;
	char *end = strchr(out, '\n');
	if (!end) return false;
	*end = 0;
	return true;
}

bool box_face_choice(const char *game, enum box_face face, char *picture, size_t cap)
{
	if (!game || !*game || (unsigned)face > BOX_BACK || !picture || !cap) return false;
	char path[PATH_LEN], stem[32], name[PATH_LEN + 1];
	face_key(game, face, stem, path);
	// The back runs on the index worker, independent of the cover pool's lifetime.
	bool independent = face == BOX_BACK;
	if (independent || (own_png_dir_mask(BBP_CONFIG_DIR, stem) & 1)) {
		FILE *f = safe_text_open(path, 2 * PATH_LEN);
		if (f) {
			bool valid = face_read_line(f, name, sizeof(name)) && !strcasecmp(name, game) &&
			             face_read_line(f, name, sizeof(name));
			fclose(f);
			if (valid) {
				struct stat st;
				if (!*name || strlen(name) >= cap || stat(name, &st) || !S_ISREG(st.st_mode)) return false;
				memcpy(picture, name, strlen(name) + 1);
				return true;
			}
		}
	}
	return false;
}

bool box_face_find(const char *game, enum box_face face, char *picture, size_t cap)
{
	if (!game || !*game || (unsigned)face > BOX_BACK || !picture || !cap) return false;
	if (box_face_choice(game, face, picture, cap)) return true;
	char path[PATH_LEN], name[PATH_LEN + 1];
	bool independent = face == BOX_BACK;
	if (face == BOX_FRONT) return false; // keep the complete legacy lookup below
	const char *slash = strrchr(game, '/'), *base = slash ? slash + 1 : game;
	const char *dot = strrchr(base, '.');
	int len = dot ? (int)(dot - base) : (int)strlen(base);
	if (len <= 0 || snprintf(name, sizeof(name), "%.*s.%s", len, base,
	    face == BOX_SPINE ? "spine" : "back") >= (int)sizeof(name)) return false;
	if (!slash) strcpy(path, ".");
	else {
		size_t n = slash - game + bbp_root_slash(game, slash);
		if (n >= sizeof(path)) return false;
		memcpy(path, game, n);
		path[n] = 0;
	}
	if (own_dir_probe_stem(path, name, independent ? 15 : own_png_dir_mask(path, name), picture, cap)) return true;
	char sub[PATH_LEN];
	return fs_path_join(sub, sizeof(sub), path, "covers") &&
	       own_dir_probe_stem(sub, name, independent ? 15 : own_png_dir_mask(sub, name), picture, cap);
}

// Resolve a candidate player-supplied cover path (.png > .jpg > .jpeg > .bmp) across
// all systems without stat() probes when folder scans show none exist.
bool own_png_find(const char *key, const char *rom_path, own_picture *own, size_t cap)
{
	if (!own || cap < sizeof(*own)) return false;
	own->selected = box_face_find(rom_path, BOX_FRONT, own->path, sizeof(own->path));
	return own->selected || box_auto_front(key, rom_path, own->path, sizeof(own->path));
}

bool own_png_path(const char *key, const char *rom_path, char *own, size_t cap)
{
	if (!own || !cap) return false;
	own[0] = 0;
	own_picture source;
	if (!own_png_find(key, rom_path, &source, sizeof(source)) || strlen(source.path) >= cap) return false;
	strcpy(own, source.path);
	return true;
}

bool box_auto_front(const char *key, const char *rom_path, char *own, size_t cap)
{
	char sys_id[16], key_stem[256], rom_stem[256];
	own_key_stem(key, sys_id, sizeof(sys_id), key_stem, sizeof(key_stem));
	rom_stem[0] = 0;
	if (rom_path && rom_path[0]) {
		char dir[PATH_LEN], covers_dir[PATH_LEN];
		const char *slash = strrchr(rom_path, '/');
		const char *base = slash ? slash + 1 : rom_path;
		snprintf(rom_stem, sizeof(rom_stem), "%.255s", base);
		char *dot = strrchr(rom_stem, '.');
		if (dot) *dot = 0;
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
		bool diff_key = key_stem[0] && strcasecmp(key_stem, rom_stem) != 0 &&
		                !strchr(key_stem, '/') && !strchr(key_stem, '\\') && !strstr(key_stem, "..");
		if (dir[0] && rom_stem[0] &&
		    own_dir_probe_stem(dir, rom_stem, own_png_dir_mask(dir, rom_stem), own, cap))
			return true;
		if (dir[0] && diff_key &&
		    own_dir_probe_stem(dir, key_stem, own_png_dir_mask(dir, key_stem), own, cap))
			return true;
		if (have_covers_dir && rom_stem[0] &&
		    own_dir_probe_stem(covers_dir, rom_stem, own_png_dir_mask(covers_dir, rom_stem), own, cap))
			return true;
		if (have_covers_dir && diff_key &&
		    own_dir_probe_stem(covers_dir, key_stem, own_png_dir_mask(covers_dir, key_stem), own, cap))
			return true;
	}
	if (own_global_probe(key, own, cap))
		return true;
	char alt_key[280];
	if (rom_stem[0] && key_stem[0] && strcasecmp(rom_stem, key_stem) != 0) {
		if (sys_id[0]) snprintf(alt_key, sizeof(alt_key), "%s/%s", sys_id, rom_stem);
		else snprintf(alt_key, sizeof(alt_key), "%s", rom_stem);
		if (own_global_probe(alt_key, own, cap))
			return true;
	}
	/* Allow the legacy library-row system to also place covers in Covers/<id>/<stem>.<ext>. */
	if (!sys_id[0]) {
		const bb_system_t *legacy_sys = NULL;
		for (unsigned i = 0; i < bb_system_count; i++) {
			if (bb_systems[i]->spine_art && bb_systems[i]->spine_art->library_rows) {
				legacy_sys = bb_systems[i];
				break;
			}
		}
		if (legacy_sys) {
			if (key_stem[0]) {
				snprintf(alt_key, sizeof(alt_key), "%s/%s", legacy_sys->id, key_stem);
				if (own_global_probe(alt_key, own, cap))
					return true;
			}
			if (rom_stem[0] && strcasecmp(rom_stem, key_stem) != 0) {
				snprintf(alt_key, sizeof(alt_key), "%s/%s", legacy_sys->id, rom_stem);
				if (own_global_probe(alt_key, own, cap))
					return true;
			}
		}
	}
	return false;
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

static bool scan_abort(const int *stop)
{
	return stop ? __atomic_load_n(stop, __ATOMIC_ACQUIRE) : covers_lane_read_stopped();
}

static bool scan_transfer(FILE *f, void *buf, size_t bytes, bool write, const int *stop)
{
	for (size_t off = 0; off < bytes; ) {
		if (scan_abort(stop)) return false;
		size_t n = bytes - off;
		if (n > 16384) n = 16384;
		void *p = (char *)buf + off;
		if ((write ? fwrite(p, 1, n, f) : fread(p, 1, n, f)) != n) return false;
		off += n;
	}
	return true;
}

/* One replaceable, reduced RGBA image per source and size. The path, size
 * and timestamp are checked before trusting even the dimensions. A writer
 * never holds a list lock while reading a scan or touching the SD card. */
u32 *box_scan(const char *file, int max, int *w, int *h, const int *stop)
{
	struct stat st;
	if (scan_abort(stop) || stat(file, &st) || !S_ISREG(st.st_mode)) return NULL;
	if (max < 1 || max > COVER_TEX) return NULL;
	char path[PATH_LEN];
	snprintf(path, sizeof(path), BBP_SCAN_FMT, (unsigned long long)own_png_hash_ci(file), max);
	struct scan_header { int64_t size, time; int width, height; char source[PATH_LEN]; } head;
	FILE *f = fopen(path, "rb");
	if (f) {
		bool valid = fread(&head, sizeof(head), 1, f) == 1 && head.size == st.st_size &&
		             head.time == st.st_mtime && !strncmp(head.source, file, PATH_LEN) &&
		             head.width > 0 && head.width <= max && head.height > 0 && head.height <= max;
		size_t bytes = valid ? head.width * head.height * sizeof(u32) : 0;
		u32 *px = valid ? malloc(bytes) : NULL;
		bool hit = px && scan_transfer(f, px, bytes, false, stop);
		fclose(f);
		if (hit && !scan_abort(stop)) { *w = head.width; *h = head.height; return px; }
		free(px);
	}
	if (scan_abort(stop)) return NULL;
	u32 *px = covers_scan_decode(file, max, w, h, stop);
	static atomic_flag writing = ATOMIC_FLAG_INIT;
	if (px && !scan_abort(stop)) {
		// Concurrent faces often finish together. Never skip a finished
		// thumbnail, but let launch or a new selection cut the wait short.
		while (atomic_flag_test_and_set(&writing)) {
			if (scan_abort(stop)) { free(px); return NULL; }
			svcSleepThread(1000000LL);
		}
		head = (struct scan_header){st.st_size, st.st_mtime, *w, *h, ""};
		snprintf(head.source, sizeof(head.source), "%s", file);
		f = safe_begin(path);
		if (f) safe_finish(f, path, fwrite(&head, sizeof(head), 1, f) == 1 &&
		                   scan_transfer(f, px, *w * *h * sizeof(u32), true, stop));
		atomic_flag_clear(&writing);
	}
	if (scan_abort(stop)) { free(px); return NULL; }
	return px;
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

// A chosen picture is cached at the package aspect, so cropping in older
// carton consumers leaves the whole image visible. Legacy covers keep their UVs.
static bool box_pack_front(const char *key, const u32 *px, int w, int h, cover_t *c)
{
	const bb_package *package = NULL;
	const char *slash = strchr(key, '/');
	for (unsigned i = 0; i < bb_system_count; i++) {
		const bb_system_t *system = bb_systems[i];
		if (slash ? strlen(system->id) == (size_t)(slash-key) && !strncmp(key, system->id, slash-key)
		          : box_library_rows(system)) {
			package = system->package;
			break;
		}
	}
	if (!package || package->width <= 0 || package->height <= 0) return pack_cover(px, w, h, c);
	int tw, th;
	covers_fit((int)(package->width * 100), (int)(package->height * 100), COVER_TEX, &tw, &th);
	int dw = tw, dh = th;
	if (w * th > h * tw) dh = (tw * h + w / 2) / w;
	else dw = (th * w + h / 2) / h;
	if (!dw) dw = 1;
	if (!dh) dh = 1;
	u32 *canvas = malloc(tw * th * sizeof(*canvas));
	if (!canvas) return false;
	for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
		int u = x - (tw - dw) / 2, v = y - (th - dh) / 2;
		canvas[y*tw+x] = u >= 0 && u < dw && v >= 0 && v < dh ? px[(v*h/dh)*w + u*w/dw] : 0x16171bff;
	}
	bool ok = pack_cover(canvas, tw, th, c);
	free(canvas);
	return ok;
}

// The cover cache holds the picture for this game's file name; a PNG of the
// player's own beats it. Marks the cache with the PNG's size and time, so a
// changed PNG is picked up and a removed one gives the game back to the download.
bool covers_user_load(const char *key, const own_picture *source, const char *path, cover_t *c, bool *fresh, void (*state_later)(void))
{
	const char *own = source ? source->path : NULL;
	struct stat ps, cs;
	long size = 0, mtime = 0;
	bool png = own && !stat(own, &ps) && S_ISREG(ps.st_mode);
	LightLock_Lock(&covers_state_lock);   // the table is changed by every lane that finishes a cover
	bool marked = boxart_user_get(key, &size, &mtime);
	LightLock_Unlock(&covers_state_lock);
	if (!png) {
		if (marked) {   // the PNG is gone: the cover made from it goes too
			remove(path);
			LightLock_Lock(&covers_state_lock);
			boxart_user_clear(key);
			LightLock_Unlock(&covers_state_lock);
			state_later();
		}
		return false;
	}
	if (marked && size == (long)ps.st_size && mtime == (long)ps.st_mtime && !stat(path, &cs) && read_cv2(path, c)) {
		__atomic_add_fetch(&covers_cache_hits, 1, __ATOMIC_RELAXED);
		return true;
	}
	int w, h;
	u32 *px = box_scan(own, COVER_TEX, &w, &h, NULL);
	if (!px) {
		log_printf("covers: %s: own picture unreadable\n", own);
		return false;
	}
	bool ok = source->selected ? box_pack_front(key, px, w, h, c) : pack_cover(px, w, h, c);
	free(px);
	if (ok) {
		*fresh = true;
		write_cv2(path, c);
		LightLock_Lock(&covers_state_lock);
		boxart_user_set(key, (long)ps.st_size, (long)ps.st_mtime);
		LightLock_Unlock(&covers_state_lock);
		state_later();
	}
	return ok;
}

// *fresh: the cover is new (not the cached one): its small copy is made again
