/* Helpers of the generation transactions: inventories, hashing, verified copies, manifests, fences, leases. */
#pragma GCC optimize("Oz")
#include "cold_code.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_folders_shared.h"
#include "bb_paths.h"
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <zlib.h>
#ifdef __3DS__
#include <3ds.h>
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#else
#include <pthread.h>
#if defined(__linux__)
#include <sys/syscall.h>
#include <unistd.h>
#endif
#endif

enum { CHUNK = 262144, CHUNK_FALLBACK = 65536, MAX_DEPTH = 4, LEASES = 8, FENCE_WAIT_MS = 5000 };   /* CHUNK: one aligned card transfer each */

#ifndef BB_RESIDENT_MODULE_BUILD
/* ---- locks ---------------------------------------------------------------------------------------------------- */
#ifdef __3DS__
typedef LightLock bbg_lock;
static void lock_init(bbg_lock *l) { LightLock_Init(l); }
static void lock(bbg_lock *l) { LightLock_Lock(l); }
static void unlock(bbg_lock *l) { LightLock_Unlock(l); }
/* A bounded wait: a fence stuck behind a stalled SD call refuses this caller instead of blocking it. */
static bool lock_within(bbg_lock *l, unsigned ms)
{
	for (unsigned waited = 0;; waited += 5) {
		if (!LightLock_TryLock(l)) return true;
		if (waited >= ms) return false;
		svcSleepThread(5000000LL);
	}
}
#else
typedef pthread_mutex_t bbg_lock;
static void lock_init(bbg_lock *l) { pthread_mutex_init(l, NULL); }
static void lock(bbg_lock *l) { pthread_mutex_lock(l); }
static void unlock(bbg_lock *l) { pthread_mutex_unlock(l); }
static bool lock_within(bbg_lock *l, unsigned ms)
{
	struct timespec until;
	clock_gettime(CLOCK_REALTIME, &until);
	until.tv_sec += ms / 1000;
	until.tv_nsec += (long)(ms % 1000) * 1000000L;
	if (until.tv_nsec >= 1000000000L) { until.tv_sec++; until.tv_nsec -= 1000000000L; }
	return pthread_mutex_timedlock(l, &until) == 0;
}
#endif
/* All of this module's state lives on the heap (one pointer of static memory): the app's late zeroed area is full. */
typedef struct {
	bbg_lock fence_lock, lease_lock, name_lock;
	char fence_dir[BBG_PATH];
	bool booted;                     /* the boot fence succeeded (fence_dir alone is not proof) */
	char leases[LEASES][BBG_OWNER];
	uint32_t tokens[LEASES], next_token;
	uint32_t changes;                /* fences so far: every change to a game's names is followed by one */
	bool names_held;                 /* name_lock is held (tests: installs and parks of held names happen under it) */
	bbg_lock save_name_lock;         /* the recorded save names last read, valid while `changes` is the same */
	struct { char folder[BBG_PATH], name[BBG_SAVE_NAME]; uint32_t changes; bool used; } names[4];
	unsigned next_name;
	bbg_lock owner_id_lock;          /* single-entry read-only game.id cache for card opens */
	uint32_t owner_id_writes;
	struct {
		char folder[BBG_PATH];
		unsigned char bytes[BBG_STRONG_MAX];
		size_t len;
		uint32_t changes, writes;
		bool valid;
	} owner_id;
	bool owner_id_reading;
	char owner_id_reading_folder[BBG_PATH];
	bool owner_id_peek_busy;
	unsigned owner_id_peek_depth;
#ifdef __3DS__
	uintptr_t owner_id_peek_thread;
#else
	pthread_t owner_id_peek_thread;
#endif
} gen_state;
static gen_state *st;
static bool locks_init(void)
{
	if (st) return true;
	st = calloc(1, sizeof *st);   /* first use is the boot (families start), before any other thread */
	if (!st) return false;
	lock_init(&st->fence_lock);
	lock_init(&st->lease_lock);
	lock_init(&st->name_lock);
	lock_init(&st->save_name_lock);
	lock_init(&st->owner_id_lock);
	return true;
}
#define fence_lock (st->fence_lock)
#define lease_lock (st->lease_lock)
#define fence_dir (st->fence_dir)
#define leases (st->leases)
#define tokens (st->tokens)

/* ---- ids and dates -------------------------------------------------------------------------------------------- */
static uint64_t (*hook_id)(void);
static long long (*hook_now)(void);
void bbg_set_hooks(uint64_t (*new_id)(void), long long (*now)(void)) { hook_id = new_id; hook_now = now; }

uint64_t bbg_new_id(void)
{
	if (hook_id) return hook_id();
	static uint64_t counter;
	uint64_t x = ++counter;
#ifdef __3DS__
	x ^= svcGetSystemTick() ^ (osGetTime() << 20);
#else
	struct timespec ts;
	clock_gettime(CLOCK_REALTIME, &ts);
	x ^= (uint64_t)ts.tv_sec * 1000000007ull ^ (uint64_t)ts.tv_nsec << 17;
#endif
	x += 0x9e3779b97f4a7c15ull;                       /* splitmix64 */
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ull;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebull;
	x ^= x >> 31;
	return x ? x : 1;
}

long long bbg_now(void)
{
	if (hook_now) return hook_now();
	long long t = (long long)time(NULL);
	return t > 0 ? t : 1;
}

void bbg_hex64(uint64_t v, char out[BBG_OWNER])
{
	snprintf(out, BBG_OWNER, "%016llx", (unsigned long long)v);
}

#endif

#ifndef BB_USE_FOLDERS_MODULE
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif
/* ---- paths, inventories --------------------------------------------------------------------------------------- */
bool bbg_path(char out[BBG_PATH], const char *a, const char *b)
{
	int n = snprintf(out, BBG_PATH, "%s/%s", a, b);
	return n > 0 && n < BBG_PATH;
}

bool bbg_rel_ok(const char *rel)
{
	size_t n = strlen(rel);
	if (n > 1 && rel[n - 1] == '/') n--;                   /* a folder member ("Slot 1/") */
	if (!n || n >= BBG_REL || rel[0] == '/' || rel[n - 1] == '/' || strchr(rel, '\n') || strstr(rel, "//"))
		return false;
	for (const char *p = rel; p; p = strchr(p, '/')) {
		if (*p == '/') p++;
		if (!strncmp(p, "..", 2) && (p[2] == '/' || !p[2])) return false;
		if (p[0] == '.' && (p[1] == '/' || !p[1])) return false;
	}
	return true;
}

bool bbg_is_control(const char *rel)
{
	if (strstr(rel, ".toss-journal")) return true;
	if (!strncmp(rel, ".bb-", 4)) return true;   /* a root ".bb-" name and all in it (the walk skips such folders whole) */
	if (strchr(rel, '/')) return false;
	return !strcmp(rel, BBG_GEN) || !strcmp(rel, BBG_GEN_UNSETTLED) || !strncmp(rel, BBG_GEN_OUT, strlen(BBG_GEN_OUT)) ||
		!strncmp(rel, BBG_RECEIPT, strlen(BBG_RECEIPT));
}

void bbg_inv_free(bbg_inv *v)
{
	free(v->m);
	memset(v, 0, sizeof *v);
}

bool bbg_inv_add(bbg_inv *v, const char *rel, uint64_t size, uint32_t crc, uint64_t fnv)
{
	if (!bbg_rel_ok(rel) || v->n >= BBG_MAX_MEMBERS) return false;
	if (v->n == v->cap) {
		unsigned next = v->cap ? v->cap * 2 : 16;
		bbg_member *m = realloc(v->m, (size_t)next * sizeof *m);
		if (!m) return false;
		v->m = m;
		v->cap = next;
	}
	bbg_member *e = &v->m[v->n++];
	snprintf(e->rel, sizeof e->rel, "%s", rel);
	e->size = size;
	e->crc = crc;
	e->fnv = fnv;
	return true;
}

static int member_cmp(const void *a, const void *b)
{
	return strcmp(((const bbg_member *)a)->rel, ((const bbg_member *)b)->rel);
}

void bbg_inv_sort(bbg_inv *v)
{
	if (v->n > 1) qsort(v->m, v->n, sizeof *v->m, member_cmp);
}

typedef struct { char (*name)[BBG_REL]; bool *dir; unsigned n, cap; bool full; } name_list;

static bool collect(const char *name, bool is_dir, void *context)
{
	name_list *l = context;
	if (strlen(name) >= BBG_REL) { l->full = true; return false; }
	if (l->n == l->cap) {
		unsigned next = l->cap ? l->cap * 2 : 16;
		char (*nn)[BBG_REL] = realloc(l->name, (size_t)next * sizeof *nn);
		if (nn) l->name = nn;
		bool *nd = nn ? realloc(l->dir, (size_t)next * sizeof *nd) : NULL;
		if (!nd) { l->full = true; return false; }
		l->dir = nd;
		l->cap = next;
	}
	snprintf(l->name[l->n], BBG_REL, "%s", name);
	l->dir[l->n++] = is_dir;
	return true;
}

/* Names made or removed in a folder a listing cache may hold (Setup's batch, bbm_batch_cache_begin): told to it, so it
 * stays the card's listing step after step without reading the folder again. A change it cannot follow (a failed
 * call: the card's state is unknown) is told as BBG_NAME_UNKNOWN, which drops what it holds. */
static void (*name_hook)(const char *path, int what) BB_LATE_BSS;
static bool (*list_source)(const char *, bool (*)(const char *, bool, void *), void *, bbfs_rc *) BB_LATE_BSS;
void bbg_set_name_hook(void (*hook)(const char *path, int what),
	bool (*source)(const char *dir, bool (*visit)(const char *, bool, void *), void *context, bbfs_rc *rc))
{
	__atomic_store_n(&list_source, source, __ATOMIC_RELEASE);
	__atomic_store_n(&name_hook, hook, __ATOMIC_RELEASE);
}
static bbfs_rc noted(bbfs_rc rc, const char *path, int what)
{
	void (*hook)(const char *, int) = __atomic_load_n(&name_hook, __ATOMIC_ACQUIRE);
	if (hook) hook(path, rc == BBFS_OK ? what : BBG_NAME_UNKNOWN);
	return rc;
}

/* The move's stop request, where the move layer is linked (a launch, Save Slots or a close stops a long read-back). */
#ifndef BB_RESIDENT_MODULE_BUILD
bool bbm_cancelled(void) __attribute__((weak));
#define STOP_REQUESTED() (bbm_cancelled && bbm_cancelled())
#else
#define STOP_REQUESTED() bbm_cancelled()   /* the module's import */
#endif

bool bbg_stop_requested(void) { return STOP_REQUESTED(); }

/* Remove a folder and everything in it (depth-limited): only an uncommitted build, opened as this owner's. */
static bbfs_rc remove_tree(const char *path, unsigned depth)
{
	name_list l = {0};
	bbfs_rc rc = bbfs_list(path, collect, &l);
	if (rc == BBFS_OK && l.full) rc = BBFS_ERR;
	for (unsigned i = 0; rc == BBFS_OK && i < l.n; i++) {
		if (STOP_REQUESTED()) { rc = BBFS_ERR; break; }
		char child[BBG_PATH];
		if (!bbg_path(child, path, l.name[i])) { rc = BBFS_ERR; break; }
		rc = !l.dir[i] ? bbfs_unlink(child) : depth + 1 < MAX_DEPTH ? remove_tree(child, depth + 1) : BBFS_ERR;
	}
	free(l.name);
	free(l.dir);
	rc = rc == BBFS_OK ? bbfs_rmdir(path) : rc;
	return depth ? rc : noted(rc, path, BBG_NAME_REMOVED);
}

/* The build being filled whose files its writers report (bbg_stage_note), one at a time; another meanwhile is hashed. */
static char track_root[BBG_PATH] BB_LATE_BSS;
static bbg_inv *track_inv BB_LATE_BSS;
static bool track_failed BB_LATE_BSS;

bool bbg_stage_track(const char *root, bbg_inv *inv)
{
	if (!root) { track_inv = NULL; track_root[0] = 0; return true; }
	if (track_inv || snprintf(track_root, sizeof track_root, "%s", root) >= (int)sizeof track_root) return false;
	memset(inv, 0, sizeof *inv);
	track_inv = inv;
	track_failed = false;
	return true;
}

bool bbg_stage_track_failed(void) { return track_failed; }

void bbg_stage_note(const char *path, uint64_t size, uint32_t crc, uint64_t fnv)
{
	size_t n = strlen(track_root);
	if (!track_inv || !n || strncmp(path, track_root, n) || path[n] != '/') return;
	for (unsigned i = 0; i < track_inv->n; i++)
		if (!strcmp(track_inv->m[i].rel, path + n + 1)) {   /* written again: the last write is what is there */
			track_inv->m[i].size = size; track_inv->m[i].crc = crc; track_inv->m[i].fnv = fnv;
			return;
		}
	if (!bbg_inv_add(track_inv, path + n + 1, size, crc, fnv)) track_failed = true;   /* then the build fails */
}

static const bbg_member *given_member(const bbg_inv *given, const char *rel)
{
	for (unsigned i = 0; i < given->n; i++)
		if (!strcmp(given->m[i].rel, rel)) return &given->m[i];
	return NULL;
}

/* files: each file read and hashed; given (files false): each file's size and fingerprints from given, a name given
 * does not have is BBFS_BAD (*matched counts the files found). */
static bbfs_rc walk_given(const char *root, const char *prefix, unsigned depth, bbg_inv *out, bool files,
	const bbg_inv *given, unsigned *matched);

static bbfs_rc walk(const char *root, const char *prefix, unsigned depth, bbg_inv *out, bool files)
{
	return walk_given(root, prefix, depth, out, files, NULL, NULL);
}

static bbfs_rc walk_given(const char *root, const char *prefix, unsigned depth, bbg_inv *out, bool files,
	const bbg_inv *given, unsigned *matched)
{
	char dir[BBG_PATH];
	if (prefix[0] ? !bbg_path(dir, root, prefix) : snprintf(dir, sizeof dir, "%s", root) >= (int)sizeof dir)
		return BBFS_ERR;
	name_list l = {0};
	bbfs_rc rc = bbfs_list(dir, collect, &l);
	if (rc == BBFS_OK && l.full) rc = BBFS_ERR;
	for (unsigned i = 0; rc == BBFS_OK && i < l.n; i++) {
		char rel[BBG_REL], full[BBG_PATH];
		if ((prefix[0] ? snprintf(rel, sizeof rel, "%s/%s", prefix, l.name[i])
		               : snprintf(rel, sizeof rel, "%s", l.name[i])) >= (int)sizeof rel ||
		    !bbg_path(full, root, rel)) { rc = BBFS_ERR; break; }
		if (bbg_is_control(rel)) continue;
		if (l.dir[i]) {
			char shape[BBG_REL];                        /* the folder itself is a member: "Slot 1/" */
			if (snprintf(shape, sizeof shape, "%s/", rel) >= (int)sizeof shape || !bbg_inv_add(out, shape, 0, 0, 0)) {
				rc = BBFS_ERR;
				break;
			}
			rc = depth + 1 < MAX_DEPTH ? walk_given(root, rel, depth + 1, out, files, given, matched) : BBFS_ERR;
		} else if (given) {
			const bbg_member *g = given_member(given, rel);
			if (!g) rc = BBFS_BAD;                     /* staged, but no writer reported it: fail closed */
			else if (!bbg_inv_add(out, rel, g->size, g->crc, g->fnv)) rc = BBFS_ERR;
			else ++*matched;
		} else if (files) {
			uint64_t size; uint32_t crc; uint64_t fnv;
			rc = bbg_hash(full, &size, &crc, &fnv);
			if (rc == BBFS_ABSENT) rc = BBFS_ERR;   /* listed, then gone: not a stable tree */
			if (rc == BBFS_OK && !bbg_inv_add(out, rel, size, crc, fnv)) rc = BBFS_ERR;
		}
	}
	free(l.name);
	free(l.dir);
	return rc;
}

static bbfs_rc raw_inventory(const char *root, bbg_inv *out)
{
	memset(out, 0, sizeof *out);
	bbfs_rc rc = walk(root, "", 0, out, true);
	if (rc != BBFS_OK) bbg_inv_free(out);
	else bbg_inv_sort(out);
	return rc;
}

static bbfs_rc raw_folders(const char *root, bbg_inv *out)
{
	memset(out, 0, sizeof *out);
	bbfs_rc rc = walk(root, "", 0, out, false);
	if (rc != BBFS_OK) bbg_inv_free(out);
	return rc;
}

static bbfs_rc raw_tree_matches(const char *root, const bbg_inv *expect)
{
	bbg_inv have;
	bbfs_rc rc = raw_inventory(root, &have);
	if (rc == BBFS_ABSENT) return BBFS_BAD;
	if (rc != BBFS_OK) return rc;
	bool same = have.n == expect->n;
	for (unsigned i = 0; same && i < have.n; i++) {
		const bbg_member *a = &have.m[i], *b = &expect->m[i];
		same = !strcmp(a->rel, b->rel) && a->size == b->size && a->crc == b->crc && a->fnv == b->fnv;
	}
	bbg_inv_free(&have);
	return same ? BBFS_OK : BBFS_BAD;
}

/* ---- hashing and verified copies ------------------------------------------------------------------------------- */
static uint64_t fnv_step(uint64_t h, const unsigned char *p, size_t n)
{
	for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
	return h;
}

static unsigned char *io_chunk_buf(size_t *cap)
{
	unsigned char *buf = malloc(*cap = CHUNK);
	return buf ? buf : malloc(*cap = CHUNK_FALLBACK);
}

void bbg_hash_mem(const void *data, size_t len, uint32_t *crc, uint64_t *fnv)
{
	*crc = (uint32_t)crc32(0, data, (uInt)len);
	*fnv = fnv_step(14695981039346656037ull, data, len);
}

bbfs_rc bbg_hash(const char *path, uint64_t *size, uint32_t *crc, uint64_t *fnv)
{
	bbfs_file *f;
	bbfs_rc rc = bbfs_open_read(path, &f);
	if (rc != BBFS_OK) return rc;
	size_t cap = 0;
	unsigned char *buf = io_chunk_buf(&cap);
	uLong c = crc32(0, NULL, 0);
	uint64_t h = 14695981039346656037ull, n = 0;
	for (rc = buf ? BBFS_OK : BBFS_ERR; rc == BBFS_OK;) {
		size_t got = 0;
		if (STOP_REQUESTED()) { rc = BBFS_ERR; break; }
		rc = bbfs_read(f, buf, cap, &got);
		if (rc != BBFS_OK || !got) break;
		c = crc32(c, buf, (uInt)got);
		h = fnv_step(h, buf, got);
		n += got;
		if (got < cap) break;   /* a short read is the end (errors are told apart above): no read just to see 0 */
	}
	free(buf);
	if (bbfs_close(f) != BBFS_OK && rc == BBFS_OK) rc = BBFS_ERR;
	if (rc != BBFS_OK) return rc == BBFS_ABSENT ? BBFS_ERR : rc;
	*size = n;
	*crc = (uint32_t)c;
	*fnv = h;
	return BBFS_OK;
}

/* Create dst exclusively, fill it from src or data, flush, fsync, close, read back: OK only when the bytes on the
 * card equal the bytes read (src) or given (data). The digest returned is of those bytes. */
bbfs_rc bbg_put(const char *dst, const char *src, const void *data, size_t len,
	uint64_t *size, uint32_t *crc, uint64_t *fnv)
{
	bbfs_file *out, *in = NULL;
	bbfs_rc rc = BBFS_OK;
	if (src && (rc = bbfs_open_read(src, &in)) != BBFS_OK) return rc == BBFS_ABSENT ? BBFS_BAD : rc;
	if ((rc = bbfs_create(dst, &out)) != BBFS_OK) {
		if (in) bbfs_close(in);
		return rc;
	}
	uLong c = crc32(0, NULL, 0);
	uint64_t h = 14695981039346656037ull, n = 0;
	size_t cap = 0;
	unsigned char *buf = src ? io_chunk_buf(&cap) : NULL;
	if (src && !buf) rc = BBFS_ERR;
	while (src && rc == BBFS_OK) {
		size_t got = 0;
		rc = bbfs_read(in, buf, cap, &got);
		if (rc != BBFS_OK || !got) break;
		c = crc32(c, buf, (uInt)got);
		h = fnv_step(h, buf, got);
		n += got;
		rc = bbfs_write(out, buf, got);
		if (got < cap) break;   /* the end: no read just to see 0 */
	}
	if (!src && rc == BBFS_OK && len) {
		c = crc32(c, data, (uInt)len);
		h = fnv_step(h, data, len);
		n = len;
		rc = bbfs_write(out, data, len);
	}
	free(buf);
	if (in && bbfs_close(in) != BBFS_OK && rc == BBFS_OK) rc = BBFS_ERR;
	if (rc == BBFS_OK) rc = bbfs_sync(out);
	if (bbfs_close(out) != BBFS_OK && rc == BBFS_OK) rc = BBFS_ERR;
	if (rc != BBFS_OK) {   /* a file this call made and could not fill (a full card): gone, nothing left to park */
		bbfs_unlink(dst);
		return rc;
	}
	uint64_t s2; uint32_t c2; uint64_t h2;
	rc = bbg_hash(dst, &s2, &c2, &h2);
	if (rc != BBFS_OK) return rc;
	if (s2 != n || c2 != (uint32_t)c || h2 != h) return BBFS_BAD;
	*size = n;
	*crc = (uint32_t)c;
	*fnv = h;
	return BBFS_OK;
}

bbfs_rc bbg_mkdir_ok(const char *path)
{
	bbfs_rc rc = bbfs_mkdir(path);
	if (rc != BBFS_EXISTS) return noted(rc, path, BBG_NAME_ADDED_DIR);
	bool dir = false;
	rc = bbfs_stat(path, &dir, NULL);
	return rc == BBFS_OK && !dir ? BBFS_ERR : rc;
}

/* A Backups group folder and its parent (Saves/Backups), which a fresh card may not have yet. */
bbfs_rc bbg_mkdir_group(const char *group)
{
	char parent[BBG_PATH];
	const char *slash = strrchr(group, '/');
	if (slash && snprintf(parent, sizeof parent, "%.*s", (int)(slash - group), group) < (int)sizeof parent) {
		bbfs_rc rc = bbg_mkdir_ok(parent);
		if (rc != BBFS_OK) return rc;
	}
	return bbg_mkdir_ok(group);
}

bbfs_rc bbg_mkdirs(const char *root, const char *rel)
{
	char part[BBG_REL], full[BBG_PATH];
	for (const char *s = strchr(rel, '/'); s; s = strchr(s + 1, '/')) {
		snprintf(part, sizeof part, "%.*s", (int)(s - rel), rel);
		if (!bbg_path(full, root, part)) return BBFS_ERR;
		bbfs_rc rc = bbg_mkdir_ok(full);
		if (rc != BBFS_OK) return rc;
	}
	return BBFS_OK;
}

static bbfs_rc raw_slurp(const char *path, size_t cap, char **out, size_t *len)
{
	*out = NULL;
	*len = 0;
	bbfs_file *f;
	bbfs_rc rc = bbfs_open_read(path, &f);
	if (rc != BBFS_OK) return rc;
	/* The first battery lookup reads a tiny .gen after the ROM cache has taken most
	 * of the heap. Grow only for larger records, retaining the extra byte to detect overflow. */
	size_t room = cap < 16384 ? cap + 1 : 16384;
	char *buf = malloc(room);
	size_t n = 0;
	rc = buf ? BBFS_OK : BBFS_ERR;
	while (rc == BBFS_OK && n <= cap) {
		size_t got = 0;
		if (n == room) {
			room = room > cap / 2 ? cap + 1 : room * 2;
			char *larger = realloc(buf, room);
			if (!larger) { rc = BBFS_ERR; break; }
			buf = larger;
		}
		rc = bbfs_read(f, buf + n, room - n, &got);
		if (!got) break;
		n += got;
	}
	if (bbfs_close(f) != BBFS_OK && rc == BBFS_OK) rc = BBFS_ERR;
	if (rc == BBFS_OK && n > cap) rc = BBFS_BAD;
	if (rc != BBFS_OK) { free(buf); return rc; }
	*out = buf;
	*len = n;
	return BBFS_OK;
}

/* ---- manifests ------------------------------------------------------------------------------------------------- */
typedef struct { char *p; size_t n, cap; bool bad; } text;
static void put(text *t, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void put(text *t, const char *fmt, ...)
{
	if (t->bad) return;
	for (;;) {
		va_list ap;
		va_start(ap, fmt);
		int w = vsnprintf(t->p ? t->p + t->n : NULL, t->p ? t->cap - t->n : 0, fmt, ap);
		va_end(ap);
		if (w < 0) { t->bad = true; return; }
		if (t->p && t->n + (size_t)w < t->cap) { t->n += (size_t)w; return; }
		size_t next = (t->cap ? t->cap * 2 : 1024) + (size_t)w;
		if (next > BBG_RECEIPT_MAX) { t->bad = true; return; }
		char *np = realloc(t->p, next);
		if (!np) { t->bad = true; return; }
		t->p = np;
		t->cap = next;
	}
}

void bbg_manifest_free(bbg_manifest *m)
{
	bbg_inv_free(&m->inv);
	free(m->aside);
	m->aside = NULL;
	m->naside = 0;
}

bbfs_rc bbg_manifest_write(const char *path, const bbg_manifest *m)
{
	text t = {0};
	put(&t, "BBGEN1\nO %s\nT %s\nI %s\nP %s\nK %d\nB %s\nL %s\n", m->owner, m->tx, m->gen, m->pred, (int)m->kind,
		m->backup[0] ? m->backup : "-", m->live[0] ? m->live : "-");
	if (m->save_name[0]) put(&t, "N %s\n", m->save_name);
	if (m->has_receipt)
		put(&t, "R %llu %08x %016llx\n", (unsigned long long)m->rsize, (unsigned)m->rcrc, (unsigned long long)m->rfnv);
	else
		put(&t, "R -\n");
	for (unsigned i = 0; i < m->inv.n; i++)
		put(&t, "M %llu %08x %016llx %s\n", (unsigned long long)m->inv.m[i].size, (unsigned)m->inv.m[i].crc,
			(unsigned long long)m->inv.m[i].fnv, m->inv.m[i].rel);
	for (unsigned i = 0; i < m->naside; i++) put(&t, "X %s\n", m->aside[i]);
	if (!t.bad) {
		uint32_t c; uint64_t h;
		bbg_hash_mem(t.p, t.n, &c, &h);
		put(&t, "E %08x %016llx\n", (unsigned)c, (unsigned long long)h);
	}
	bbfs_rc rc = BBFS_ERR;
	if (!t.bad) {
		uint64_t s; uint32_t c; uint64_t h;
		rc = bbg_put(path, NULL, t.p, t.n, &s, &c, &h);
	}
	free(t.p);
	return rc;
}

/* A save name: printable, no path or FAT-reserved character, no leading space or dot, no trailing space or dot. */
bool bbg_save_name_valid(const char *n)
{
	size_t len = n ? strlen(n) : 0;
	if (!len || len >= BBG_SAVE_NAME || n[0] == ' ' || n[0] == '.' || n[len - 1] == ' ' || n[len - 1] == '.') return false;
	for (const unsigned char *p = (const unsigned char *)n; *p; p++)
		if (*p < 0x20 || *p >= 0x7f || strchr("\\/:*?\"<>|", *p)) return false;
	return true;
}

static bool hex16(const char *s, char out[BBG_OWNER])
{
	if (strlen(s) != 16 || strspn(s, "0123456789abcdef") != 16) return false;
	memcpy(out, s, 17);
	return true;
}

static bool parse_line(bbg_manifest *m, char *line, unsigned *seen)
{
	char tag = line[0];
	const char *v = line + 2;
	if (!tag || line[1] != ' ') return false;
	switch (tag) {
	case 'O': *seen |= 1; return hex16(v, m->owner);
	case 'T': *seen |= 2; return hex16(v, m->tx);
	case 'I': *seen |= 4; return hex16(v, m->gen);
	case 'P': *seen |= 8; return !strcmp(v, BBG_NONE) ? (snprintf(m->pred, BBG_OWNER, BBG_NONE), true) : hex16(v, m->pred);
	case 'K': {
		int k = -1, used = 0;
		*seen |= 16;
		if (sscanf(v, "%d%n", &k, &used) != 1 || v[used] || k < BBG_KIND_MOVE || k > BBG_KIND_HOLD_RESTORE) return false;
		m->kind = (bbg_kind)k;
		return true;
	}
	case 'B':
		*seen |= 32;
		if (!strcmp(v, "-")) { m->backup[0] = 0; return true; }
		return snprintf(m->backup, sizeof m->backup, "%s", v) < (int)sizeof m->backup;
	case 'L':
		*seen |= 128;
		if (!strcmp(v, "-")) { m->live[0] = 0; return true; }
		return snprintf(m->live, sizeof m->live, "%s", v) < (int)sizeof m->live;
	case 'R': {
		*seen |= 64;
		if (!strcmp(v, "-")) { m->has_receipt = false; return true; }
		unsigned long long s, h; unsigned c; int used = 0;
		if (sscanf(v, "%llu %8x %16llx%n", &s, &c, &h, &used) != 3 || v[used]) return false;
		m->has_receipt = true; m->rsize = s; m->rcrc = c; m->rfnv = h;
		return true;
	}
	case 'M': {
		unsigned long long s, h; unsigned c; int used = 0;
		if (sscanf(v, "%llu %8x %16llx %n", &s, &c, &h, &used) != 3 || used <= 0) return false;
		if (m->inv.n && strcmp(m->inv.m[m->inv.n - 1].rel, v + used) >= 0) return false;   /* sorted, unique */
		return !bbg_is_control(v + used) && bbg_inv_add(&m->inv, v + used, s, c, h);
	}
	case 'N':                                                  /* optional, once: folders before it have none */
		if (m->save_name[0] || !bbg_save_name_valid(v)) return false;
		memcpy(m->save_name, v, strlen(v) + 1);                 /* valid: shorter than BBG_SAVE_NAME */
		return true;
	case 'X': {
		char (*na)[BBG_PATH] = realloc(m->aside, (size_t)(m->naside + 1) * sizeof *na);
		if (!na) return false;
		m->aside = na;
		return snprintf(m->aside[m->naside++], BBG_PATH, "%s", v) < BBG_PATH;
	}
	default: return false;
	}
}

static bbfs_rc raw_manifest_read(const char *path, bbg_manifest *m)
{
	memset(m, 0, sizeof *m);
	char *raw;
	size_t len;
	bbfs_rc rc = raw_slurp(path, BBG_RECEIPT_MAX, &raw, &len);
	if (rc != BBFS_OK) return rc;
	rc = BBFS_BAD;
	unsigned seen = 0;
	if (len > 7 && !memcmp(raw, "BBGEN1\n", 7)) {
		size_t pos = 7;
		while (pos < len) {
			char *nl = memchr(raw + pos, '\n', len - pos);
			char line[BBG_PATH + 80];
			if (!nl || (size_t)(nl - raw) - pos >= sizeof line) break;
			memcpy(line, raw + pos, (size_t)(nl - raw) - pos);
			line[(size_t)(nl - raw) - pos] = 0;
			if (line[0] == 'E' && line[1] == ' ') {
				unsigned c; unsigned long long h; int used = 0;
				uint32_t wc; uint64_t wh;
				bbg_hash_mem(raw, pos, &wc, &wh);
				if (sscanf(line + 2, "%8x %16llx%n", &c, &h, &used) == 2 && !line[2 + used] && nl + 1 == raw + len &&
				    c == wc && h == wh && seen == 255)
					rc = BBFS_OK;
				break;
			}
			if (!parse_line(m, line, &seen)) break;
			pos = (size_t)(nl - raw) + 1;
		}
	}
	free(raw);
	if (rc != BBFS_OK) bbg_manifest_free(m);
	return rc;
}

/* Return 1 for a recorded name, 0 for a pre-manifest folder and -1 for damage. */
int bbg_read_folder_save_name(const char *folder, char out[BBG_SAVE_NAME])
{
	char path[BBG_PATH];
	bbg_manifest m;
	bbfs_rc rc = bbg_path(path, folder, BBG_GEN) ? raw_manifest_read(path, &m) : BBFS_ERR;
	if (rc == BBFS_ABSENT && bbg_path(path, folder, BBG_GEN_UNSETTLED)) rc = raw_manifest_read(path, &m);
	if (rc == BBFS_ABSENT) return 0;                         /* no generation yet: nothing recorded */
	if (rc != BBFS_OK) return -1;
	memcpy(out, m.save_name, BBG_SAVE_NAME);
	bbg_manifest_free(&m);
	return 1;
}

/* ---- parking: never delete, move into Backups/<group>/Set aside/ ----------------------------------------------- */
static bbfs_rc raw_park(const char *path, const char *backup_dir, const char *label)
{
	char aside[BBG_PATH], dst[BBG_PATH];
	bbfs_rc rc = bbg_mkdir_group(backup_dir);
	if (rc == BBFS_OK && !bbg_path(aside, backup_dir, "Set aside")) rc = BBFS_ERR;
	if (rc == BBFS_OK) rc = bbg_mkdir_ok(aside);
	for (unsigned k = 0; rc == BBFS_OK && k < 100; k++) {
		if (snprintf(dst, sizeof dst, k ? "%s/%s-%u" : "%s/%s", aside, label, k) >= (int)sizeof dst) return BBFS_ERR;
		rc = bbfs_rename(path, dst);
		if (rc == BBFS_EXISTS) { rc = BBFS_OK; continue; }
		return noted(rc, path, BBG_NAME_REMOVED);
	}
	return rc == BBFS_OK ? BBFS_ERR : rc;
}

/* ---- directories opened FOR an owner -------------------------------------------------------------------------
 * The only way the engine reads, parks or renames a game, transaction or backup directory: bbg_open_dir compares the
 * owner record first. Ours (the record matches, or the owner has none) and ours-damaged (a transaction folder named
 * with this owner's id whose record is missing, short or zeroed: a cut while it was written) may be read and moved;
 * another game's folder (a whole record of another identity, or no provable record outside our own names) is never
 * read or moved; absent and unknown (an I/O error) are told apart from both. */
bbg_dir_state bbg_open_dir(const bbg_game *g, const char *path, bbg_dir *out)
{
	memset(out, 0, sizeof *out);
	out->state = BBG_DIR_UNKNOWN;
	if (!g || !path || !*path || strlen(path) >= BBG_PATH) return out->state;
	snprintf(out->path_, BBG_PATH, "%s", path);
	bool dir = false;
	bbfs_rc rc = bbfs_stat(path, &dir, NULL);
	if (rc == BBFS_ABSENT) return out->state = BBG_DIR_ABSENT;
	if (rc != BBFS_OK) return out->state;
	out->is_dir = dir;
	const char *leaf = strrchr(path, '/');
	leaf = leaf ? leaf + 1 : path;
	bool named_ours = !strncmp(leaf, ".gen-", 5) && strlen(leaf) > 21 && !strncmp(leaf + 5, g->owner, 16) && leaf[21] == '-';
	if (!dir) return out->state = BBG_DIR_DAMAGED;          /* a file where a folder belongs: no owner to tell */
	if (!g->strong_len) return out->state = BBG_DIR_OURS;
	char record[BBG_PATH];
	unsigned char id_buf[BBG_STRONG_MAX];
	size_t len = 0;
	if (!bbg_path(record, path, BBG_OWNER_RECORD)) return out->state;
	int cid = bbg_owner_id_read(record, id_buf, &len);
	rc = cid == BBG_OWNER_ID_OK ? BBFS_OK : cid == BBG_OWNER_ID_ABSENT ? BBFS_ABSENT : cid == BBG_OWNER_ID_BAD ? BBFS_BAD : BBFS_ERR;
	if (rc == BBFS_ABSENT || rc == BBFS_BAD) out->state = named_ours ? BBG_DIR_DAMAGED : BBG_DIR_FOREIGN;
	else if (rc != BBFS_OK) out->state = BBG_DIR_UNKNOWN;
	else if (len == g->strong_len && !memcmp(id_buf, g->strong, len)) out->state = BBG_DIR_OURS;
	else {
		bool zero = true;
		for (size_t i = 0; i < len; i++) if (id_buf[i]) zero = false;
		out->state = named_ours && (len != g->strong_len || zero) ? BBG_DIR_DAMAGED : BBG_DIR_FOREIGN;
	}
	return out->state;
}

bbg_dir_state bbg_make_dir(const char *path, bbg_dir *out)
{
	memset(out, 0, sizeof *out);
	out->state = BBG_DIR_UNKNOWN;
	if (!path || strlen(path) >= BBG_PATH) return out->state;
	snprintf(out->path_, BBG_PATH, "%s", path);
	bbfs_rc rc = bbfs_mkdir(path);
	if (rc == BBFS_EXISTS) return out->state = BBG_DIR_FOREIGN;   /* not made now: not provably ours */
	if (noted(rc, path, BBG_NAME_ADDED_DIR) != BBFS_OK) return out->state;
	out->is_dir = true;
	return out->state = BBG_DIR_OURS;
}

static bool usable(const bbg_dir *d) { return d && (d->state == BBG_DIR_OURS || d->state == BBG_DIR_DAMAGED); }
static bbfs_rc refused(const bbg_dir *d)
{
	return !d || d->state == BBG_DIR_UNKNOWN ? BBFS_ERR : d->state == BBG_DIR_ABSENT ? BBFS_ABSENT : BBFS_BAD;
}

bbg_dir_state bbg_dir_sub(const bbg_dir *parent, const char *rel, bbg_dir *out)
{
	memset(out, 0, sizeof *out);
	out->state = parent ? parent->state : BBG_DIR_UNKNOWN;
	if (!usable(parent)) return out->state;
	if (!rel || !*rel || !bbg_path(out->path_, parent->path_, rel)) return out->state = BBG_DIR_UNKNOWN;
	bool dir = false;
	bbfs_rc rc = bbfs_stat(out->path_, &dir, NULL);
	if (rc == BBFS_ABSENT) return out->state = BBG_DIR_ABSENT;
	if (rc != BBFS_OK) return out->state = BBG_DIR_UNKNOWN;
	out->is_dir = dir;
	if (!dir) out->state = BBG_DIR_DAMAGED;
	return out->state;
}

bool bbg_dir_child(const bbg_dir *d, const char *rel, char out[BBG_PATH])
{
	return usable(d) && (rel && *rel ? bbg_path(out, d->path_, rel) : snprintf(out, BBG_PATH, "%s", d->path_) < BBG_PATH);
}

bbfs_rc bbg_dir_manifest(const bbg_dir *d, const char *name, bbg_manifest *m)
{
	char path[BBG_PATH];
	memset(m, 0, sizeof *m);
	return bbg_dir_child(d, name, path) ? raw_manifest_read(path, m) : refused(d);
}

bbfs_rc bbg_dir_inventory(const bbg_dir *d, bbg_inv *out)
{
	memset(out, 0, sizeof *out);
	return usable(d) ? raw_inventory(d->path_, out) : refused(d);
}

/* The build's inventory from what its writers reported: one listing of names, no file read. Every staged file must be
 * reported and every reported file (control files aside) staged, or BBFS_BAD. */
bbfs_rc bbg_dir_inventory_given(const bbg_dir *d, const bbg_inv *given, bbg_inv *out)
{
	memset(out, 0, sizeof *out);
	if (!usable(d)) return refused(d);
	unsigned matched = 0, reported = 0;
	for (unsigned i = 0; i < given->n; i++) reported += !bbg_is_control(given->m[i].rel);
	bbfs_rc rc = walk_given(d->path_, "", 0, out, false, given, &matched);
	if (rc == BBFS_OK && matched != reported) rc = BBFS_BAD;   /* reported, but not on the card */
	if (rc != BBFS_OK) bbg_inv_free(out);
	else bbg_inv_sort(out);
	return rc;
}

/* A reported control file's digest (the receipt): 1 found, 0 not reported. */
int bbg_given_control(const bbg_inv *given, const char *rel, uint64_t *size, uint32_t *crc, uint64_t *fnv)
{
	const bbg_member *g = given_member(given, rel);
	if (!g) return 0;
	*size = g->size; *crc = g->crc; *fnv = g->fnv;
	return 1;
}

bbfs_rc bbg_dir_folders(const bbg_dir *d, bbg_inv *out)
{
	memset(out, 0, sizeof *out);
	return usable(d) ? raw_folders(d->path_, out) : refused(d);
}

bbfs_rc bbg_dir_matches(const bbg_dir *d, const bbg_inv *expect)
{
	return usable(d) ? raw_tree_matches(d->path_, expect) : refused(d) == BBFS_ABSENT ? BBFS_BAD : refused(d);
}

bbfs_rc bbg_dir_hash(const bbg_dir *d, const char *rel, uint64_t *size, uint32_t *crc, uint64_t *fnv)
{
	char path[BBG_PATH];
	return bbg_dir_child(d, rel, path) ? bbg_hash(path, size, crc, fnv) : refused(d);
}

bbfs_rc bbg_dir_slurp(const bbg_dir *d, const char *rel, size_t cap, char **out, size_t *len)
{
	char path[BBG_PATH];
	*out = NULL;
	*len = 0;
	return bbg_dir_child(d, rel, path) ? raw_slurp(path, cap, out, len) : refused(d);
}

bbfs_rc bbg_dir_list(const bbg_dir *d, const char *sub, bool (*visit)(const char *, bool, void *), void *context)
{
	char path[BBG_PATH];
	return bbg_dir_child(d, sub, path) ? bbfs_list(path, visit, context) : refused(d);
}

bbfs_rc bbg_dir_stat(const bbg_dir *d, const char *rel, bool *is_dir)
{
	char path[BBG_PATH];
	return bbg_dir_child(d, rel, path) ? bbfs_stat(path, is_dir, NULL) : refused(d);
}

/* A build that never reached its commit (no manifest): its files are copies, the old ones are the truth. */
bbfs_rc bbg_dir_remove(const bbg_dir *d)
{
	return usable(d) ? remove_tree(d->path_, 0) : refused(d);
}

bbfs_rc bbg_dir_park(const bbg_dir *d, const char *rel, const char *backup_dir, const char *label)
{
	char path[BBG_PATH];
	return bbg_dir_child(d, rel, path) ? raw_park(path, backup_dir, label) : refused(d);
}

bbfs_rc bbg_dir_rename(const bbg_dir *d, const char *rel, const char *to)
{
	char path[BBG_PATH];
	if (!bbg_dir_child(d, rel, path)) return refused(d);
	bbfs_rc rc = noted(bbfs_rename(path, to), path, BBG_NAME_REMOVED);
	return rc == BBFS_OK ? noted(rc, to, !rel && d->is_dir ? BBG_NAME_ADDED_DIR : BBG_NAME_ADDED_FILE) : rc;
}

bbfs_rc bbg_dir_rename_child(const bbg_dir *d, const char *from_rel, const char *to_rel)
{
	char to[BBG_PATH];
	return bbg_dir_child(d, to_rel, to) ? bbg_dir_rename(d, from_rel, to) : refused(d);
}

/* Container folders (a system folder, a backup group's Whole/): their names only, never a game's contents. */
bbfs_rc bbg_list_names(const char *container, bool (*visit)(const char *, bool, void *), void *context)
{
	bbfs_rc rc;
	bool (*source)(const char *, bool (*)(const char *, bool, void *), void *, bbfs_rc *) =
		__atomic_load_n(&list_source, __ATOMIC_ACQUIRE);
	if (source && source(container, visit, context, &rc)) return rc;   /* the batch's listing, kept current */
	return bbfs_list(container, visit, context);
}

/* Where another owner's transaction installs (its manifest's live name), for the vacant-name rule only: nothing else
 * in that folder is read. */
bbfs_rc bbg_tx_destination(const char *tx_dir, char live[BBG_PATH])
{
	char path[BBG_PATH];
	bbg_manifest m;
	live[0] = 0;
	if (!bbg_path(path, tx_dir, ".gen.unsettled")) return BBFS_ERR;
	bbfs_rc rc = raw_manifest_read(path, &m);
	if (rc == BBFS_OK) { snprintf(live, BBG_PATH, "%s", m.live); bbg_manifest_free(&m); }
	return rc;
}

/* B's reserved entry in Whole/ (a file of the backup group, not a game folder). */
bbfs_rc bbg_placeholder(const char *path, bool make)
{
	if (!make) {
		bbfs_rc rc = bbfs_unlink(path);
		return rc == BBFS_ABSENT ? BBFS_OK : rc;
	}
	bbfs_file *f;
	bbfs_rc rc = bbfs_create(path, &f);
	return rc == BBFS_OK ? bbfs_close(f) : rc;
}

bbfs_rc bbg_source_size(const char *path, uint64_t *size)
{
	return bbfs_stat(path, NULL, size);
}

/* ---- fences: two independent tokens; credit only when both renames succeed ------------------------------------ */

#endif

#ifndef BB_RESIDENT_MODULE_BUILD
/* The save name recorded in a game folder's generation manifest ("" when none: a folder from before names were
 * recorded). False when the manifest cannot be read or is damaged: no name is guessed. The caller chose the folder
 * (its owner is already known). Read again only after a transaction changed the card. */
bool bbg_folder_save_name(const char *folder, char out[BBG_SAVE_NAME])
{
	out[0] = 0;
	if (!folder || !locks_init()) return false;
	lock(&st->save_name_lock);
	uint32_t now = bbg_changes();
	for (unsigned i = 0; i < 4; i++)
		if (st->names[i].used && st->names[i].changes == now && !strcmp(st->names[i].folder, folder)) {
			memcpy(out, st->names[i].name, BBG_SAVE_NAME);
			unlock(&st->save_name_lock);
			return true;
		}
	unlock(&st->save_name_lock);
	int found = bbg_read_folder_save_name(folder, out);
	if (found <= 0) return found == 0;
	if (strlen(folder) >= BBG_PATH) return true;
	lock(&st->save_name_lock);
	unsigned k = st->next_name++ % 4;
	memcpy(st->names[k].folder, folder, strlen(folder) + 1);
	memcpy(st->names[k].name, out, BBG_SAVE_NAME);
	st->names[k].changes = now;
	st->names[k].used = true;
	unlock(&st->save_name_lock);
	return true;
}

/* Which name each token has now (0 or 1), as the last toggle left it; -1 unknown (boot, or a toggle that failed).
 * Only a hint for which name to rename: a wrong hint is a failed rename, and the names are looked at again. */
static signed char token_at[2] BB_LATE_BSS;
static bool token_known BB_LATE_BSS;

static bool toggle(char token)
{
	char p0[BBG_PATH], p1[BBG_PATH];
	if (snprintf(p0, sizeof p0, "%s/%c0", fence_dir, token) >= (int)sizeof p0 ||
	    snprintf(p1, sizeof p1, "%s/%c1", fence_dir, token) >= (int)sizeof p1)
		return false;
	signed char *at = &token_at[token == 'b'];
	if (token_known && *at >= 0 && bbfs_rename(*at ? p1 : p0, *at ? p0 : p1) == BBFS_OK) {   /* one request a toggle */
		*at = (signed char)!*at;
		return true;
	}
	*at = -1;
	bbfs_rc r0 = bbfs_stat(p0, NULL, NULL), r1 = bbfs_stat(p1, NULL, NULL);
	if (r0 != BBFS_OK && r0 != BBFS_ABSENT) return false;
	if (r1 != BBFS_OK && r1 != BBFS_ABSENT) return false;
	if (r0 == BBFS_ABSENT && r1 == BBFS_ABSENT) {     /* repair: a token with no name */
		bbfs_file *f;
		if (bbfs_create(p0, &f) != BBFS_OK || bbfs_close(f) != BBFS_OK) return false;
		r0 = BBFS_OK;
	} else if (r0 == BBFS_OK && r1 == BBFS_OK) {      /* repair: a token with both names */
		if (bbfs_unlink(p1) != BBFS_OK) return false;
		r1 = BBFS_ABSENT;
	}
	bool ok = r0 == BBFS_OK ? bbfs_rename(p0, p1) == BBFS_OK : bbfs_rename(p1, p0) == BBFS_OK;
	if (ok) *at = r0 == BBFS_OK ? 1 : 0;
	return ok;
}

bool bbg_fence(void)
{
	if (!locks_init() || !fence_dir[0]) return false;
	if (!lock_within(&fence_lock, FENCE_WAIT_MS)) return false;   /* refused: the caller changes nothing more */
	bool ok = toggle('a') && toggle('b');
	__atomic_add_fetch(&st->changes, 1, __ATOMIC_RELEASE);   /* also invalidates the game.id cache: hits and stores require it to match */
	unlock(&fence_lock);
	return ok;
}

/* ---- single-entry read-only game.id cache for card opens ---------------------------------------------------- */
extern bool safe_read_cancelled(const char *path) __attribute__((weak));

static bool owner_id_peek_on_self_locked(void)
{
	if (!st->owner_id_peek_busy) return false;
#ifdef __3DS__
	return st->owner_id_peek_thread == (uintptr_t)threadGetCurrent();
#else
	return pthread_equal(st->owner_id_peek_thread, pthread_self());
#endif
}

static bool owner_id_path_affects(const char *path, const char *folder)
{
	if (!path || !*path || !folder || !*folder) return false;
	size_t fl = strlen(folder), pl = strlen(path);
	while (pl > 1 && path[pl - 1] == '/') pl--;
	while (fl > 1 && folder[fl - 1] == '/') fl--;
	if (pl == fl) return !strncasecmp(path, folder, fl);
	if (pl > fl) return !strncasecmp(path, folder, fl) && path[fl] == '/';
	return !strncasecmp(folder, path, pl) && folder[pl] == '/';
}

void bbg_owner_id_drop(void)
{
	if (!st) return;
	lock(&st->owner_id_lock);
	__atomic_add_fetch(&st->owner_id_writes, 1, __ATOMIC_RELEASE);
	st->owner_id.valid = false;
	st->owner_id.folder[0] = 0;
	unlock(&st->owner_id_lock);
}

void bbg_owner_id_invalidate_path(const char *path)
{
	if (!st || !path || !*path) return;
	lock(&st->owner_id_lock);
	bool hit = (st->owner_id.valid && owner_id_path_affects(path, st->owner_id.folder)) ||
		(st->owner_id_reading && owner_id_path_affects(path, st->owner_id_reading_folder));
	if (hit) {
		__atomic_add_fetch(&st->owner_id_writes, 1, __ATOMIC_RELEASE);
		st->owner_id.valid = false;
		st->owner_id.folder[0] = 0;
	}
	unlock(&st->owner_id_lock);
}

bool bbg_owner_id_peek_enter(void)
{
	if (!locks_init()) return false;
	lock(&st->owner_id_lock);
	bool ok = false;
	if (!st->owner_id_peek_busy) {
		st->owner_id_peek_busy = true;
		st->owner_id_peek_depth = 1;
#ifdef __3DS__
		st->owner_id_peek_thread = (uintptr_t)threadGetCurrent();
#else
		st->owner_id_peek_thread = pthread_self();
#endif
		ok = true;
	} else if (owner_id_peek_on_self_locked()) {
		st->owner_id_peek_depth++;
		ok = true;
	}
	unlock(&st->owner_id_lock);
	return ok;
}

void bbg_owner_id_peek_leave(bool entered)
{
	if (!entered || !st) return;
	lock(&st->owner_id_lock);
	if (owner_id_peek_on_self_locked() && st->owner_id_peek_depth > 0) {
		if (--st->owner_id_peek_depth == 0) st->owner_id_peek_busy = false;
	}
	unlock(&st->owner_id_lock);
}

int bbg_owner_id_read(const char *path, unsigned char out[BBG_STRONG_MAX], size_t *len_out)
{
	*len_out = 0;
	if (!path || !out) return BBG_OWNER_ID_ERR;
	if (safe_read_cancelled && safe_read_cancelled(NULL)) return BBG_OWNER_ID_ERR;
	size_t plen = strlen(path);
	static const char suf[] = "/" BBG_OWNER_RECORD;
	const size_t slen = sizeof suf - 1;
	bool cacheable = st && plen > slen && plen - slen < BBG_PATH && !strcmp(path + plen - slen, suf);
	char folder[BBG_PATH];
	uint32_t changes = 0, writes = 0;
	if (cacheable) {
		memcpy(folder, path, plen - slen);
		folder[plen - slen] = 0;
		changes = bbg_changes();
		lock(&st->owner_id_lock);
		if (!owner_id_peek_on_self_locked()) {
			cacheable = false;
		} else {
			writes = __atomic_load_n(&st->owner_id_writes, __ATOMIC_ACQUIRE);
			if (st->owner_id.valid && st->owner_id.changes == changes && st->owner_id.writes == writes &&
			    !strcmp(st->owner_id.folder, folder)) {
				memcpy(out, st->owner_id.bytes, st->owner_id.len);
				*len_out = st->owner_id.len;
				unlock(&st->owner_id_lock);
				return BBG_OWNER_ID_OK;
			}
			st->owner_id_reading = true;
			memcpy(st->owner_id_reading_folder, folder, plen - slen + 1);
		}
		unlock(&st->owner_id_lock);
	}

	bbfs_file *f = NULL;
#ifdef __3DS__
	extern void log_printf(const char *, ...);
	u64 began = svcGetSystemTick();
#endif
	bbfs_rc rc = bbfs_open_read(path, &f);
#ifdef __3DS__
	int open_err = errno;
	u64 elapsed = svcGetSystemTick() - began;
	if (elapsed > SYSCLOCK_ARM11 / 20)
		log_printf("import: slow safefile op=%s path=%s us=%lu errno=%d\n",
			"fopen(p,mode)", path, (unsigned long)(elapsed / (SYSCLOCK_ARM11 / 1000000)), open_err);
	errno = open_err;
#endif
	unsigned char buf[BBG_STRONG_MAX + 1];
	size_t n = 0;
	if (rc == BBFS_OK) {
		while (n <= BBG_STRONG_MAX) {
			size_t got = 0;
			rc = bbfs_read(f, buf + n, sizeof buf - n, &got);
			if (!got || rc != BBFS_OK) break;
			n += got;
		}
		if (bbfs_close(f) != BBFS_OK && rc == BBFS_OK) rc = BBFS_ERR;
	}
	int res = rc == BBFS_ABSENT ? BBG_OWNER_ID_ABSENT : rc == BBFS_OK ? BBG_OWNER_ID_OK : BBG_OWNER_ID_ERR;
	if (res == BBG_OWNER_ID_OK && (n == 0 || n > BBG_STRONG_MAX)) res = BBG_OWNER_ID_BAD;
	if (res == BBG_OWNER_ID_OK) {
		memcpy(out, buf, n);
		*len_out = n;
	}
	if (cacheable) {
		lock(&st->owner_id_lock);
		if (res == BBG_OWNER_ID_OK && !(safe_read_cancelled && safe_read_cancelled(NULL)) &&
		    changes == bbg_changes() && writes == __atomic_load_n(&st->owner_id_writes, __ATOMIC_ACQUIRE)) {
			memcpy(st->owner_id.folder, folder, plen - slen + 1);
			memcpy(st->owner_id.bytes, buf, n);
			st->owner_id.len = n;
			st->owner_id.changes = changes;
			st->owner_id.writes = writes;
			st->owner_id.valid = true;
		}
		st->owner_id_reading = false;
		st->owner_id_reading_folder[0] = 0;
		unlock(&st->owner_id_lock);
	}
	return res;
}

/* Choosing a vacant live name and committing the transaction that installs there is one step for every owner. The menu
 * thread never waits for it (a move holds it through a whole build): it is told "busy" at once instead. */
static bool on_menu_thread(void)
{
#ifdef __3DS__
	return threadGetCurrent() == NULL;
#elif defined(__linux__)
	return syscall(SYS_gettid) == getpid();
#else
	return false;
#endif
}
bool bbg_names_lock(void)
{
	if (!locks_init()) return false;
	if (on_menu_thread()) { if (!lock_within(&st->name_lock, 0)) return false; }
	else lock(&st->name_lock);
	__atomic_store_n(&st->names_held, true, __ATOMIC_RELEASE);
	return true;
}
void bbg_names_unlock(void) { __atomic_store_n(&st->names_held, false, __ATOMIC_RELEASE); unlock(&st->name_lock); }
bool bbg_names_held(void) { return st && __atomic_load_n(&st->names_held, __ATOMIC_ACQUIRE); }

uint32_t bbg_changes(void)
{
	return st ? __atomic_load_n(&st->changes, __ATOMIC_ACQUIRE) : 0;
}

bool bbg_boot(const char *saves_root)
{
	if (!locks_init()) return false;
	if (!saves_root || !bbg_path(fence_dir, saves_root, ".bb-fence")) return false;
	st->booted = false;
	token_at[0] = token_at[1] = -1;   /* a new run (or card): the first toggle of each token looks at its names */
	token_known = true;
	if (bbg_mkdir_ok(saves_root) != BBFS_OK || bbg_mkdir_ok(fence_dir) != BBFS_OK || !bbg_fence()) {
		fence_dir[0] = 0;
		return false;
	}
	st->booted = true;
	return true;
}

/* The boot fence, once per run, before the first recovery looks at the card (the app's saves root by default). */
bool bbg_ensure_boot(void)
{
	return (locks_init() && st->booted) || bbg_boot(BB_PROGRESS_ROOT);
}

/* ---- leases: one owner per game ------------------------------------------------------------------------------- */

uint32_t bbg_lease_take(const char *owner)
{
	if (!owner || strlen(owner) != 16 || !locks_init()) return 0;
	lock(&lease_lock);
	int free_slot = -1;
	bool taken = false;
	for (int i = 0; i < LEASES; i++) {
		if (!strcmp(leases[i], owner)) taken = true;
		else if (!leases[i][0] && free_slot < 0) free_slot = i;
	}
	uint32_t token = 0;
	if (!taken && free_slot >= 0) {
		token = ++st->next_token ? st->next_token : ++st->next_token;
		snprintf(leases[free_slot], BBG_OWNER, "%s", owner);
		tokens[free_slot] = token;
	}
	unlock(&lease_lock);
	return token;
}

void bbg_lease_drop(const char *owner, uint32_t token)
{
	if (!owner || !token || !locks_init()) return;
	lock(&lease_lock);
	for (int i = 0; i < LEASES; i++)
		if (tokens[i] == token && !strcmp(leases[i], owner)) { leases[i][0] = 0; tokens[i] = 0; }
	unlock(&lease_lock);
}

bool bbg_lease_valid(const char *owner, uint32_t token)
{
	if (!owner || !token || !locks_init()) return false;
	lock(&lease_lock);
	bool held = false;
	for (int i = 0; i < LEASES; i++)
		if (tokens[i] == token && !strcmp(leases[i], owner)) held = true;
	unlock(&lease_lock);
	return held;
}

void bbg_test_reboot(void)
{
	free(st);              /* a process death takes its leases, fence root and locks with it */
	st = NULL;
	token_known = false;
}
#endif
#endif
