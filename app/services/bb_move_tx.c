#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__)
#define __3DS__ 1   /* as bb_move.c: sd_stamp asks the card for a file's time in the module too */
#endif
/* Per-game & per-family transaction journal, full receipt candidate verification,
 * battery seal verification, recovery-namespace checks, and bounded cancellable I/O. */
#pragma GCC optimize("Oz")
#include "bb_move_internal.h"
#include "bb_resync_cache.h"
#include "bb_owner_readers.h"
#include "cold_code.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_slots.h"
#include "history.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>
#include "bb_gen_internal.h"
#include "bb_progress_files.h"
#if !defined(__3DS__) && !defined(__arm__)
#include <pthread.h>
#endif
#ifdef __3DS__
#include <3ds.h>
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#endif

#ifndef BB_USE_FOLDERS_MODULE
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif
#include "sd_stamp.h"   /* after the shim: in the module its card-time call goes through the imports */
/* ---- growable byte buffer ---------------------------------------------------------------------------------- */

bool bbm_buf_reserve(bbm_buf *b, size_t extra)
{
	if (!b) return false;
	if (extra > SIZE_MAX - b->len - 1) return false;
	size_t need = b->len + extra + 1;
	if (need <= b->cap) return true;
	size_t next = b->cap ? b->cap : 256;
	while (next < need) {
		if (next > SIZE_MAX / 2) { next = need; break; }
		next *= 2;
	}
	char *p = realloc(b->data, next);
	if (!p) return false;
	b->data = p;
	b->cap = next;
	return true;
}

bool bbm_buf_add(bbm_buf *b, const void *src, size_t len)
{
	if (!bbm_buf_reserve(b, len)) return false;
	if (len) memcpy(b->data + b->len, src, len);
	b->len += len;
	b->data[b->len] = 0;
	return true;
}

bool bbm_buf_printf(bbm_buf *b, const char *fmt, ...)
{
	va_list ap, ap2;
	va_start(ap, fmt);
	va_copy(ap2, ap);
	int n = vsnprintf(NULL, 0, fmt, ap);
	va_end(ap);
	if (n < 0 || !bbm_buf_reserve(b, (size_t)n)) { va_end(ap2); return false; }
	vsnprintf(b->data + b->len, b->cap - b->len, fmt, ap2);
	va_end(ap2);
	b->len += (size_t)n;
	return true;
}

void bbm_buf_free(bbm_buf *b)
{
	if (!b) return;
	free(b->data);
	b->data = NULL;
	b->len = b->cap = 0;
}

#endif

#ifndef BB_RESIDENT_MODULE_BUILD
/* ---- thread-local cancellation scope ----------------------------------------------------------------------- */

#ifdef __3DS__
/* One scope per thread (a launch's worker and a stuck earlier one keep their own), in a small heap table. */
enum { CANCEL_SLOTS = 4 };
typedef struct { void *thread; bool (*fn)(void *); void *ctx; } cancel_slot;
static cancel_slot *cancel_slots BB_LATE_BSS;
static LightLock cancel_lock;
static bool cancel_ready BB_LATE_BSS;

static cancel_slot *cancel_mine(bool make)
{
	if (!cancel_ready) { LightLock_Init(&cancel_lock); cancel_ready = true; }   /* first use: boot, one thread */
	void *me = getThreadLocalStorage();
	cancel_slot *hit = NULL;
	LightLock_Lock(&cancel_lock);
	if (!cancel_slots && make) cancel_slots = calloc(CANCEL_SLOTS, sizeof *cancel_slots);
	for (unsigned i = 0; cancel_slots && i < CANCEL_SLOTS && !hit; i++)
		if (cancel_slots[i].thread == me) hit = &cancel_slots[i];
	for (unsigned i = 0; cancel_slots && make && i < CANCEL_SLOTS && !hit; i++)
		if (!cancel_slots[i].thread) { hit = &cancel_slots[i]; hit->thread = me; }
	LightLock_Unlock(&cancel_lock);
	return hit;
}

void bbm_cancel_push(bbm_cancel_guard *g, bool (*fn)(void *), void *ctx)
{
	cancel_slot *s = cancel_mine(true);
	g->prev_fn = s ? s->fn : NULL;
	g->prev_ctx = s ? s->ctx : NULL;
	if (s) { s->fn = fn; s->ctx = ctx; }
}

void bbm_cancel_pop(const bbm_cancel_guard *g)
{
	cancel_slot *s = cancel_mine(false);
	if (!s) return;
	s->fn = g->prev_fn;
	s->ctx = g->prev_ctx;
	if (!s->fn) s->thread = NULL;                       /* the slot is free again */
}

bool bbm_cancelled(void)
{
	if (!safe_checkpoint()) return true;
	cancel_slot *s = cancel_mine(false);
	return s && s->fn && s->fn(s->ctx);
}
#else
static _Thread_local bool (*cancel_fn)(void *);
static _Thread_local void *cancel_ctx;

void bbm_cancel_push(bbm_cancel_guard *g, bool (*fn)(void *), void *ctx)
{
	g->prev_fn = cancel_fn;
	g->prev_ctx = cancel_ctx;
	cancel_fn = fn;
	cancel_ctx = ctx;
}

void bbm_cancel_pop(const bbm_cancel_guard *g)
{
	cancel_fn = g->prev_fn;
	cancel_ctx = g->prev_ctx;
}

bool bbm_cancelled(void)
{
	return !safe_checkpoint() || (cancel_fn && cancel_fn(cancel_ctx));
}
#endif
#endif

#ifndef BB_USE_FOLDERS_MODULE


/* ---- chunked cancellable I/O & hashing --------------------------------------------------------------------- */

/* Stream large states in 256 KiB chunks (with 64 KiB and 4 KiB stack fallbacks). */
static unsigned char *move_buffer(uint64_t size, size_t *cap)
{
	if (size <= *cap) return NULL;
	unsigned char *buffer;
	if (size > 65536) {
		size_t n = size < 262144 ? (size_t)size : 262144;
		if ((buffer = malloc(n))) { *cap = n; return buffer; }
	}
	if ((buffer = malloc(65536))) *cap = 65536;
	return buffer;
}

FILE *bbm_open_read_unbuf(const char *path)
{
	FILE *f = fopen(path, "rb");
	if (f) (void)setvbuf(f, NULL, _IONBF, 0);
	return f;
}
uint64_t bbm_fnv1a64_step(uint64_t h, const unsigned char *buf, size_t n)
{
	for (size_t i = 0; i < n; i++) h = (h ^ buf[i]) * 1099511628211ull;
	return h;
}

bool bbm_fingerprint_sample(const char *path, uint64_t size, uint32_t *crc, uint64_t *fnv, bb_resync_sampler *sam)
{
	FILE *f = bbm_cancelled() ? NULL : bbm_open_read_unbuf(path);
	unsigned char stack_buf[4096];
	size_t cap = sizeof stack_buf;
	unsigned char *heap_buf = f ? move_buffer(size, &cap) : NULL;
	unsigned char *buffer = heap_buf ? heap_buf : stack_buf;
	uint64_t total = 0;
	size_t n;
	bool aborted = false;
	*crc = 0u; *fnv = 14695981039346656037ull;
	if (sam) { sam->size = (uint32_t)size; sam->crc = 0u; sam->fnv = 14695981039346656037ull; sam->idx = 0; }
	while (f) {
		if (bbm_cancelled()) { aborted = true; break; }
		size_t want = total < size ? (size - total < cap ? (size_t)(size - total) + 1 : cap) : 1;
		if (!(n = fread(buffer, 1, want, f))) break;
		safe_worker_note(n);
		if (sam && total < size)
			bb_resync_sample_step(sam, (uint32_t)total, buffer, total + n <= size ? n : (size_t)(size - total));
		*crc = (uint32_t)crc32(*crc, buffer, (uInt)n);
		*fnv = bbm_fnv1a64_step(*fnv, buffer, n);
		if ((total += n) > size || n < want) break;
	}
	bool ok = f && !aborted && !ferror(f) && total == size;
	if (f && fclose(f)) ok = false;
	free(heap_buf);
	return ok;
}
bool bbm_fingerprint(const char *path, uint64_t size, uint32_t *crc, uint64_t *fnv) { return bbm_fingerprint_sample(path, size, crc, fnv, NULL); }

bool bbm_copy_and_verify_sample(const char *src, const char *dst, uint64_t size, uint32_t *crc, uint64_t *fnv, bb_resync_sampler *sam)
{
	if (!strcmp(src, dst) || bbm_cancelled()) return false;
	FILE *in = bbm_open_read_unbuf(src);
	if (!in) return false;
	FILE *out = fopen(dst, "wb");
	if (!out) { fclose(in); return false; }
	unsigned char stack_buf[512];
	size_t cap = sizeof stack_buf;
	unsigned char *heap_buf = move_buffer(size, &cap);
	void *output_buffer = safe_output_buffer(out, size);
	unsigned char *buf = heap_buf ? heap_buf : stack_buf;
	uint64_t total = 0, sf = 14695981039346656037ull; uint32_t sc = 0u;
	bool ok = true;
	while (total < size) {
		if (bbm_cancelled()) { ok = false; break; }
		size_t want = (size - total) < cap ? (size_t)(size - total) : cap;
		size_t got = fread(buf, 1, want, in);
		safe_worker_note(got);
		if (got != want || bbm_cancelled() || fwrite(buf, 1, got, out) != got) { ok = false; break; }
		safe_worker_note(got);
		sc = (uint32_t)crc32(sc, buf, (uInt)got);
		sf = bbm_fnv1a64_step(sf, buf, got);
		total += got;
	}
	if (ok && (fgetc(in) != EOF || ferror(in))) ok = false;   /* the source ends here: an error is not its end */
	if (ok && (fflush(out) || fsync(fileno(out)))) ok = false;
	if (fclose(out)) ok = false;
	free(output_buffer);
	if (fclose(in)) ok = false;
	free(heap_buf);
	uint32_t dc = 0; uint64_t df = 0;
	if (!ok || !bbm_fingerprint_sample(dst, size, &dc, &df, sam) || dc != sc || df != sf) {
		(void)unlink(dst);
		return false;
	}
	*crc = sc;
	*fnv = sf;
	bbg_stage_note(dst, size, sc, sf);   /* read back above: the build's manifest takes it (bb_gen.c) */
	return true;
}
bool bbm_copy_and_verify(const char *src, const char *dst, uint64_t size, uint32_t *crc, uint64_t *fnv) { return bbm_copy_and_verify_sample(src, dst, size, crc, fnv, NULL); }

/* The file holds exactly these bytes: read back whole, in one read (a receipt is padded to 12 KiB, a family's to 64). */
static bool reads_back_whole(const char *path, const void *data, size_t size)
{
	unsigned char *back = malloc(size + 1);
	FILE *f = back ? bbm_open_read_unbuf(path) : NULL;
	bool ok = f && fread(back, 1, size + 1, f) == size && !ferror(f) && !memcmp(back, data, size);   /* EOF, not an error */
	if (f && fclose(f)) ok = false;
	free(back);
	return ok;
}

bool bbm_write_stage_verified(const char *path, const void *data, size_t size)
{
	if (bbm_cancelled()) return false;
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);   /* a fresh name only: never truncates a copy */
	FILE *f = fd < 0 ? NULL : fdopen(fd, "wb");
	if (!f) { if (fd >= 0) close(fd); return false; }
	bool ok = fwrite(data, 1, size, f) == size && !fflush(f) && !fsync(fileno(f));
	if (fclose(f)) ok = false;
	if (!ok || !reads_back_whole(path, data, size)) { (void)unlink(path); return false; }
	bbg_stage_note(path, size, (uint32_t)crc32(crc32(0, NULL, 0), data, (uInt)size),
		bbm_fnv1a64_step(14695981039346656037ull, data, size));   /* equal to the card's bytes, read back */
	safe_worker_note(size ? size : 1);
	return true;
}

bool bbm_make_parents(const char *path)
{
	char dir[SAFE_PATH_CAP];
	if (snprintf(dir, sizeof dir, "%s", path) >= (int)sizeof dir) return false;
	char *slash = strrchr(dir, '/');
	if (!slash) return true;
	*slash = 0;
	return !mkdir(dir, 0777) || errno == EEXIST;
}

/* ---- owner tags & directory helper ------------------------------------------------------------------------- */

bool bbm_game_owner_tag_mem(const void *bytes, size_t len, char out[64])
{
	if (!bytes || !len || len > 256) return false;
	uint32_t crc = (uint32_t)crc32(0, bytes, (uInt)len);
	uint64_t fnv = bbm_fnv1a64_step(14695981039346656037ull, bytes, len);
	return snprintf(out, 64, "game-%08x-%016llx", (unsigned)crc, (unsigned long long)fnv) < 64;
}

bool bbm_game_owner_tag(const char *folder, char out[64])
{
	char id_path[SAFE_PATH_CAP];
	struct stat st;
	if (!folder || !*folder || snprintf(id_path, sizeof id_path, "%s/game.id", folder) >= (int)sizeof id_path)
		return false;
	unsigned char cached[BBG_STRONG_MAX];
	size_t cached_len = 0;
	int cid = bbg_owner_id_read(id_path, cached, &cached_len);
	if (cid == BBG_OWNER_ID_OK) return bbm_game_owner_tag_mem(cached, cached_len, out);
	if (cid == BBG_OWNER_ID_ABSENT || cid == BBG_OWNER_ID_ERR) return false;
	if (stat(id_path, &st) || !S_ISREG(st.st_mode) || st.st_size <= 0 || st.st_size > 256)
		return false;
	uint32_t crc;
	uint64_t fnv;
	if (!bbm_fingerprint(id_path, (uint64_t)st.st_size, &crc, &fnv)) return false;
	return snprintf(out, 64, "game-%08x-%016llx", (unsigned)crc, (unsigned long long)fnv) < 64;
}

bool bbm_family_owner_tag(const char *dest, char out[64])
{
	if (!dest || !*dest) return false;
	const char *leaf = strrchr(dest, '/');
	leaf = leaf ? leaf + 1 : dest;
	if (!*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..") || strpbrk(leaf, " \t\r\n")) return false;
	return snprintf(out, 64, "family-%s", leaf) < 64;
}

bool bbm_dir_is_populated(const char *path)
{
	DIR *dir = opendir(path);
	if (!dir) return errno != ENOENT;
	bool has = false;
	for (;;) {
		errno = 0;
		struct dirent *e = readdir(dir);
		if (!e) { if (errno) has = true; break; }
		if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) { has = true; break; }
	}
	closedir(dir);
	return has;
}

/* ---- full safefile recovery namespace (.tmp, .rep, .bad, .bad2..bad99, candidate combinations) ------------- */

static bool is_bad_ext(const char *s)
{
	if (strncasecmp(s, ".bad", 4)) return false;
	if (!s[4]) return true;
	if (!s[5]) return s[4] >= '2' && s[4] <= '9';
	return s[4] >= '1' && s[4] <= '9' && s[5] >= '0' && s[5] <= '9' && !s[6];
}

static bool is_single_defer_ext(const char *s)
{
	return !strcasecmp(s, ".tmp") || !strcasecmp(s, ".rep") || is_bad_ext(s);
}

bool bbm_is_recovery_suffix(const char *suf)
{
	if (!suf || !*suf) return false;
	if (is_single_defer_ext(suf)) return true;
	if (!strncasecmp(suf, ".bak", 4) && is_single_defer_ext(suf + 4)) return true;
	if (!strncasecmp(suf, ".tmp", 4) && is_bad_ext(suf + 4)) return true;
	return false;
}

bool bbm_strip_recovery_suffix(const char *name, char *out, size_t cap)
{
	if (!name || !out || !cap || snprintf(out, cap, "%s", name) >= (int)cap) return false;
	for (unsigned pass = 0; pass < 2; pass++) {
		size_t len = strlen(out);
		const char *dot = strrchr(out, '.');
		if (!dot || dot == out) break;
		if (!strcasecmp(dot, ".bak") || is_single_defer_ext(dot)) {
			out[len - strlen(dot)] = 0;
		} else {
			break;
		}
	}
	return true;
}

typedef struct {
	const char *leaf;
	size_t leaf_len;
	bool active, parked, primary, backup;
} rec_visit_ctx;

static bool rec_visit_cb(const char *name, bool is_dir, uint64_t size, void *ctx)
{
	(void)is_dir; (void)size;
	rec_visit_ctx *r = ctx;
	if (strncasecmp(name, r->leaf, r->leaf_len)) return true;
	const char *suf = name + r->leaf_len;
	if (!*suf) r->primary = true;
	else if (!strcasecmp(suf, ".bak")) r->backup = true;
	else if (bbm_is_recovery_suffix(suf)) {
		/* a parked damaged copy (.bad, .bak.bad2, .tmp.bad ...) is passive; .tmp / .rep are a write in flight */
		const char *last = strrchr(suf, '.');
		if (last && is_bad_ext(last)) r->parked = true;
		else r->active = true;
	}
	return true;
}

/* The released reader's view of an old file's names: 1 when the move must wait (a write in flight, or only parked
 * damaged copies with no usable primary or backup beside them), 0 when its copies can be read (a parked .bad beside a
 * usable primary or backup stays where it is), -1 when the folder cannot be read. */
int bbm_has_recovery_for(const char *path, bool use_cache)
{
	const char *slash = strrchr(path, '/');
	if (!slash || !slash[1]) return -1;
	char dir[SAFE_PATH_CAP];
	size_t dlen = (size_t)(slash - path);
	if (dlen >= sizeof dir) return -1;
	memcpy(dir, path, dlen);
	dir[dlen] = 0;
	rec_visit_ctx rc = {.leaf = slash + 1, .leaf_len = strlen(slash + 1)};
	if (use_cache && bbm_batch_cache_active()) {
		if (!bbm_cache_visit(dir, rec_visit_cb, &rc)) return -1;
	} else {
		DIR *d = opendir(dir);
		if (!d) return errno == ENOENT ? 0 : -1;
		int res = 0;
		for (;;) {
			errno = 0;
			struct dirent *e = readdir(d);
			if (!e) { if (errno) res = -1; break; }
			(void)rec_visit_cb(e->d_name, false, 0, &rc);
		}
		if (closedir(d) || res) return -1;
	}
	return rc.active || (rc.parked && !rc.primary && !rc.backup) ? 1 : 0;
}

/* ---- battery seal verification ----------------------------------------------------------------------------- */

bool bbm_battery_seal_path(const char *battery_path, char out[SAFE_PATH_CAP])
{
	if (!battery_path || !bbp_new_state_base(battery_path)) return false;
	const char *slash = strrchr(battery_path, '/');
	size_t len = slash ? strlen(slash + 1) : 0;                   /* a slot's one in-game save, "<name>.sav" */
	if (len <= 4 || strcmp(slash + 1 + len - 4, ".sav")) return false;
	return snprintf(out, SAFE_PATH_CAP, "%.*s/" BBP_BATTERY_SEAL_NAME,
		(int)(slash - battery_path), battery_path) < SAFE_PATH_CAP;
}

void bbm_battery_seal_fill(bbp_battery_seal *s, uint64_t psize, uint32_t pcrc, uint64_t pfnv,
	uint64_t nsize, uint32_t ncrc, uint64_t nfnv)
{
	memset(s, 0, sizeof *s);
	memcpy(s->magic, BBP_BATTERY_SEAL_MAGIC, 8);
	s->prev_size = psize; s->prev_crc = pcrc; s->prev_fnv = pfnv;
	s->next_size = nsize; s->next_crc = ncrc; s->next_fnv = nfnv;
	s->crc = (uint32_t)crc32(0, (const Bytef *)s, offsetof(bbp_battery_seal, crc));
}

static bool seal_buf_valid(const bbp_battery_seal *s)
{
	return !memcmp(s->magic, BBP_BATTERY_SEAL_MAGIC, 8) &&
		s->crc == (uint32_t)crc32(0, (const Bytef *)s, offsetof(bbp_battery_seal, crc));
}

int bbm_battery_seal_check(const char *battery_path, uint64_t size, uint32_t crc, uint64_t fnv,
	bool *had_seal_out)
{
	if (had_seal_out) *had_seal_out = false;
	char sp[SAFE_PATH_CAP];
	if (!bbm_battery_seal_path(battery_path, sp)) return 1;
	bool any_present = false, any_unreadable = false;
	for (safe_source_t s = SAFE_CURRENT; s <= SAFE_TEMP; s++) {
		char cand[SAFE_PATH_CAP];
		if (!safe_candidate_path(cand, sp, s)) return -1;
		bbp_battery_seal rec;
		safe_name_t st = safe_read_exact(cand, &rec, sizeof rec);
		if (st == SAFE_NAME_ABSENT) continue;
		any_present = true;
		if (st == SAFE_NAME_PRESENT && seal_buf_valid(&rec)) {
			if (had_seal_out) *had_seal_out = true;
			bool ok = (rec.next_size == size && rec.next_crc == crc && rec.next_fnv == fnv) ||
			          (rec.prev_size == size && rec.prev_crc == crc && rec.prev_fnv == fnv);
			return ok ? 1 : 0;
		}
		if (st == SAFE_NAME_UNREADABLE && errno != 0 && errno != ENOENT) any_unreadable = true;
	}
	if (any_present || any_unreadable) {
		if (had_seal_out) *had_seal_out = true;
		return -1;
	}
	return 1;
}

bool bbm_battery_seal_write(const char *battery_path)
{
	char sp[SAFE_PATH_CAP];
	struct stat st;
	if (!bbm_battery_seal_path(battery_path, sp) || stat(battery_path, &st) || !S_ISREG(st.st_mode))
		return false;
	uint32_t c = 0;
	uint64_t f = 0;
	if (!bbm_fingerprint(battery_path, (uint64_t)st.st_size, &c, &f)) return false;
	bbp_battery_seal seal;
	bbm_battery_seal_fill(&seal, (uint64_t)st.st_size, c, f, (uint64_t)st.st_size, c, f);
	const safe_format_t fmt = {.size = sizeof seal, .head = sizeof seal};
	return safe_write(sp, &fmt, &seal, true);
}

/* ---- receipt parsing, full-candidate verification & dynamic growth ----------------------------------------- */

void bbm_receipt_free(bbm_receipt_data *rd)
{
	if (!rd) return;
	free(rd->records);
	bbm_buf_free(&rd->ring);
	memset(rd, 0, sizeof *rd);
}

bool bbm_receipt_add_record(bbm_receipt_data *rd, const bbm_record *rec)
{
	if (rd->record_count == rd->record_cap) {
		unsigned next = rd->record_cap ? rd->record_cap * 2 : 32;
		bbm_record *p = realloc(rd->records, (size_t)next * sizeof *p);
		if (!p) return false;
		rd->records = p;
		rd->record_cap = next;
	}
	rd->records[rd->record_count++] = *rec;
	return true;
}

static void plan_tally(bb_move_plan *plan, const char *rel)
{
	if (!plan) return;
	bb_plan_kind kind = bbm_file_kind(rel);
	if ((unsigned)kind >= BB_PLAN_KIND_COUNT) return;
	plan->files++;
	plan->kinds_mask |= (1u << (unsigned)kind);
	plan->by_kind[kind]++;
}

static bool parse_f_line(const char *p, size_t len, bool kept_only, bbm_receipt_data *rd, bb_move_plan *plan)
{
	char fline[BBM_OLD_MAX + BBM_NAME_MAX + 96];
	if (len >= sizeof fline) return false;
	memcpy(fline, p, len);
	fline[len] = 0;
	unsigned long long size = 0, stamp = 0, fnv = 0;
	unsigned crc = 0;
	int at = 0;
	char *tab = strchr(fline, '\t');
	if (!tab || sscanf(fline + 2, "%llu %llu %x %llx %n", &size, &stamp, &crc, &fnv, &at) < 4 ||
	    at <= 0 || tab <= fline + 2 + at)
		return false;
	size_t old_len = (size_t)(tab - (fline + 2 + at));
	size_t rel_len = strlen(tab + 1);
	if (!old_len || old_len >= BBM_OLD_MAX || !rel_len || rel_len >= BBM_NAME_MAX) return false;
	if (rd) {
		bbm_record r = {.size = size, .stamp = stamp, .crc = crc, .fnv = fnv, .kept_only = kept_only};
		memcpy(r.old, fline + 2 + at, old_len);
		r.old[old_len] = 0;
		memcpy(r.rel, tab + 1, rel_len + 1);
		if (!bbm_receipt_add_record(rd, &r)) return false;
	}
	if (!kept_only) plan_tally(plan, tab + 1);
	return true;
}

static bool verify_receipt_buf(const char *data, size_t cap, const char *expected_owner,
	bbm_receipt_data *rd, bb_move_plan *plan)
{
	if (!data || !expected_owner || !*expected_owner || cap < 32 || memcmp(data, "BBMOVE3\n", 8))
		return false;
	const char *p = data + 8, *end = data + cap;
	bool saw_owner = false, saw_end = false;
	while (p < end) {
		if (!*p) break;
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		if (!nl) return false;
		size_t len = (size_t)(nl - p);
		if (!saw_owner) {
			if (len < 3 || p[0] != 'O' || p[1] != ' ' ||
			    len - 2 != strlen(expected_owner) || memcmp(p + 2, expected_owner, len - 2))
				return false;
			saw_owner = true;
			p = nl + 1;
			continue;
		}
		if (len >= 2 && p[0] == 'E' && p[1] == ' ') {
			char eline[64];
			if (len >= sizeof eline) return false;
			memcpy(eline, p, len);
			eline[len] = 0;
			unsigned ecrc = 0;
			unsigned long long efnv = 0;
			int consumed = 0;
			if (sscanf(eline, "E %8x %16llx%n", &ecrc, &efnv, &consumed) != 2 || (size_t)consumed != len)
				return false;
			size_t body_len = (size_t)(p - data);
			uint32_t want_crc = (uint32_t)crc32(0, (const Bytef *)data, (uInt)body_len);
			uint64_t want_fnv = bbm_fnv1a64_step(14695981039346656037ull, (const unsigned char *)data, body_len);
			if (ecrc != want_crc || (uint64_t)efnv != want_fnv) return false;
			for (const char *z = nl + 1; z < end; z++)
				if (*z != 0) return false;
			saw_end = true;
			break;
		}
		if (len >= 2 && (p[0] == 'F' || p[0] == 'K') && p[1] == ' ') {
			if (!parse_f_line(p, len, p[0] == 'K', rd, plan)) return false;
		} else if (len == 7 && !memcmp(p, "M first", 7)) {
			if (rd) rd->first_move = true;
		} else if (len >= 2 && p[0] == 'R' && p[1] == ' ') {
			if (rd && (!bbm_buf_add(&rd->ring, p, len) || !bbm_buf_add(&rd->ring, "\n", 1))) return false;
			if (plan) {
				char rname[BBM_NAME_MAX];
				size_t rlen = len - 2;
				if (rlen < sizeof rname) {
					memcpy(rname, p + 2, rlen);
					rname[rlen] = 0;
					plan_tally(plan, rname);
				}
			}
		} else {
			return false;
		}
		p = nl + 1;
	}
	return saw_owner && saw_end;
}

/* A restore's receipt (bb_gen.h carry_receipt): whole and this game's, then copied without its "M first" line (the
 * restored generation is not the first move: its released-layout claim is never made again), sealed again. */
bool bbm_carry_receipt(const bbg_game *g, const void *in, size_t len, void **out, size_t *out_len)
{
	char owner[64];
	*out = NULL;
	*out_len = 0;
	if (!g || !in || !len || !g->strong_len || !bbm_game_owner_tag_mem(g->strong, g->strong_len, owner) ||
	    !verify_receipt_buf(in, len, owner, NULL, NULL))
		return false;
	bbm_buf note = {0};
	const char *p = in, *end = p + len;
	bool ok = true;
	while (ok && p < end && *p) {
		const char *nl = memchr(p, '\n', (size_t)(end - p));
		size_t n = (size_t)(nl - p);
		if (n >= 2 && p[0] == 'E' && p[1] == ' ') break;      /* the old seal: sealed again below */
		if (!(n == 7 && !memcmp(p, "M first", 7))) ok = bbm_buf_add(&note, p, n + 1);
		p = nl + 1;
	}
	if (!ok || !bbm_finalize_receipt_buf(&note, NULL, BBM_NOTE_MIN)) { bbm_buf_free(&note); return false; }
	*out = note.data;
	*out_len = note.len;
	return true;
}

char *bbm_slurp_bounded(const char *path, size_t max_bytes, size_t *len_out, bool *absent_out)
{
	*len_out = 0;
	*absent_out = false;
	struct stat st;
	if (stat(path, &st)) {
		*absent_out = (errno == ENOENT);
		return NULL;
	}
	if (!S_ISREG(st.st_mode) || st.st_size <= 0 || (size_t)st.st_size > max_bytes) return NULL;
	size_t len = (size_t)st.st_size;
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	char *buf = malloc(len);
	bool ok = buf && fread(buf, 1, len, f) == len && fgetc(f) == EOF && !ferror(f);
	if (fclose(f)) ok = false;
	if (!ok) { free(buf); return NULL; }
	*len_out = len;
	return buf;
}

/* Fully verify EVERY receipt candidate (current, .new, .bak, .tmp) BEFORE selecting one (Case B & Trace 9).
 * Returns 1 if a candidate verified, 0 if all four are ENOENT, -1 if any candidate failed verification or I/O. */
static int load_verified_receipt_owner(const char *folder, const char *owner, bbm_receipt_data *rd,
	bb_move_plan *plan, bool *from_fallback)
{
	static const char *const cand_sfx[4] = {"", ".new", ".bak", ".tmp"};
	char receipt[SAFE_PATH_CAP];
	bool saw_any = false;
	if (plan) memset(plan, 0, sizeof *plan);
	if (from_fallback) *from_fallback = false;
	if (!folder || !*folder || snprintf(receipt, sizeof receipt, "%s/" BBM_RECEIPT, folder) >= (int)sizeof receipt)
		return -1;
	for (unsigned idx = 0; idx < 4; idx++) {
		char cand[SAFE_PATH_CAP];
		if (snprintf(cand, sizeof cand, "%s%s", receipt, cand_sfx[idx]) >= (int)sizeof cand) return -1;
		size_t len = 0;
		bool absent = false;
		char *raw = bbm_slurp_bounded(cand, BBM_RECEIPT_MAX, &len, &absent);
		if (!raw) {
			if (absent) continue;
			saw_any = true;
			struct stat st;
			if (stat(cand, &st) && errno != ENOENT) return -1;
			continue;
		}
		saw_any = true;
		bbm_receipt_data tmp_rd = {0};
		bb_move_plan tmp_plan = {0};
		bool ok = verify_receipt_buf(raw, len, owner, rd ? &tmp_rd : NULL, plan ? &tmp_plan : NULL);
		free(raw);
		if (ok) {
	if (rd) { bbm_receipt_free(rd); *rd = tmp_rd; snprintf(rd->owner_tag, sizeof rd->owner_tag, "%s", owner); }
			else bbm_receipt_free(&tmp_rd);
			if (plan) { *plan = tmp_plan; plan->receipted = plan->files; }
			if (from_fallback) *from_fallback = (idx != 0);
			return 1;
		}
		bbm_receipt_free(&tmp_rd);
	}
	return saw_any ? -1 : 0;
}

bool bbm_load_verified_receipt(const char *folder, bool is_family, bbm_receipt_data *rd,
	bb_move_plan *plan, bool *from_fallback)
{
	char owner[64];
	if (plan) memset(plan, 0, sizeof *plan);
	if (from_fallback) *from_fallback = false;
	if (!folder || !*folder || !(is_family ? bbm_family_owner_tag(folder, owner) : bbm_game_owner_tag(folder, owner)))
		return false;
	return load_verified_receipt_owner(folder, owner, rd, plan, from_fallback) == 1;
}

int bbm_receipt_state_load(const char *folder, bbm_receipt_data *rd, bool *from_fallback)
{
	char owner[64];
	if (!folder || !*folder || !bbm_game_owner_tag(folder, owner)) return -1;
	return load_verified_receipt_owner(folder, owner, rd, NULL, from_fallback);
}
int bbm_receipt_state(const char *folder) { return bbm_receipt_state_load(folder, NULL, NULL); }

bool bbm_receipt_bytes_ok(const bbm_buf *note, const char *owner_tag) { return verify_receipt_buf(note->data, note->len, owner_tag, NULL, NULL); }
bool bbm_write_receipt_checked(const char *dir, const bbm_buf *note, const char *owner_tag)
{
	char receipt[SAFE_PATH_CAP];
	return bbm_receipt_bytes_ok(note, owner_tag) &&
		snprintf(receipt, sizeof receipt, "%s/" BBM_RECEIPT, dir) < (int)sizeof receipt &&
		bbm_write_stage_verified(receipt, note->data, note->len);
}

bool bbm_finalize_receipt_buf(bbm_buf *note, const bbm_buf *ring, size_t min_padded_size)
{
	if (ring && ring->len && !bbm_buf_add(note, ring->data, ring->len)) return false;
	uint32_t bcrc = (uint32_t)crc32(0, (const Bytef *)note->data, (uInt)note->len);
	uint64_t bfnv = bbm_fnv1a64_step(14695981039346656037ull, (const unsigned char *)note->data, note->len);
	if (!bbm_buf_printf(note, "E %08x %016llx\n", (unsigned)bcrc, (unsigned long long)bfnv)) return false;
	if (note->len < min_padded_size) {
		size_t pad = min_padded_size - note->len;
		if (!bbm_buf_reserve(note, pad)) return false;
		memset(note->data + note->len, 0, pad);
		note->len = min_padded_size;
	}
	return note->len >= 32 && note->len <= BBM_RECEIPT_MAX;
}

const char *bbm_kind_ext(const char *path)
{
	const char *slash = strrchr(path, '/');
	const char *dot = strrchr(slash ? slash : path, '.');
	return (dot && dot[1]) ? dot : ".dat";
}

/* ---- the old files a cartridge move must account for (bbm_game.left_behind) ---------------------------------- */

#ifdef BB_RESIDENT_MODULE_BUILD
#define leftover_log(...) log_printf(__VA_ARGS__)
#else
void log_printf(const char *fmt, ...) __attribute__((weak, format(printf, 1, 2)));
#define leftover_log(...) do { if (log_printf) log_printf(__VA_ARGS__); } while (0)
#endif

/* The old-layout path of the i-th kind the cartridge walk carries (bb_move.c walk_family, same order; "" for a kind
 * this system does not have); false after the last. */
static bool walked_old_path(const bbm_game *g, unsigned i, char *out, size_t cap)
{
	static const char *const sfx[3] = {"", ".thm", ".time"};
	const unsigned cards = (BB_SLOT_LAST + 1) * 3;
	bbp_game b = *g->old;
	int r;
	if (i == 0) r = bbp_path(out, cap, BBP_BATTERY, &b, 0, NULL);
	else if (i == 1) r = bbp_path(out, cap, BBP_RTC, &b, 0, NULL);
	else if (i < 2 + cards) r = bbp_path(out, cap, BBP_POSTCARD, &b, (i - 2) / 3, sfx[(i - 2) % 3]);
	else if (i - 2 - cards < 3) {
		unsigned k = i - 2 - cards;      /* settings, controls, cheats */
		bbp_kind kind = k == 2 ? BBP_CHEATS : k == 0 && g->settings_in_config ? BBP_CONFIG_GAME : BBP_PROFILE;
		if (kind == BBP_PROFILE && g->profile_key) b.key = g->profile_key;
		r = bbp_path(out, cap, kind, &b, 0, k == 2 ? NULL : k == 0 ? "settings" : "controls");
	} else return false;
	if (r < 0 || r >= (int)cap) *out = 0;
	return true;
}

static bool named_after(const char *name, const char *key)
{
	size_t k = key ? strlen(key) : 0;
	return k && !strncasecmp(name, key, k) && (name[k] == '.' || name[k] == '-');
}

typedef struct {
	const bbm_game *game;
	const char *dir;
	bool unknown;
	char first[BBM_NAME_MAX];
} leftover_ctx;

/* Names compare without case: on the card's FAT "x.SAV" is the file the game opens as "x.sav". */
static bool accounted(const bbm_game *g, const char *dir, const char *name)
{
	char base[BBM_NAME_MAX], path[SAFE_PATH_CAP];
	if (!bbm_strip_recovery_suffix(name, base, sizeof base)) return false;
	size_t len = strlen(base), d = strlen(dir), key = strlen(g->old->key);
	for (const char *const *s = g->left_behind->stages; s && *s; s++) {
		size_t t = strlen(*s);
		if (len > t && !strcasecmp(base + len - t, *s)) { base[len - t] = 0; break; }
	}
	for (const char *const *r = g->left_behind->records; r && *r; r++)
		if (!strncasecmp(base, g->old->key, key) && !strcasecmp(base + key, *r)) return true;
	for (unsigned i = 0; walked_old_path(g, i, path, sizeof path); i++)
		if (*path && !strncasecmp(path, dir, d) && path[d] == '/' && !strcasecmp(path + d + 1, base)) return true;
	return false;
}

static bool leftover_visit(const char *name, bool is_dir, uint64_t size, void *context)
{
	(void)size;
	leftover_ctx *c = context;
	const bbm_game *g = c->game;
	if (c->unknown || (!named_after(name, g->old->key) && !named_after(name, g->profile_key))) return true;
	if (is_dir) {
		/* A published postcard Toss journal ("<file>.toss-journal") that boot could not finish holds a postcard's
		 * bytes: the move waits (fail closed). Its scratch "<file>.toss-journal.initN" is inert: skipped. */
		size_t n = strlen(name), t = sizeof ".toss-journal" - 1;
		if (n > t && !strcasecmp(name + n - t, ".toss-journal")) {
			c->unknown = true;
			snprintf(c->first, sizeof c->first, "%s", name);
		}
		return true;
	}
	if (!accounted(g, c->dir, name)) {
		c->unknown = true;
		snprintf(c->first, sizeof c->first, "%s", name);
	}
	return true;
}

bool bbm_old_files_accounted(const bbm_game *g)
{
	if (!g || !g->left_behind || g->item || !g->old || !g->old->key) return true;
	enum { DIRS = 8 };
	char dirs[DIRS][SAFE_PATH_CAP], path[SAFE_PATH_CAP];
	unsigned nd = 0;
	for (unsigned i = 0; walked_old_path(g, i, path, sizeof path); i++) {
		char *slash = *path ? strrchr(path, '/') : NULL;
		if (!slash) continue;
		*slash = 0;
		unsigned j = 0;
		while (j < nd && strcmp(dirs[j], path)) j++;
		if (j == nd && nd < DIRS) snprintf(dirs[nd++], SAFE_PATH_CAP, "%s", path);
	}
	for (unsigned j = 0; j < nd; j++) {
		leftover_ctx c = {.game = g, .dir = dirs[j]};
		if (bbm_batch_cache_active()) {
			if (!bbm_cache_visit(dirs[j], leftover_visit, &c)) return false;
		} else {
			DIR *dir = opendir(dirs[j]);
			if (!dir) {
				if (errno == ENOENT) continue;
				return false;
			}
			bool ok = true;
			for (;;) {
				errno = 0;
				struct dirent *e = readdir(dir);
				if (!e) { ok = !errno; break; }
				/* a folder named after the game (0.9.5's Toss scratch "<key>.stateN.toss-journal.initN") is never
				 * carried nor in the way: the listing's type says so, no stat */
				leftover_visit(e->d_name, e->d_type == DT_DIR, 0, &c);
			}
			closedir(dir);
			if (!ok) return false;
		}
		if (c.unknown) {
			leftover_log("move: %s/%s is not a file the move knows: %s stays in the old folders\n", dirs[j], c.first,
				g->old->key);
			return false;
		}
	}
	return true;
}

bool bbm_item_add(old_item **v, unsigned *n, unsigned *cap, const char *src, const char *rel, uint64_t size,
	uint64_t stamp, uint32_t crc, uint64_t fnv, time_t mtime)
{
	if (*n == *cap) {
		unsigned next = *cap ? *cap * 2 : 32;
		old_item *p = realloc(*v, (size_t)next * sizeof *p);
		if (!p) return false;
		*v = p;
		*cap = next;
	}
	old_item *it = &(*v)[(*n)++]; memset(it, 0, sizeof *it);
	if (snprintf(it->src, sizeof it->src, "%s", src) >= (int)sizeof it->src ||
	    snprintf(it->rel, sizeof it->rel, "%s", rel) >= (int)sizeof it->rel)
		return false;
	it->size = size; it->stamp = stamp; it->crc = crc; it->fnv = fnv; it->mtime = mtime;
	return true;
}

/* One file of the fresh inventory, stat'ed on the card now (never the batch cache). Absent: nothing to add. */
static bool fresh_add(old_item **v, unsigned *n, unsigned *cap, const char *path)
{
	struct stat st;
	if (stat(path, &st)) return errno == ENOENT;
	return S_ISREG(st.st_mode) &&
		bbm_item_add(v, n, cap, path, "", (uint64_t)st.st_size, sd_stamp(path, &st), 0, 0, st.st_mtime);
}

typedef bool (*fresh_item_fn)(unsigned, char *, size_t, char *, size_t, void *);

/* An item list (PlayStation, the Drawings and Settings families): every listed file and its .bak, stat'ed now. */
static bool fresh_items(fresh_item_fn item, void *context, old_item **v, unsigned *n, unsigned *cap)
{
	char from[SAFE_PATH_CAP], rel[BBM_NAME_MAX], bak[SAFE_PATH_CAP];
	for (unsigned i = 0; item(i, from, sizeof from, rel, sizeof rel, context); i++)
		if (snprintf(bak, sizeof bak, "%s.bak", from) >= (int)sizeof bak || !fresh_add(v, n, cap, from) ||
		    !fresh_add(v, n, cap, bak))
			return false;
	return true;
}

/* An item adapter's old backup rings (bbm_game.ring_source), every file listed now. */
static bool fresh_rings(const bbm_game *g, old_item **v, unsigned *n, unsigned *cap)
{
	char dir[SAFE_PATH_CAP], path[SAFE_PATH_CAP];
	bbm_ring_rename rename;
	for (unsigned i = 0; g->ring_source && g->ring_source(i, dir, sizeof dir, &rename, g->item_context); i++) {
		DIR *d = dir[0] ? opendir(dir) : NULL;
		if (!d) {
			if (!dir[0] || errno != ENOENT) return false;
			continue;
		}
		bool ok = true;
		for (struct dirent *e; ok;) {
			errno = 0;
			if (!(e = readdir(d))) { ok = !errno; break; }
			if (e->d_name[0] == '.' || strlen(e->d_name) >= BBM_NAME_MAX) continue;
			struct stat st;
			ok = snprintf(path, sizeof path, "%s/%s", dir, e->d_name) < (int)sizeof path && !stat(path, &st);
			if (ok && S_ISREG(st.st_mode))
				ok = bbm_item_add(v, n, cap, path, "", (uint64_t)st.st_size, sd_stamp(path, &st), 0, 0, st.st_mtime);
		}
		if (closedir(d)) ok = false;
		if (!ok) return false;
	}
	return true;
}

/* A cartridge game: every file the move measured or carried, stat'ed now. No listing: what a Setup batch lists, it lists
 * once (the batch cache, names only); a file that appeared since is not moved, and the next launch finds it beside the
 * receipt and asks (bbm_resync). Strays named after the game are refused before the copy (bbm_old_files_accounted). */
static bool fresh_cartridge(const old_item *measured, unsigned nm, const old_item *carried, unsigned nc, old_item **v,
	unsigned *n, unsigned *cap)
{
	for (unsigned k = 0; k < nm + nc; k++) {
		const char *src = k < nm ? measured[k].src : carried[k - nm].src;
		bool seen = false;
		for (unsigned i = 0; i < *n && !seen; i++) seen = !strcasecmp((*v)[i].src, src);
		if (!seen && !fresh_add(v, n, cap, src)) return false;
	}
	return true;
}

static const old_item *find_old(const old_item *v, unsigned n, const char *src)
{
	for (unsigned i = 0; i < n; i++)
		if (!strcasecmp(v[i].src, src)) return &v[i];
	return NULL;
}

bool bbm_fresh_old_files_same(const bbm_game *g, const bbm_family *f, const old_item *measured, unsigned nm,
	const old_item *carried, unsigned nc)
{
	old_item *fresh = NULL;
	unsigned nf = 0, cap = 0;
	bool listed = f ? fresh_items(f->item, f->context, &fresh, &nf, &cap)
	            : g && g->item ? fresh_items(g->fresh_item ? g->fresh_item : g->item, g->item_context, &fresh, &nf, &cap) &&
	                             (!g->fresh_item || fresh_rings(g, &fresh, &nf, &cap))
	            : g && g->old && g->old->key ? fresh_cartridge(measured, nm, carried, nc, &fresh, &nf, &cap) : false;
	const char *which = listed ? NULL : "the old folders (unreadable)";
	for (unsigned i = 0; !which && i < nc; i++) {
		const old_item *now = find_old(fresh, nf, carried[i].src), *was = find_old(measured, nm, carried[i].src);
		/* A measured size of UINT64_MAX came from Setup's cached listing: a name only, never a truth about size. */
		if (!now || !was || now->size != carried[i].size || now->stamp != carried[i].stamp ||
		    (was->size != UINT64_MAX && was->size != carried[i].size)) {
			which = carried[i].src;
			leftover_log("move: carried %llu B time %llu; on the card now %lld B time %llu; measured %lld B\n",
				(unsigned long long)carried[i].size, (unsigned long long)carried[i].stamp,
				now ? (long long)now->size : -1LL, now ? (unsigned long long)now->stamp : 0ULL,
				!was ? -1LL : was->size == UINT64_MAX ? -2LL : (long long)was->size);
		}
	}
	for (unsigned i = 0; !which && i < nf; i++)
		if (!find_old(carried, nc, fresh[i].src)) which = fresh[i].src;
	for (unsigned i = 0; !which && i < nm; i++)
		if (!find_old(carried, nc, measured[i].src)) which = measured[i].src;
	if (which)
		leftover_log("move: %s changed, came or went since the move measured it: nothing published, tried again later\n",
			which);
	free(fresh);
	return !which;
}

/* ---- the player's cards: only on the thread that installed them (the menu thread, main.c) ---------------------- */

static const bbm_cards *cards BB_LATE_BSS;
#ifdef __arm__   /* the app and its resident module (built without __3DS__; threadGetCurrent is a folder import) */
static bool on_cards_thread(void) { return threadGetCurrent() == NULL; }   /* the app's main thread has no Thread */
#define note_cards_thread() ((void)0)
#else
#include <pthread.h>
static pthread_t cards_thread;
static bool on_cards_thread(void) { return pthread_equal(pthread_self(), cards_thread); }
#define note_cards_thread() (cards_thread = pthread_self())
#endif
void bbm_set_cards(const bbm_cards *c)
{
	cards = c;
	note_cards_thread();
}
/* Never on a worker (Setup's batch on the index worker, a resync worker, the Continue probe): no question, notice or
 * hold card can draw or read input there; the route holds the game and the player is asked when starting it. */
const bbm_cards *bbm_get_cards(void) { return on_cards_thread() ? cards : NULL; }

/* ---- batch-scoped directory listing cache (1 opendir per folder across plan + copy) -------------------------- */
typedef struct {
	char *name;
	uint64_t size;
	bool is_dir;
} cache_entry;

typedef struct {
	char path[512];
	bool exists, unreadable;
	uint32_t changes;                /* a game folder listing: the batch's epoch when listed (stale after an unknown change) */
	cache_entry *entries;
	unsigned count, cap;
} cache_dir;

enum { BATCH_CLEANUP_MAX = 8 };
typedef struct {
	unsigned depth;
	uint32_t epoch;                  /* raised by a change the cache cannot follow: its game folder listings are read again */
	cache_dir *dirs;
	unsigned ndirs, cap_dirs;
	void (*cleanups[BATCH_CLEANUP_MAX])(void);
	unsigned ncleanups;
} bbm_batch_state;

/* The cache belongs to the thread that opened it: only that thread reads, changes or frees it. Other threads read only
 * batch_owner (never the cache) and report their changes through foreign_changes. */
static bbm_batch_state *batch_cache BB_LATE_BSS;
static uintptr_t batch_owner BB_LATE_BSS;          /* the owner's id (bbm_thread_id), 0: no batch */
static uint32_t foreign_changes BB_LATE_BSS;      /* names other threads changed: game folder listings are read again */

uintptr_t bbm_thread_id(void)
{
#if defined(__3DS__) || (defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__))   /* the module: its imported call */
	return (uintptr_t)threadGetCurrent() + 1;        /* the main thread's is NULL */
#else
	return (uintptr_t)pthread_self() + 1;
#endif
}
static bbm_batch_state *mine(void)
{
	return __atomic_load_n(&batch_owner, __ATOMIC_ACQUIRE) == bbm_thread_id() ? batch_cache : NULL;
}

/* The Saves folder and its system folders (not the released "saves", nor hidden record folders): what transactions
 * change. Their cached listings follow the journal's reported names (bbg_set_name_hook). */
static bool games_dir(const char *dir)
{
	size_t root = strlen(BB_PROGRESS_ROOT);
	return !strncmp(dir, BB_PROGRESS_ROOT, root) && (!dir[root] ||
		(dir[root] == '/' && dir[root + 1] != '.' && !strchr(dir + root + 1, '/')));
}

static bool ascii_no_tilde(const char *name)
{
	if (!name || !*name) return false;
	for (const unsigned char *p = (const unsigned char *)name; *p; p++)
		if (*p < 0x20 || *p >= 0x7f || *p == '~') return false;
	return true;
}

static int cache_entry_cmp(const void *a, const void *b)
{
	const cache_entry *x = a, *y = b;
	return strcasecmp(x->name, y->name);
}

static bbp_scan_result cache_collect(const char *name, bbp_scan_type type, uint64_t size, void *ctx)
{
	cache_dir *d = ctx;
	if (!strcmp(name, ".") || !strcmp(name, "..")) return BBP_SCAN_COMPLETE;
	if (d->count == d->cap) {
		unsigned next = d->cap ? d->cap * 2 : 32;
		cache_entry *p = realloc(d->entries, (size_t)next * sizeof *p);
		if (!p) return BBP_SCAN_UNREADABLE;
		d->entries = p;
		d->cap = next;
	}
	size_t nlen = strlen(name) + 1;
	char *copy = malloc(nlen);
	if (!copy) return BBP_SCAN_UNREADABLE;
	memcpy(copy, name, nlen);
#if !defined(__3DS__) && !(defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__))
	size = UINT64_MAX;
#endif
	d->entries[d->count++] = (cache_entry){.name = copy, .size = size, .is_dir = (type == BBP_SCAN_DIRECTORY)};
	return BBP_SCAN_COMPLETE;
}

static cache_dir *cached_dir(const char *dir, bool refresh)
{
	bbm_batch_state *st = mine();
	if (!st || !dir || !*dir) return NULL;
	cache_dir *d = NULL;
	for (unsigned i = 0; !d && i < st->ndirs; i++)
		if (!strcmp(st->dirs[i].path, dir)) d = &st->dirs[i];
	uint32_t epoch = st->epoch + __atomic_load_n(&foreign_changes, __ATOMIC_ACQUIRE);
	if (d && !refresh && (!games_dir(dir) || d->changes == epoch)) return d;
	if (d) {
		for (unsigned j = 0; j < d->count; j++) free(d->entries[j].name);
		free(d->entries);
	} else {
		if (refresh) return NULL;  /* never listed, so the next lookup already reads the card */
		if (st->ndirs == st->cap_dirs) {
			unsigned next = st->cap_dirs ? st->cap_dirs * 2 : 16;
			cache_dir *p = realloc(st->dirs, (size_t)next * sizeof *p);
			if (!p) return NULL;
			st->dirs = p;
			st->cap_dirs = next;
		}
		d = &st->dirs[st->ndirs++];
	}
	memset(d, 0, sizeof *d);
	d->changes = epoch;
	if (snprintf(d->path, sizeof d->path, "%s", dir) >= (int)sizeof d->path) {
		d->unreadable = true;
		return d;
	}
	bbp_scan_result r = bbp_scan_directory(dir, cache_collect, d, 32, &d->exists);
	if (r == BBP_SCAN_UNREADABLE) {
		d->unreadable = true;
	} else if (d->count > 1) {
		qsort(d->entries, d->count, sizeof *d->entries, cache_entry_cmp);
	}
	return d;
}

static cache_dir *cache_get_dir(const char *dir) { return cached_dir(dir, false); }

/* A settings write rotates config.ini in the app root. Keep the game's cached directories. */
void bbm_refresh_config_dir(void) { (void)cached_dir(BBP_ROOT, true); }

static void cache_name_hook(const char *path, int what);
static bool cache_list_source(const char *dir, bool (*visit)(const char *, bool, void *), void *context, bbfs_rc *rc);

void bbm_batch_cache_begin(void)
{
	bbm_batch_state *st = mine();
	if (!st) {
		uintptr_t none = 0;                          /* another thread's batch: this one reads the card */
		if (!__atomic_compare_exchange_n(&batch_owner, &none, bbm_thread_id(), false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
			return;
		if (!(st = calloc(1, sizeof *st))) { __atomic_store_n(&batch_owner, 0, __ATOMIC_RELEASE); return; }
		batch_cache = st;
		bbg_set_name_hook(cache_name_hook, cache_list_source);   /* never taken away: safe for every thread */
	}
	st->depth++;
}

void bbm_batch_register_cleanup(void (*fn)(void))
{
	bbm_batch_state *st = mine();
	if (!st || !fn) return;
	for (unsigned i = 0; i < st->ncleanups; i++)
		if (st->cleanups[i] == fn) return;
	if (st->ncleanups < BATCH_CLEANUP_MAX)
		st->cleanups[st->ncleanups++] = fn;
}

static void free_cached_dirs(bbm_batch_state *st)
{
	for (unsigned i = 0; i < st->ndirs; i++) {
		for (unsigned j = 0; j < st->dirs[i].count; j++) free(st->dirs[i].entries[j].name);
		free(st->dirs[i].entries);
	}
	free(st->dirs);
}

void bbm_batch_cache_end(void)
{
	bbm_batch_state *st = mine();
	if (!st) return;
	if (st->depth > 1) { st->depth--; return; }
	batch_cache = NULL;
	__atomic_store_n(&batch_owner, 0, __ATOMIC_RELEASE);
	for (unsigned i = 0; i < st->ncleanups; i++) st->cleanups[i]();
	free_cached_dirs(st);
	free(st);
}

void bbm_batch_cache_forget(void)
{
	bbm_batch_state *st = mine();
	if (!st) return;
	free_cached_dirs(st);
	st->dirs = NULL;
	st->ndirs = st->cap_dirs = 0;
}

bool bbm_batch_cache_active(void)
{
	bbm_batch_state *st = mine();
	return st && st->depth > 0;
}

int bbm_cache_dir_exists(const char *dir)
{
	cache_dir *d = cache_get_dir(dir);
	if (!d || d->unreadable) return -1;
	return d->exists ? 1 : 0;
}

int bbm_cache_lookup(const char *dir, const char *name, bool *is_dir, uint64_t *size)
{
	if (!name || !*name) return -1;
	cache_dir *d = cache_get_dir(dir);
	if (!d || d->unreadable) return -1;
	if (!d->exists || d->count == 0) return ascii_no_tilde(name) ? 0 : -1;
	unsigned lo = 0, hi = d->count;
	while (lo < hi) {
		unsigned mid = lo + (hi - lo) / 2;
		int c = strcasecmp(d->entries[mid].name, name);
		if (c == 0) {
			if (is_dir) *is_dir = d->entries[mid].is_dir;
			if (size) *size = d->entries[mid].size;
			return 1;
		}
		if (c < 0) lo = mid + 1;
		else hi = mid;
	}
	return ascii_no_tilde(name) ? 0 : -1;
}

int bbm_cache_path_lookup(const char *path, bool *is_dir, uint64_t *size)
{
	if (!path || !mine()) return -1;
	const char *slash = strrchr(path, '/');
	if (!slash || slash == path || !slash[1]) return -1;
	char dir[512];
	size_t dlen = (size_t)(slash - path);
	if (dlen >= sizeof dir) return -1;
	memcpy(dir, path, dlen);
	dir[dlen] = 0;
	return bbm_cache_lookup(dir, slash + 1, is_dir, size);
}

void bbm_cache_note_added(const char *dir, const char *name, bool is_dir, uint64_t size)
{
	bbm_batch_state *st = mine();
	if (!st || !dir || !name || !*name) return;
	for (unsigned i = 0; i < st->ndirs; i++) {
		if (strcmp(st->dirs[i].path, dir)) continue;
		cache_dir *d = &st->dirs[i];
		d->exists = true;
		for (unsigned j = 0; j < d->count; j++) {
			if (!strcasecmp(d->entries[j].name, name)) {
				d->entries[j].is_dir = is_dir;
				d->entries[j].size = size;
				return;
			}
		}
		if (cache_collect(name, is_dir ? BBP_SCAN_DIRECTORY : BBP_SCAN_FILE, size, d) == BBP_SCAN_COMPLETE && d->count > 1)
			qsort(d->entries, d->count, sizeof *d->entries, cache_entry_cmp);
		return;
	}
}

/* A name the journal made or removed (bb_gen_io.c): applied to the cached listing of its folder. From another thread, or
 * a change it cannot follow, every game folder listing is read again on its next use. */
static void cache_name_hook(const char *path, int what)
{
	bbm_batch_state *st = mine();
	if (!st) { __atomic_add_fetch(&foreign_changes, 1, __ATOMIC_ACQ_REL); return; }
	if (!path || what == BBG_NAME_UNKNOWN) { st->epoch++; return; }
	const char *slash = strrchr(path, '/');
	char dir[512];
	if (!slash || !slash[1] || (size_t)(slash - path) >= sizeof dir) return;
	snprintf(dir, sizeof dir, "%.*s", (int)(slash - path), path);
	cache_dir *d = NULL;
	for (unsigned i = 0; !d && i < st->ndirs; i++)
		if (!strcmp(st->dirs[i].path, dir)) d = &st->dirs[i];
	if (what != BBG_NAME_REMOVED) {
		for (unsigned i = 0; i < st->ndirs; i++)          /* a folder made where the cache had none: it exists now */
			if (!strcmp(st->dirs[i].path, path) && !st->dirs[i].count) st->dirs[i].exists = true;
		if (d) bbm_cache_note_added(dir, slash + 1, what == BBG_NAME_ADDED_DIR, 0);
		return;
	}
	for (unsigned j = 0; d && j < d->count; j++) {
		if (strcasecmp(d->entries[j].name, slash + 1)) continue;
		free(d->entries[j].name);
		memmove(&d->entries[j], &d->entries[j + 1], (size_t)(d->count - j - 1) * sizeof *d->entries);
		d->count--;
		break;
	}
}

/* A folder made outside the journal (the Saves folder, a system folder, Backups): the cache follows it. */
void bbm_cache_note_made(const char *path) { cache_name_hook(path, BBG_NAME_ADDED_DIR); }

/* The journal's listing of a system folder during a batch: the cached one, current through the hook. A folder the
 * cache holds as absent, or cannot read, is read from the card. */
static bool cache_list_source(const char *dir, bool (*visit)(const char *, bool, void *), void *context, bbfs_rc *rc)
{
	if (!bbm_batch_cache_active() || !games_dir(dir)) return false;
	cache_dir *d = cache_get_dir(dir);
	if (!d || d->unreadable || !d->exists) return false;
	for (unsigned i = 0; i < d->count; i++)
		if (!visit(d->entries[i].name, d->entries[i].is_dir, context)) break;
	*rc = BBFS_OK;
	return true;
}

bool bbm_cache_visit(const char *dir, bool (*cb)(const char *name, bool is_dir, uint64_t size, void *ctx), void *ctx)
{
	cache_dir *d = cache_get_dir(dir);
	if (!d || d->unreadable) return false;
	if (!d->exists) return true;
	for (unsigned i = 0; i < d->count; i++)
		if (!cb(d->entries[i].name, d->entries[i].is_dir, d->entries[i].size, ctx)) break;
	return true;
}


/* ---- Slot 1 cheat switches derived from a RetroArch .cht file (initial move & whole-game swap) ------------- */

enum { CHT_MAX_BYTES = 2 * 1024 * 1024, CHT_INDEX_MAX = 1 << 14 };

static uint64_t cheat_code_hash(const char *s, size_t len)
{
	uint64_t h = 14695981039346656037ull;
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)s[i];
		if (c == ' ') continue;
		if (c >= 'a' && c <= 'z') c = (unsigned char)(c - 'a' + 'A');
		h = (h ^ c) * 1099511628211ull;
	}
	return h;
}

static bool cht_tail_ok(const char *p, const char *e)
{
	while (p < e && (*p == ' ' || *p == '\t' || *p == '\r')) p++;
	return p == e || *p == '#' || *p == ';';
}

static void cht_val(const char *p, const char *e, bool word, const char **vs, size_t *vl)
{
	while (p < e && (*p == ' ' || *p == '\t')) p++;
	const char *s = p, *q = e;
	bool quoted = p < e && *p == '"';
	if (quoted) {
		s = ++p;
		for (q = p; q < e && !(*q == '"' && cht_tail_ok(q + 1, e)); q++) {}
	}
	if (!quoted || q == e) {
		if (word) for (q = s; q < e && *q != ' ' && *q != '\t' && *q != '\r' && *q != '#' && *q != ';'; q++) {}
		else while (q > s && (q[-1] == ' ' || q[-1] == '\t' || q[-1] == '\r')) q--;
	}
	*vs = s;
	*vl = (size_t)(q - s);
}

typedef struct { uint64_t hash; bool has_code, on; } cht_slot_entry;

bool bbm_build_slot1_cheats_on(const char *cht_path, char **out_buf, size_t *out_len)
{
	*out_buf = NULL;
	*out_len = 0;
	struct stat st;
	if (stat(cht_path, &st)) return errno == ENOENT;
	if (!S_ISREG(st.st_mode) || st.st_size > CHT_MAX_BYTES) return true;
	FILE *f = fopen(cht_path, "rb");
	if (!f) return false;
	size_t len = (size_t)st.st_size;
	char *buf = malloc(len + 1);
	bool read_ok = buf && fread(buf, 1, len, f) == len && !ferror(f);
	if (fclose(f)) read_ok = false;
	if (!read_ok) { free(buf); return false; }
	buf[len] = 0;

	cht_slot_entry *entries = NULL;
	unsigned cap = 0, used = 0;
	unsigned *nums = NULL;
	size_t pos = len >= 3 && !memcmp(buf, "\xEF\xBB\xBF", 3) ? 3 : 0;
	bool ok = true;
	while (ok && pos < len) {
		const char *nl = memchr(buf + pos, '\n', len - pos);
		const char *ls = buf + pos, *le = nl ? nl : buf + len;
		pos = nl ? (size_t)(nl - buf) + 1 : len;
		while (ls < le && (*ls == ' ' || *ls == '\t')) ls++;
		if (le - ls < 8 || memcmp(ls, "cheat", 5)) continue;
		const char *p = ls + 5, *s = p;
		unsigned num = 0;
		while (p < le && *p >= '0' && *p <= '9' && p - s < 6) num = num * 10 + (unsigned)(*p++ - '0');
		if (p == s || p >= le || *p != '_' || num >= CHT_INDEX_MAX || (*s == '0' && p - s > 1)) continue;
		p++;
		bool is_code = (size_t)(le - p) > 4 && !memcmp(p, "code", 4);
		bool is_en = !is_code && (size_t)(le - p) > 6 && !memcmp(p, "enable", 6);
		if (!is_code && !is_en) continue;
		p += is_code ? 4 : 6;
		while (p < le && (*p == ' ' || *p == '\t')) p++;
		if (p >= le || *p != '=') continue;
		const char *vs; size_t vl;
		cht_val(p + 1, le, is_en, &vs, &vl);
		unsigned idx = used;
		for (unsigned i = 0; i < used; i++) if (nums[i] == num) { idx = i; break; }
		if (idx == used) {
			if (used == cap) {
				unsigned next = cap ? cap * 2 : 32;
				cht_slot_entry *ne = realloc(entries, (size_t)next * sizeof *ne);
				unsigned *nn = realloc(nums, (size_t)next * sizeof *nn);
				if (!ne || !nn) { free(ne ? ne : entries); free(nn ? nn : nums); entries = NULL; nums = NULL; ok = false; break; }
				entries = ne; nums = nn; cap = next;
			}
			entries[used] = (cht_slot_entry){0};
			nums[used++] = num;
		}
		if (is_code) {
			entries[idx].has_code = vl > 0 && !memchr(vs, '"', vl) && !memchr(vs, '\r', vl);
			if (entries[idx].has_code) entries[idx].hash = cheat_code_hash(vs, vl);
		} else {
			entries[idx].on = (vl == 4 && !memcmp(vs, "true", 4)) || (vl == 1 && vs[0] == '1');
		}
	}
	free(buf);
	free(nums);

	uint64_t *hashes = ok && used ? malloc((size_t)used * sizeof *hashes) : NULL;
	unsigned nhashes = 0;
	if (ok && used && !hashes) ok = false;
	for (unsigned i = 0; ok && i < used; i++) {
		if (!entries[i].on || !entries[i].has_code) continue;
		bool dup = false;
		for (unsigned j = 0; j < nhashes; j++) if (hashes[j] == entries[i].hash) { dup = true; break; }
		if (!dup) hashes[nhashes++] = entries[i].hash;
	}
	free(entries);

	bbm_buf out = {0};
	if (ok) ok = bbm_buf_printf(&out, "# BreadBox slot cheat switches\nformat=1\n");
	for (unsigned i = 0; ok && i < nhashes; i++)
		ok = bbm_buf_printf(&out, "on=%016llx\n", (unsigned long long)hashes[i]);
	free(hashes);
	if (!ok) { bbm_buf_free(&out); return false; }
	*out_buf = out.data; *out_len = out.len;
	return true;
}
#endif
#endif
