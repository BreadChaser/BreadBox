/* A fake card for the bbfs calls, built to the fault model and nothing more:
 * M1 - a cut before any call (every earlier call durable, in order);
 * M2 - at the cut, either or both of the last two completed directory operations may be lost, and a file not yet
 *      closed may come back as written, zeroed, short or stale (its last closed bytes).
 * The namespace (directory entries) and the data (inodes) are kept apart: base + a window of the last two directory
 * operations is the namespace a cut can produce. Survivors of a cut stay in the window, so a later cut can still lose
 * them until two newer directory operations push them out. */
#include "fakefs.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct { unsigned char *live, *dur; size_t llen, dlen; bool writing; } inode;
typedef struct { char *path; bool dir; int ino; } entry;
typedef struct { entry *e; unsigned n, cap; } ns_t;
enum { OP_MKDIR, OP_CREATE, OP_RENAME, OP_UNLINK, OP_RMDIR };
typedef struct { int type; char a[FK_PATH], b[FK_PATH]; int ino; } op_t;
struct bbfs_file { int ino; bool write, open; size_t pos; };

static inode *ino;
static unsigned nino, cino;
static ns_t live, base;
static op_t win[3];
static unsigned nwin;
static struct bbfs_file handles[64];
static unsigned long ord, cut_at, fail_at;
static bbfs_rc fail_rc;
static jmp_buf *cut_jmp;
static fk_call trace[FK_TRACE];
unsigned long fk_kind_count[FK_KINDS];
void (*fk_before)(int kind, const char *a, const char *b);

/* ---- namespaces ---------------------------------------------------------------------------------------------- */
static void ns_free(ns_t *n)
{
	for (unsigned i = 0; i < n->n; i++) free(n->e[i].path);
	free(n->e);
	memset(n, 0, sizeof *n);
}

static void ns_copy(ns_t *dst, const ns_t *src)
{
	ns_free(dst);
	dst->cap = dst->n = src->n;
	dst->e = calloc(src->n ? src->n : 1, sizeof *dst->e);
	for (unsigned i = 0; i < src->n; i++) {
		dst->e[i] = src->e[i];
		dst->e[i].path = strdup(src->e[i].path);
	}
}

static int ns_find(const ns_t *n, const char *p)
{
	for (unsigned i = 0; i < n->n; i++) if (!strcmp(n->e[i].path, p)) return (int)i;
	return -1;
}

static void ns_add(ns_t *n, const char *p, bool dir, int in)
{
	if (n->n == n->cap) {
		n->cap = n->cap ? n->cap * 2 : 64;
		n->e = realloc(n->e, n->cap * sizeof *n->e);
	}
	n->e[n->n++] = (entry){strdup(p), dir, in};
}

static void ns_del(ns_t *n, unsigned i)
{
	free(n->e[i].path);
	n->e[i] = n->e[--n->n];
}

static bool parent_ok(const ns_t *n, const char *p)
{
	const char *s = strrchr(p, '/');
	if (!s) return true;
	char par[FK_PATH];
	snprintf(par, sizeof par, "%.*s", (int)(s - p), p);
	int i = ns_find(n, par);
	return i >= 0 && n->e[i].dir;
}

static bool has_children(const ns_t *n, const char *p)
{
	size_t l = strlen(p);
	for (unsigned i = 0; i < n->n; i++)
		if (!strncmp(n->e[i].path, p, l) && n->e[i].path[l] == '/') return true;
	return false;
}

static bool apply(ns_t *n, const op_t *op)
{
	int i = ns_find(n, op->a);
	switch (op->type) {
	case OP_MKDIR:
	case OP_CREATE:
		if (i >= 0 || !parent_ok(n, op->a)) return false;
		ns_add(n, op->a, op->type == OP_MKDIR, op->ino);
		return true;
	case OP_UNLINK:
		if (i < 0 || n->e[i].dir) return false;
		ns_del(n, (unsigned)i);
		return true;
	case OP_RMDIR:
		if (i < 0 || !n->e[i].dir || has_children(n, op->a)) return false;
		ns_del(n, (unsigned)i);
		return true;
	case OP_RENAME: {
		size_t l = strlen(op->a);
		if (i < 0 || ns_find(n, op->b) >= 0 || !parent_ok(n, op->b)) return false;
		if (!strncmp(op->b, op->a, l) && op->b[l] == '/') return false;
		for (unsigned k = 0; k < n->n; k++) {
			char *p = n->e[k].path;
			if (strcmp(p, op->a) && (strncmp(p, op->a, l) || p[l] != '/')) continue;
			char np[FK_PATH * 2];
			snprintf(np, sizeof np, "%s%s", op->b, p + l);
			free(p);
			n->e[k].path = strdup(np);
		}
		return true;
	}
	}
	return false;
}

static void record(int type, const char *a, const char *b, int in)
{
	op_t op = {.type = type, .ino = in};
	snprintf(op.a, sizeof op.a, "%s", a);
	if (b) snprintf(op.b, sizeof op.b, "%s", b);
	apply(&live, &op);
	win[nwin++] = op;
	if (nwin == 3) {
		apply(&base, &win[0]);
		win[0] = win[1];
		win[1] = win[2];
		nwin = 2;
	}
}

static int new_inode(void)
{
	if (nino == cino) {
		cino = cino ? cino * 2 : 64;
		ino = realloc(ino, cino * sizeof *ino);
	}
	ino[nino] = (inode){0};
	return (int)nino++;
}

bool fk_guard_list_mutations;
static _Thread_local unsigned listing;

static void require_closed_listing(void)
{
	if (fk_guard_list_mutations && listing) abort();
}

/* ---- control ------------------------------------------------------------------------------------------------- */
void fk_reset(void)
{
	listing = 0;
	for (unsigned i = 0; i < nino; i++) { free(ino[i].live); free(ino[i].dur); }
	nino = 0;
	ns_free(&live);
	ns_free(&base);
	nwin = 0;
	memset(handles, 0, sizeof handles);
	ord = cut_at = fail_at = 0;
	cut_jmp = NULL;
}

void fk_arm(unsigned long cut, jmp_buf *jb) { cut_at = cut; cut_jmp = jb; ord = 0; }
void fk_fail(unsigned long at, bbfs_rc rc) { fail_at = at; fail_rc = rc; }
void fk_disarm(void) { cut_at = 0; cut_jmp = NULL; }
unsigned long fk_calls(void) { return ord; }
unsigned fk_window(void) { return nwin; }
uint64_t fk_window_sig(void)
{
	uint64_t h = 14695981039346656037ull;
	for (unsigned i = 0; i < nwin; i++) {
		h = (h ^ (uint64_t)win[i].type) * 1099511628211ull;
		for (const char *p = win[i].a; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
		for (const char *p = win[i].b; *p; p++) h = (h ^ (unsigned char)*p) * 1099511628211ull;
	}
	return h;
}
const fk_call *fk_trace(unsigned long k) { return k && k <= FK_TRACE ? &trace[k - 1] : NULL; }

unsigned fk_open_writers(void)
{
	unsigned n = 0;
	for (unsigned i = 0; i < nino; i++) n += ino[i].writing;
	return n;
}

void fk_crash(unsigned drop, int tear)
{
	listing = 0;
	ns_t image = {0};
	ns_copy(&image, &base);
	op_t keep[2];
	unsigned nk = 0;
	for (unsigned i = 0; i < nwin; i++)
		if (!(drop & (1u << i)) && apply(&image, &win[i])) keep[nk++] = win[i];
	memcpy(win, keep, sizeof keep);
	nwin = nk;
	for (unsigned i = 0; i < nino; i++) {
		inode *n = &ino[i];
		if (n->writing) {
			free(n->dur);
			n->dur = NULL;
			n->dlen = 0;
			if (tear == FK_TEAR_ASIS || tear == FK_TEAR_ZERO || tear == FK_TEAR_SHORT) {
				n->dlen = tear == FK_TEAR_SHORT ? n->llen / 2 : n->llen;
				n->dur = calloc(1, n->dlen + 1);
				if (tear != FK_TEAR_ZERO && n->dlen) memcpy(n->dur, n->live, n->dlen);
			}
			n->writing = false;
		}
		free(n->live);
		n->live = malloc(n->dlen + 1);
		if (n->dlen) memcpy(n->live, n->dur, n->dlen);
		n->llen = n->dlen;
	}
	ns_copy(&live, &image);
	ns_free(&image);
	memset(handles, 0, sizeof handles);
	cut_at = 0;
	cut_jmp = NULL;
}

/* Everything so far becomes old and durable (setup of a scenario's starting card). */
void fk_settle(void)
{
	ns_copy(&base, &live);
	nwin = 0;
}

/* ---- raw access (not counted, never cut) ------------------------------------------------------------------- */
void fk_mkdir_p(const char *path)
{
	char p[FK_PATH];
	snprintf(p, sizeof p, "%s", path);
	for (char *s = p;; s++) {
		if (*s != '/' && *s) continue;
		char c = *s;
		*s = 0;
		if (ns_find(&live, p) < 0) ns_add(&live, p, true, -1);
		*s = c;
		if (!c) break;
	}
}

void fk_put(const char *path, const void *data, size_t len)
{
	const char *s = strrchr(path, '/');
	if (s) {
		char par[FK_PATH];
		snprintf(par, sizeof par, "%.*s", (int)(s - path), path);
		fk_mkdir_p(par);
	}
	int i = ns_find(&live, path);
	int in = i >= 0 ? live.e[i].ino : new_inode();
	if (i < 0) ns_add(&live, path, false, in);
	inode *n = &ino[in];
	free(n->live);
	free(n->dur);
	n->live = malloc(len + 1);
	n->dur = malloc(len + 1);
	if (len) {
		memcpy(n->live, data, len);
		memcpy(n->dur, data, len);
	}
	n->llen = n->dlen = len;
	n->writing = false;
}

void fk_remove_tree(const char *path)
{
	size_t l = strlen(path);
	for (unsigned i = 0; i < live.n;) {
		const char *p = live.e[i].path;
		if (!strcmp(p, path) || (!strncmp(p, path, l) && p[l] == '/')) ns_del(&live, i);
		else i++;
	}
}

unsigned fk_stall_ms;   /* the next rename sleeps this long first (a stalled SD call), then runs */

void fk_remove(const char *path)
{
	int i = ns_find(&live, path);
	if (i >= 0) ns_del(&live, (unsigned)i);
}

bool fk_get(const char *path, const unsigned char **data, size_t *len)
{
	int i = ns_find(&live, path);
	if (i < 0 || live.e[i].dir) return false;
	*data = ino[live.e[i].ino].live;
	*len = ino[live.e[i].ino].llen;
	return true;
}

bool fk_exists(const char *path) { return ns_find(&live, path) >= 0; }

static int entry_cmp(const void *a, const void *b)
{
	return strcmp(((const entry *)a)->path, ((const entry *)b)->path);
}

void fk_walk(fk_each each, void *context)
{
	ns_t sorted = {0};
	ns_copy(&sorted, &live);
	qsort(sorted.e, sorted.n, sizeof *sorted.e, entry_cmp);
	for (unsigned i = 0; i < sorted.n; i++) {
		const entry *e = &sorted.e[i];
		each(e->path, e->dir, e->dir ? NULL : ino[e->ino].live, e->dir ? 0 : ino[e->ino].llen, context);
	}
	ns_free(&sorted);
}

/* ---- the bbfs calls ------------------------------------------------------------------------------------------ */
static bool tick(int kind, const char *a, const char *b, bbfs_rc *injected)
{
	ord++;
	if (ord <= FK_TRACE) {
		trace[ord - 1].kind = kind;
		snprintf(trace[ord - 1].a, sizeof trace[0].a, "%s", a ? a : "");
		snprintf(trace[ord - 1].b, sizeof trace[0].b, "%s", b ? b : "");
	}
	fk_kind_count[kind]++;
	if (fk_before) fk_before(kind, a, b);
	if (cut_at && ord == cut_at) longjmp(*cut_jmp, 1);
	if (fail_at && ord == fail_at) { *injected = fail_rc; return true; }
	return false;
}

static struct bbfs_file *handle(int in, bool write)
{
	for (unsigned i = 0; i < 64; i++)
		if (!handles[i].open) { handles[i] = (struct bbfs_file){in, write, true, 0}; return &handles[i]; }
	abort();
}

bbfs_rc bbfs_stat(const char *path, bool *is_dir, uint64_t *size)
{
	bbfs_rc inj;
	if (tick(FK_STAT, path, NULL, &inj)) return inj;
	int i = ns_find(&live, path);
	if (i < 0) return BBFS_ABSENT;
	if (is_dir) *is_dir = live.e[i].dir;
	if (size) *size = live.e[i].dir ? 0 : ino[live.e[i].ino].llen;
	return BBFS_OK;
}

bbfs_rc bbfs_mkdir(const char *path)
{
	require_closed_listing();
	bbfs_rc inj;
	if (tick(FK_MKDIR, path, NULL, &inj)) return inj;
	if (ns_find(&live, path) >= 0) return BBFS_EXISTS;
	if (!parent_ok(&live, path)) return BBFS_ABSENT;
	record(OP_MKDIR, path, NULL, -1);
	return BBFS_OK;
}

bbfs_rc bbfs_create(const char *path, bbfs_file **out)
{
	bbfs_rc inj;
	if (tick(FK_CREATE, path, NULL, &inj)) return inj;
	if (ns_find(&live, path) >= 0) return BBFS_EXISTS;
	if (!parent_ok(&live, path)) return BBFS_ABSENT;
	int in = new_inode();
	ino[in].writing = true;
	record(OP_CREATE, path, NULL, in);
	*out = handle(in, true);
	return BBFS_OK;
}

bbfs_rc bbfs_open_read(const char *path, bbfs_file **out)
{
	bbfs_rc inj;
	if (tick(FK_OPEN, path, NULL, &inj)) return inj;
	int i = ns_find(&live, path);
	if (i < 0) return BBFS_ABSENT;
	if (live.e[i].dir) return BBFS_ERR;
	*out = handle(live.e[i].ino, false);
	return BBFS_OK;
}

bbfs_rc bbfs_write(bbfs_file *f, const void *data, size_t len)
{
	bbfs_rc inj;
	if (tick(FK_WRITE, NULL, NULL, &inj)) return inj;
	inode *n = &ino[f->ino];
	n->live = realloc(n->live, n->llen + len + 1);
	if (len) memcpy(n->live + n->llen, data, len);
	n->llen += len;
	return BBFS_OK;
}

bbfs_rc bbfs_read(bbfs_file *f, void *data, size_t cap, size_t *got)
{
	bbfs_rc inj;
	if (tick(FK_READ, NULL, NULL, &inj)) return inj;
	inode *n = &ino[f->ino];
	size_t left = f->pos < n->llen ? n->llen - f->pos : 0;
	*got = left < cap ? left : cap;
	if (*got) memcpy(data, n->live + f->pos, *got);
	f->pos += *got;
	return BBFS_OK;
}

bbfs_rc bbfs_sync(bbfs_file *f)
{
	(void)f;
	bbfs_rc inj;
	if (tick(FK_SYNC, NULL, NULL, &inj)) return inj;
	return BBFS_OK;
}

bbfs_rc bbfs_close(bbfs_file *f)
{
	bbfs_rc inj;
	bool injected = tick(FK_CLOSE, NULL, NULL, &inj);
	if (f->write && !injected) {
		inode *n = &ino[f->ino];
		free(n->dur);
		n->dur = malloc(n->llen + 1);
		if (n->llen) memcpy(n->dur, n->live, n->llen);
		n->dlen = n->llen;
		n->writing = false;
	}
	f->open = false;
	return injected ? inj : BBFS_OK;
}

bbfs_rc bbfs_rename(const char *from, const char *to)
{
	require_closed_listing();
	if (fk_stall_ms) {
		struct timespec nap = {.tv_sec = fk_stall_ms / 1000, .tv_nsec = (long)(fk_stall_ms % 1000) * 1000000L};
		fk_stall_ms = 0;
		nanosleep(&nap, NULL);
	}
	bbfs_rc inj;
	if (tick(FK_RENAME, from, to, &inj)) return inj;
	int i = ns_find(&live, from);
	if (i < 0) return BBFS_ABSENT;
	if (ns_find(&live, to) >= 0) return BBFS_EXISTS;
	if (!parent_ok(&live, to)) return BBFS_ABSENT;
	size_t l = strlen(from);
	if (!strncmp(to, from, l) && to[l] == '/') return BBFS_ERR;
	record(OP_RENAME, from, to, -1);
	return BBFS_OK;
}

bbfs_rc bbfs_unlink(const char *path)
{
	require_closed_listing();
	bbfs_rc inj;
	if (tick(FK_UNLINK, path, NULL, &inj)) return inj;
	int i = ns_find(&live, path);
	if (i < 0) return BBFS_ABSENT;
	if (live.e[i].dir) return BBFS_ERR;
	record(OP_UNLINK, path, NULL, -1);
	return BBFS_OK;
}

bbfs_rc bbfs_rmdir(const char *path)
{
	require_closed_listing();
	bbfs_rc inj;
	if (tick(FK_RMDIR, path, NULL, &inj)) return inj;
	int i = ns_find(&live, path);
	if (i < 0) return BBFS_ABSENT;
	if (!live.e[i].dir || has_children(&live, path)) return BBFS_ERR;
	record(OP_RMDIR, path, NULL, -1);
	return BBFS_OK;
}

bbfs_rc bbfs_list(const char *dir, bbfs_visit visit, void *context)
{
	bbfs_rc inj;
	if (tick(FK_LIST, dir, NULL, &inj)) return inj;
	int d = ns_find(&live, dir);
	if (d < 0) return BBFS_ABSENT;
	if (!live.e[d].dir) return BBFS_ERR;
	size_t l = strlen(dir);
	char (*names)[FK_PATH] = malloc((live.n + 1) * sizeof *names);
	bool *dirs = malloc(live.n + 1);
	unsigned n = 0;
	for (unsigned i = 0; i < live.n; i++) {
		const char *p = live.e[i].path;
		if (strncmp(p, dir, l) || p[l] != '/' || strchr(p + l + 1, '/')) continue;
		snprintf(names[n], FK_PATH, "%s", p + l + 1);
		dirs[n++] = live.e[i].dir;
	}
	listing++;
	for (unsigned i = 0; i < n; i++)
		if (!visit(names[i], dirs[i], context)) break;
	listing--;
	free(names);
	free(dirs);
	return BBFS_OK;
}

uint64_t bbfs_free_bytes(const char *path)
{
	(void)path;
	return fk_free;
}
uint64_t fk_free = UINT64_MAX / 2;
