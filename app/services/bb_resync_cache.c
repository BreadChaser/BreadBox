/* Content-sampled resync fast-path cache (.bb-resync.id) for already-moved PlayStation games.
 * Every non-state file (memory cards, thumbnails, settings, cheats, ids) and every file <= 256 KiB is ALWAYS
 * content-hashed whole via bbm_fingerprint(). Only PlayStation save-state payloads > 256 KiB may skip the full
 * sequential hash when path, size, strict SD timestamp (archive_getmtime only, non-zero and <= cache write stamp),
 * AND a fresh unbuffered 16 x 4 KiB sampled content fingerprint all match this signed binary record. */
#if defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__) && !defined(__3DS__)
#define __3DS__ 1
#endif
#if defined(__arm__) && defined(__GNUC__)
#pragma GCC optimize("Oz")
#endif
#include "bb_resync_cache.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "app_log.h"
#include "safefile.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif
#include "sd_stamp.h"

#define CACHE_MAGIC_U32 0x33535242u   /* "BRS3" */

typedef struct {
	uint32_t crc;
	uint64_t fnv;
} hpair;

typedef struct {
	uint64_t rfnv;
	uint32_t magic, rcrc;
	uint16_t count, pad;
	uint32_t pad2;
} wire_hdr;

typedef struct {
	uint64_t size, stamp, sfnv;
	uint32_t scrc;
	uint16_t path_len;
	uint8_t is_state, pad;
} wire_rec;

typedef struct {
	uint64_t fnv;
	uint32_t crc, pad;
} wire_tail;

#if defined(BB_DEV_RESYNC_LOG) && BB_DEV_RESYNC_LOG
uint32_t bb_resync_ms_now(void)
{
#ifdef __arm__
	register uint32_t lo __asm__("r0"), hi __asm__("r1");
	/* Kernel11 svc 0x28 clobbers AAPCS scratch registers (r2/r3/r12/cc); omitting them lets -fipa-ra
	 * keep live pointers in r2/r3 across calls to this function. */
	__asm__ volatile("svc 0x28" : "=r"(lo), "=r"(hi) :: "r2", "r3", "r12", "cc", "memory");
	return ((lo >> 10) | (hi << 22)) / 262u;
#else
	return 0;
#endif
}

void bb_resync_log(const char *tag, uint32_t bytes, uint32_t t0, const char *detail)
{
	log_printf("launch: resync %s bytes=%u ms=%u %s\n", tag, (unsigned)bytes, (unsigned)(bb_resync_ms_now() - t0), detail);
}
#endif

static void hash_both(hpair *h, const void *buf, size_t n)
{
	h->crc = (uint32_t)crc32(h->crc, (const Bytef *)buf, (uInt)n);
	h->fnv = bbm_fnv1a64_step(h->fnv, (const unsigned char *)buf, n);
}

static void hash_str(hpair *h, const char *s) { hash_both(h, s, strlen(s) + 1); }

static void tail_hash(const void *buf, size_t n, wire_tail *out)
{
	hpair bc = {0u, 14695981039346656037ull};
	hash_both(&bc, buf, n);
	out->fnv = bc.fnv; out->crc = bc.crc; out->pad = 0;
}

static uint64_t strict_reg_stamp(const char *path, uint64_t want_size)
{
	struct stat st;
	if (stat(path, &st) || !S_ISREG(st.st_mode) || (want_size && (uint64_t)st.st_size != want_size)) return 0;
	return sd_stamp_strict(path, &st);
}

bool bb_resync_is_state_payload(const char *rel, uint64_t size)
{
	if (!rel || size <= BBM_FAST_MIN_SKIP_BYTES || size > (uint64_t)LONG_MAX) return false;
	size_t n = strlen(rel);
	if (n > 4 && !memcmp(rel + n - 4, ".bak", 4)) n -= 4;
	return n > 6 && !memcmp(rel + n - 6, ".state", 6);
}

uint64_t bb_resync_pre_stamp(bool enabled, const char *path, const char *rel, const struct stat *st)
{
	return (enabled && bb_resync_is_state_payload(rel, (uint64_t)st->st_size)) ? sd_stamp_strict(path, st) : 0;
}

/* Exact ((size - 4096) * idx) / 15 in 32-bit arithmetic (size <= LONG_MAX). */
static __attribute__((noinline)) uint32_t sample_offset(uint32_t size, unsigned idx)
{
	uint32_t span = size - BBM_SAMPLE_BYTES, q = span / 15u;
	return q * idx + ((span - q * 15u) * idx) / 15u;
}

void bb_resync_sample_step(bb_resync_sampler *s, uint32_t pos, const unsigned char *buf, size_t n)
{
	if (!n || s->size <= BBM_FAST_MIN_SKIP_BYTES) return;
	uint32_t end = pos + (uint32_t)n;
	hpair h = {s->crc, s->fnv};
	while (s->idx < BBM_SAMPLE_BLOCKS) {
		uint32_t s0 = sample_offset(s->size, s->idx), s1 = s0 + BBM_SAMPLE_BYTES;
		if (s0 >= end) break;
		if (s1 > pos) {
			uint32_t a = s0 > pos ? s0 : pos, b = s1 < end ? s1 : end;
			hash_both(&h, buf + (a - pos), b - a);
		}
		if (s1 <= end) s->idx++;
		else break;
	}
	s->crc = h.crc; s->fnv = h.fnv;
}

static __attribute__((noinline)) bool sample_fingerprint(const char *path, uint32_t size, hpair *out)
{
	BB_RESYNC_T0(t0);
	unsigned char *buf = malloc(BBM_SAMPLE_BYTES);
	FILE *f = buf ? bbm_open_read_unbuf(path) : NULL;
	if (!f) { free(buf); return false; }
	bool ok = !fseek(f, 0, SEEK_END) && (uint32_t)ftell(f) == size;
	hpair h = {0u, 14695981039346656037ull};
	for (unsigned i = 0; ok && i < BBM_SAMPLE_BLOCKS; i++) {
		if (bbm_cancelled() || fseek(f, (long)sample_offset(size, i), SEEK_SET) ||
		    fread(buf, 1, BBM_SAMPLE_BYTES, f) != BBM_SAMPLE_BYTES) {
			ok = false; break;
		}
		safe_worker_note(BBM_SAMPLE_BYTES);
		hash_both(&h, buf, BBM_SAMPLE_BYTES);
	}
	if (fclose(f)) ok = false;
	free(buf);
	if (ok) *out = h;
	BB_RESYNC_LOG("sample", ok ? BBM_SAMPLE_BLOCKS * BBM_SAMPLE_BYTES : 0u, t0, path);
	return ok;
}

static void make_hdr(const bbm_receipt_data *rd, unsigned count, wire_hdr *wh)
{
	hpair h = {0u, 14695981039346656037ull};
	unsigned char fm = rd->first_move ? 1 : 0;
	hash_str(&h, rd->owner_tag);
	hash_both(&h, &fm, 1);
	hash_both(&h, &rd->record_count, sizeof rd->record_count);
	for (unsigned i = 0; i < rd->record_count; i++) {
		const bbm_record *r = &rd->records[i];
		unsigned char k = r->kept_only ? 'K' : 'F';
		hash_both(&h, r, 28);
		hash_both(&h, &k, 1);
		hash_str(&h, r->old);
		hash_str(&h, r->rel);
	}
	wh->rfnv = h.fnv; wh->magic = CACHE_MAGIC_U32; wh->rcrc = h.crc;
	wh->count = (uint16_t)count; wh->pad = 0; wh->pad2 = 0;
}

static bool cache_prep(const char *folder, const bbm_receipt_data *rd, unsigned item_count, char out[SAFE_PATH_CAP])
{
	return folder && *folder && rd && rd->owner_tag[0] && item_count <= BBM_RESYNC_CACHE_MAX_ENTRIES &&
		snprintf(out, SAFE_PATH_CAP, "%s/" BBM_RESYNC_CACHE, folder) < SAFE_PATH_CAP;
}

bool bb_resync_cache_verify(const char *folder, const bbm_receipt_data *rd,
	const old_item *items, unsigned item_count, bb_resync_stats *out)
{
	char path[SAFE_PATH_CAP];
	uint64_t write_stamp = cache_prep(folder, rd, item_count, path) ? strict_reg_stamp(path, 0) : 0;
	if (!write_stamp) return false;
	size_t raw_len = 0;
	bool absent = false;
	unsigned char *raw = (unsigned char *)bbm_slurp_bounded(path, BBM_RESYNC_CACHE_MAX, &raw_len, &absent);
	if (!raw) return false;

	bool ok = raw_len >= sizeof(wire_hdr) + sizeof(wire_tail);
	const unsigned char *p = raw + sizeof(wire_hdr), *end = ok ? raw + raw_len - sizeof(wire_tail) : raw;
	if (ok) {
		wire_hdr exp_h;
		wire_tail exp_t;
		make_hdr(rd, item_count, &exp_h);
		tail_hash(raw, (size_t)(end - raw), &exp_t);
		ok = !memcmp(raw, &exp_h, sizeof exp_h) && !memcmp(end, &exp_t, sizeof exp_t);
	}
	bb_resync_stats st = {.files = item_count};
	for (unsigned i = 0; ok && i < item_count; i++) {
		const old_item *it = &items[i];
		size_t slen = strlen(it->src);
		wire_rec wr;
		if ((size_t)(end - p) < sizeof wr + slen || memcmp(p + sizeof wr, it->src, slen)) { ok = false; break; }
		memcpy(&wr, p, sizeof wr);
		p += sizeof wr + slen;
		bool is_state = bb_resync_is_state_payload(it->rel, it->size);
		if (wr.is_state != (uint8_t)is_state || wr.pad || wr.path_len != slen || wr.size != it->size) { ok = false; break; }
		const bbm_record *rec = NULL;
		for (unsigned k = 0; k < rd->record_count; k++)
			if (!strcmp(rd->records[k].old, it->src)) { rec = &rd->records[k]; break; }
		if (!rec || rec->size != it->size) { ok = false; break; }
		hpair got;
		if (!is_state) {
			BB_RESYNC_T0(ht0);
			if (!bbm_fingerprint(it->src, it->size, &got.crc, &got.fnv) ||
			    rec->crc != got.crc || rec->fnv != got.fnv || rec->stamp != it->stamp) { ok = false; break; }
			BB_RESYNC_LOG("hash", (uint32_t)it->size, ht0, it->rel);
			st.bytes += it->size;
		} else {
			if (!it->stamp || it->stamp > write_stamp || wr.stamp != it->stamp ||
			    !sample_fingerprint(it->src, (uint32_t)it->size, &got) ||
			    got.crc != wr.scrc || got.fnv != wr.sfnv) { ok = false; break; }
			st.skipped++;
			st.bytes += (uint64_t)BBM_SAMPLE_BLOCKS * BBM_SAMPLE_BYTES;
		}
	}
	ok = ok && p == end;
	free(raw);
	if (ok && out) *out = st;
	return ok;
}

bool bb_resync_cache_save(const char *folder, const bbm_receipt_data *rd, const old_item *items, unsigned item_count)
{
	bbm_receipt_data fresh = {0};
	if (!rd) {
		bool fb = false;
		if (!bbm_load_verified_receipt(folder, false, &fresh, NULL, &fb) || fb) { bbm_receipt_free(&fresh); return false; }
		rd = &fresh;
	}
	char path[SAFE_PATH_CAP];
	bool ok = cache_prep(folder, rd, item_count, path);
	bbm_buf b = {0};
	if (ok) {
		wire_hdr wh;
		make_hdr(rd, item_count, &wh);
		ok = bbm_buf_add(&b, &wh, sizeof wh);
	}
	for (unsigned i = 0; ok && i < item_count; i++) {
		const old_item *it = &items[i];
		size_t plen = strlen(it->src);
		if (!plen || plen >= SAFE_PATH_CAP) { ok = false; break; }
		wire_rec wr = {.size = it->size, .path_len = (uint16_t)plen};
		if (bb_resync_is_state_payload(it->rel, it->size)) {
			uint64_t post = (it->has_sample && it->pre_strict) ? strict_reg_stamp(it->src, it->size) : 0;
			if (!post || post != it->pre_strict) { ok = false; break; }
			wr.is_state = 1; wr.stamp = post; wr.scrc = it->scrc; wr.sfnv = it->sfnv;
		}
		ok = bbm_buf_add(&b, &wr, sizeof wr) && bbm_buf_add(&b, it->src, plen);
	}
	ok = ok && b.len + sizeof(wire_tail) <= BBM_RESYNC_CACHE_MAX;
	if (ok) {
		wire_tail wt;
		tail_hash(b.data, b.len, &wt);
		ok = bbm_buf_add(&b, &wt, sizeof wt);
	}
	if (ok) {
		FILE *f = safe_begin(path);
		ok = f && safe_finish(f, path, fwrite(b.data, 1, b.len, f) == b.len);
	}
	bbm_buf_free(&b);
	bbm_receipt_free(&fresh);
	return ok;
}

void bb_resync_note_sample(old_item *items, unsigned count, uint64_t pre, const bb_resync_sampler *s)
{
	if (!pre || !count) return;
	old_item *it = &items[count - 1];
	it->pre_strict = pre;
	it->scrc = s->crc;
	it->sfnv = s->fnv;
	it->has_sample = true;
}

bool bb_resync_collect_one(bool fast, bool cache_on, const char *from, const char *rel, const struct stat *info,
	uint64_t *stamp, uint32_t *crc, uint64_t *fnv, uint64_t *pre, bb_resync_sampler *sam)
{
	uint64_t sz = (uint64_t)info->st_size;
	*crc = 0; *fnv = 0; *pre = 0;
	if (fast) {
		*stamp = bb_resync_is_state_payload(rel, sz) ? bb_resync_pre_stamp(true, from, rel, info) : sd_stamp(from, info);
		return true;
	}
	BB_RESYNC_T0(ht0);
	*stamp = sd_stamp(from, info);
	*pre = bb_resync_pre_stamp(cache_on, from, rel, info);
	if (!bbm_fingerprint_sample(from, sz, crc, fnv, *pre ? sam : NULL)) return false;
	BB_RESYNC_LOG("hash", (uint32_t)sz, ht0, rel);
	return true;
}

bool bb_resync_run_fast(const char *folder, const bbm_receipt_data *rd, bool (*walk_fn)(void *), void *ctx,
	bool use_prescan, old_item **items, unsigned *count, unsigned *cap, const bool *deferred)
{
	(void)use_prescan;
	bb_resync_stats fs = {0};
	bool hit = false;
	BB_RESYNC_T0(lt0);
	bool fl = walk_fn(ctx) && !*deferred;
	BB_RESYNC_LOG("list", *count, lt0, use_prescan ? "prescan" : "walk");
	if (fl) {
		BB_RESYNC_T0(ct0);
		hit = bb_resync_cache_verify(folder, rd, *items, *count, &fs);
		BB_RESYNC_LOG("cache", (uint32_t)fs.bytes, ct0, hit ? "hit" : "miss");
	}
	if (hit) {
		log_printf("launch: resync files=%u bytes=%llu skipped=%u walked=1 fast=1\n",
			fs.files, (unsigned long long)fs.bytes, fs.skipped);
		return true;
	}
	free(*items);
	*items = NULL;
	*count = *cap = 0;
	return false;
}
#endif
