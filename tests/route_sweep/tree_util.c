#define _GNU_SOURCE
#include "tree_util.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

static const char PAY_MAGIC[8] = {'B', 'B', 'R', 'S', 'W', 'P', '1', 0};

void sweep_payload_fill(unsigned char *buf, size_t len, char game_tag, uint8_t ver)
{
	if (len < 16) return;
	memcpy(buf, PAY_MAGIC, 8);
	buf[8] = (unsigned char)game_tag;
	buf[9] = ver;
	buf[10] = (unsigned char)(len & 0xffu);
	buf[11] = (unsigned char)((len >> 8) & 0xffu);
	for (size_t i = 16; i < len; i++)
		buf[i] = (unsigned char)((unsigned)game_tag * 37u + (unsigned)ver * 53u + (unsigned)i * 13u + (unsigned)(i >> 7));
	uint32_t c = (uint32_t)crc32(0, buf + 16, (uInt)(len - 16));
	memcpy(buf + 12, &c, 4);
}

sweep_pay_kind sweep_payload_check(const unsigned char *buf, size_t len, char *game_out, uint8_t *ver_out)
{
	if (!buf || len < 10 || memcmp(buf, PAY_MAGIC, 8) != 0) return PAY_NONE;
	char g = (char)buf[8];
	if (g < 'A' || g > 'Z') return PAY_NONE;
	uint8_t v = buf[9];
	if (game_out) *game_out = g;
	if (ver_out) *ver_out = v;
	if (len < 16) return PAY_PARTIAL;
	size_t expect_len = (size_t)buf[10] | ((size_t)buf[11] << 8);
	if (expect_len != len || len > 65536) return PAY_PARTIAL;
	uint32_t stored_crc = 0;
	memcpy(&stored_crc, buf + 12, 4);
	uint32_t actual_crc = (uint32_t)crc32(0, buf + 16, (uInt)(len - 16));
	if (stored_crc != actual_crc) return PAY_PARTIAL;
	unsigned char expected[SWEEP_PAY_BYTES];
	if (len == sizeof expected) {
		sweep_payload_fill(expected, sizeof expected, g, v);
		if (memcmp(buf, expected, sizeof expected) != 0) return PAY_PARTIAL;
	}
	return PAY_EXACT;
}

bool tree_mkdir_p(const char *path)
{
	char tmp[1024];
	if (snprintf(tmp, sizeof tmp, "%s", path) >= (int)sizeof tmp) return false;
	for (char *p = tmp + 1; *p; p++) {
		if (*p != '/') continue;
		*p = 0;
		if (mkdir(tmp, 0700) != 0 && errno != EEXIST) return false;
		*p = '/';
	}
	return mkdir(tmp, 0700) == 0 || errno == EEXIST;
}

bool tree_write_file(const char *path, const void *data, size_t len, bool bump_mtime)
{
	char dir[1024];
	const char *sl = strrchr(path, '/');
	if (sl) {
		if ((size_t)(sl - path) >= sizeof dir) return false;
		memcpy(dir, path, (size_t)(sl - path));
		dir[sl - path] = 0;
		if (!tree_mkdir_p(dir)) return false;
	}
	struct stat before;
	bool had = lstat(path, &before) == 0;
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	bool ok = (!len || fwrite(data, 1, len, f) == len) && fclose(f) == 0;
	if (ok && bump_mtime) {
		static long bump;
		struct timespec ts[2];
		ts[0].tv_sec = 0;
		ts[0].tv_nsec = UTIME_OMIT;
		ts[1].tv_sec = had ? before.st_mtime + 2 : 1764800100 + (++bump * 2);
		ts[1].tv_nsec = (had ? before.st_mtim.tv_nsec : 0) ^ 1;
		(void)utimensat(AT_FDCWD, path, ts, 0);
	}
	return ok;
}

bool tree_read_file(const char *path, unsigned char **out, size_t *len_out)
{
	*out = NULL;
	*len_out = 0;
	struct stat st;
	if (lstat(path, &st) != 0 || !S_ISREG(st.st_mode)) return false;
	size_t n = (size_t)st.st_size;
	unsigned char *buf = malloc(n ? n : 1);
	if (!buf) return false;
	FILE *f = fopen(path, "rb");
	if (!f) { free(buf); return false; }
	size_t got = n ? fread(buf, 1, n, f) : 0;
	fclose(f);
	if (got != n) { free(buf); return false; }
	*out = buf;
	*len_out = n;
	return true;
}

static bool copy_one_file(const char *src, const char *dst, const struct stat *st)
{
	int in = open(src, O_RDONLY);
	if (in < 0) return false;
	int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (out < 0) { close(in); return false; }
	unsigned char buf[16384];
	bool ok = true;
	for (;;) {
		ssize_t r = read(in, buf, sizeof buf);
		if (r == 0) break;
		if (r < 0) { ok = false; break; }
		ssize_t off = 0;
		while (off < r) {
			ssize_t w = write(out, buf + off, (size_t)(r - off));
			if (w <= 0) { ok = false; break; }
			off += w;
		}
		if (!ok) break;
	}
	if (close(out) != 0) ok = false;
	close(in);
	if (ok) {
		struct timespec ts[2] = {st->st_atim, st->st_mtim};
		(void)utimensat(AT_FDCWD, dst, ts, 0);
	}
	return ok;
}

bool tree_copy(const char *src_dir, const char *dst_dir)
{
	if (!tree_mkdir_p(dst_dir)) return false;
	DIR *d = opendir(src_dir);
	if (!d) return false;
	bool ok = true;
	for (struct dirent *e; ok && (e = readdir(d));) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		char s[1024], t[1024];
		if (snprintf(s, sizeof s, "%s/%s", src_dir, e->d_name) >= (int)sizeof s ||
		    snprintf(t, sizeof t, "%s/%s", dst_dir, e->d_name) >= (int)sizeof t) {
			ok = false;
			break;
		}
		struct stat st;
		if (lstat(s, &st) != 0) { ok = false; break; }
		if (S_ISDIR(st.st_mode)) ok = tree_copy(s, t);
		else if (S_ISREG(st.st_mode)) ok = copy_one_file(s, t, &st);
	}
	closedir(d);
	return ok;
}

static int rm_cb(const char *path, const struct stat *st, int flag, struct FTW *ftw)
{
	(void)st; (void)ftw;
	return (flag == FTW_DP || flag == FTW_D) ? rmdir(path) : unlink(path);
}

bool tree_rm_under(const char *work_root, const char *dir)
{
	size_t n = strlen(work_root);
	if (!n || strncmp(dir, work_root, n) != 0 || dir[n] != '/' || strstr(dir, "/..")) return false;
	struct stat st;
	if (lstat(dir, &st) != 0 && errno == ENOENT) return true;
	return nftw(dir, rm_cb, 32, FTW_DEPTH | FTW_PHYS) == 0;
}

static uint64_t fnv64_bytes(const unsigned char *p, size_t n)
{
	uint64_t h = 14695981039346656037ull;
	for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
	return h;
}

static bool snap_push(tree_snap *s, const tree_entry *e)
{
	if (s->count == s->cap) {
		unsigned next = s->cap ? s->cap * 2 : 64;
		tree_entry *p = realloc(s->items, (size_t)next * sizeof *p);
		if (!p) return false;
		s->items = p;
		s->cap = next;
	}
	s->items[s->count++] = *e;
	return true;
}

static bool snap_walk(const char *root, const char *rel, tree_snap *out)
{
	char full[1024];
	if (*rel) snprintf(full, sizeof full, "%s/%s", root, rel);
	else snprintf(full, sizeof full, "%s", root);
	DIR *d = opendir(full);
	if (!d) return errno == ENOENT;
	bool ok = true;
	for (struct dirent *e; ok && (e = readdir(d));) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		tree_entry item;
		memset(&item, 0, sizeof item);
		if (*rel) {
			if (snprintf(item.rel, sizeof item.rel, "%s/%s", rel, e->d_name) >= (int)sizeof item.rel) {
				ok = false; break;
			}
		} else {
			if (snprintf(item.rel, sizeof item.rel, "%s", e->d_name) >= (int)sizeof item.rel) {
				ok = false; break;
			}
		}
		char child[1024];
		if (snprintf(child, sizeof child, "%s/%s", root, item.rel) >= (int)sizeof child) {
			ok = false; break;
		}
		struct stat st;
		if (lstat(child, &st) != 0) { ok = false; break; }
		if (S_ISDIR(st.st_mode)) {
			item.is_dir = true;
			ok = snap_push(out, &item) && snap_walk(root, item.rel, out);
		} else if (S_ISREG(st.st_mode)) {
			unsigned char *data = NULL;
			size_t len = 0;
			if (!tree_read_file(child, &data, &len)) { ok = false; break; }
			item.size = len;
			item.crc = (uint32_t)crc32(0, data, (uInt)len);
			item.fnv = fnv64_bytes(data, len);
			item.pay_kind = sweep_payload_check(data, len, &item.pay_game, &item.pay_ver);
			free(data);
			ok = snap_push(out, &item);
		}
	}
	closedir(d);
	return ok;
}

static int entry_cmp(const void *a, const void *b)
{
	const tree_entry *x = a, *y = b;
	return strcmp(x->rel, y->rel);
}

bool tree_snap_take(const char *root_dir, tree_snap *out)
{
	memset(out, 0, sizeof *out);
	if (!snap_walk(root_dir, "", out)) {
		tree_snap_free(out);
		return false;
	}
	if (out->count > 1) qsort(out->items, out->count, sizeof out->items[0], entry_cmp);
	return true;
}

void tree_snap_free(tree_snap *s)
{
	free(s->items);
	memset(s, 0, sizeof *s);
}

bool tree_snap_equal(const tree_snap *a, const tree_snap *b)
{
	if (a->count != b->count) return false;
	for (unsigned i = 0; i < a->count; i++) {
		const tree_entry *x = &a->items[i], *y = &b->items[i];
		if (x->is_dir != y->is_dir || strcmp(x->rel, y->rel) != 0) return false;
		if (!x->is_dir && (x->size != y->size || x->crc != y->crc || x->fnv != y->fnv)) return false;
	}
	return true;
}

static void print_entry(FILE *out, char prefix, const tree_entry *e)
{
	if (e->is_dir) {
		fprintf(out, "  %c %s/\n", prefix, e->rel);
	} else if (e->pay_kind == PAY_EXACT) {
		fprintf(out, "  %c %s (%llu B, pay=%c:v%u, crc=%08x)\n", prefix, e->rel,
			(unsigned long long)e->size, e->pay_game, e->pay_ver, e->crc);
	} else if (e->pay_kind == PAY_PARTIAL) {
		fprintf(out, "  %c %s (%llu B, partial=%c:v%u, crc=%08x)\n", prefix, e->rel,
			(unsigned long long)e->size, e->pay_game, e->pay_ver, e->crc);
	} else {
		fprintf(out, "  %c %s (%llu B, crc=%08x)\n", prefix, e->rel, (unsigned long long)e->size, e->crc);
	}
}

void tree_snap_diff(const tree_snap *before, const tree_snap *after, FILE *out)
{
	unsigned i = 0, j = 0;
	unsigned shown = 0;
	while ((i < before->count || j < after->count) && shown < 80) {
		if (i < before->count && j < after->count) {
			int c = strcmp(before->items[i].rel, after->items[j].rel);
			if (c == 0) {
				const tree_entry *x = &before->items[i], *y = &after->items[j];
				if (x->is_dir != y->is_dir || (!x->is_dir && (x->size != y->size || x->crc != y->crc || x->fnv != y->fnv))) {
					print_entry(out, '-', x);
					print_entry(out, '+', y);
					shown += 2;
				}
				i++; j++;
			} else if (c < 0) {
				print_entry(out, '-', &before->items[i++]);
				shown++;
			} else {
				print_entry(out, '+', &after->items[j++]);
				shown++;
			}
		} else if (i < before->count) {
			print_entry(out, '-', &before->items[i++]);
			shown++;
		} else {
			print_entry(out, '+', &after->items[j++]);
			shown++;
		}
	}
	if (shown == 0) fprintf(out, "  (no tree diff)\n");
}
