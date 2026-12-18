#define _GNU_SOURCE
#include "fs_cut.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern int __real_open(const char *path, int flags, ...);
extern FILE *__real_fopen(const char *path, const char *mode);
extern int __real_mkdir(const char *path, mode_t mode);
extern int __real_rename(const char *oldpath, const char *newpath);
extern int __real_renameat2(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned flags);
extern int __real_unlink(const char *path);
extern int __real_rmdir(const char *path);
extern int __real_remove(const char *path);
extern int __real_link(const char *oldpath, const char *newpath);
extern ssize_t __real_write(int fd, const void *buf, size_t count);
extern size_t __real_fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream);
extern ssize_t __real_read(int fd, void *buf, size_t count);
extern size_t __real_fread(void *ptr, size_t size, size_t nmemb, FILE *stream);
extern int __real_ferror(FILE *stream);
extern int __real_fsync(int fd);
extern int __real_close(int fd);
extern int __real_fclose(FILE *stream);
extern int __real_stat(const char *path, struct stat *st);
extern int __real_lstat(const char *path, struct stat *st);
extern DIR *__real_opendir(const char *path);
extern struct dirent *__real_readdir(DIR *d);
extern int __real_closedir(DIR *d);

enum { TRACK_MAX_FDS = 32, TRACK_MAX_DIRS = 16 };

typedef struct {
	bool used;
	bool is_write;
	bool io_err;
	int fd;
	char path[FS_PATH_CAP];
	bool existed_before;
	bool has_old;
	size_t old_len;
	unsigned char old_bytes[FS_PREIMG_CAP];
} tracked_fd;

typedef struct {
	bool used;
	DIR *dir;
	char path[FS_PATH_CAP];
} tracked_dir;

static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
static fs_cut_shared *g_shared;
static fs_fault_mode g_mode = FS_FAULT_CUT;
static unsigned long g_ord;
static unsigned long g_cut_at;
static bool g_armed;
static bool g_paused;
static bool g_persist_active;
static bool g_owner_err_seen;
static bool g_commit_c_done;
static fs_dir_op g_win[2];
static unsigned g_nwin;
static tracked_fd g_fds[TRACK_MAX_FDS];
static tracked_dir g_dirs[TRACK_MAX_DIRS];
static fs_call_meta *g_log;
static unsigned g_log_cap;
static unsigned *g_log_len;

int fs_raw_open(const char *path, int flags, unsigned mode)
{
	return (flags & O_CREAT) ? __real_open(path, flags, (mode_t)mode) : __real_open(path, flags);
}

ssize_t fs_raw_write(int fd, const void *buf, size_t n) { return __real_write(fd, buf, n); }
int fs_raw_close(int fd) { return __real_close(fd); }

static bool is_card_path(const char *p)
{
	if (!p || !*p) return false;
	if (!strncmp(p, "sdmc:", 5) || !strncmp(p, "./sdmc:", 7)) return true;
	return strstr(p, "/sdmc:/") != NULL;
}

static const char *norm_card_rel(const char *p)
{
	if (!strncmp(p, "./", 2)) p += 2;
	const char *s = strstr(p, "/sdmc:/");
	return s ? s + 1 : p;
}

static bool ends_with(const char *s, const char *suf)
{
	size_t ls = strlen(s), lf = strlen(suf);
	return ls >= lf && strcmp(s + ls - lf, suf) == 0;
}

/* Ownership/tx records whose read error must fail closed (never publish/rename/claim/launch blank).
 * Excludes performance caches (/Cache/), fence tokens (.bb-fence), and payload/seal files inside folders. */
static bool is_owner_record_path(const char *p)
{
	if (!p || !*p) return false;
	if (strstr(p, "/Cache/") || strstr(p, ".bb-fence") ||
	    strstr(p, "/x/game.id") || strstr(p, "/x/.gen.unsettled"))
		return false;
	return strstr(p, ".rom-owner") != NULL || strstr(p, ".owner") != NULL ||
	       ends_with(p, "/game.id") || ends_with(p, "/moved.id") ||
	       ends_with(p, "/.gen.unsettled") || ends_with(p, "/.rom-owners") ||
	       ends_with(p, "/Saves/Nintendo Entertainment System") ||
	       ends_with(p, "/Saves/Game Boy Advance") ||
	       ends_with(p, "/Saves/Game Boy") ||
	       ends_with(p, "/Saves/Backups");
}

static bool is_forbidden_post_err_mut(const char *op, const char *a, const char *b)
{
	if (!a) return false;
	if (!strcmp(op, "close") || !strcmp(op, "fclose") || !strcmp(op, "fsync")) return false;
	if (strstr(a, "/Cache/") || strstr(a, ".bb-fence")) return false;
	if (b && (strstr(b, "/Cache/") || strstr(b, ".bb-fence"))) return false;
	if ((!strcmp(op, "unlink") || !strcmp(op, "rmdir") || !strcmp(op, "remove")) &&
	    (strstr(a, "-build/") || ends_with(a, "-build") || strstr(a, ".owner.claim") || strstr(a, ".tmp")))
		return false;
	if ((!strcmp(op, "rename") || !strcmp(op, "renameat2")) &&
	    strstr(a, "-build") && b && strstr(b, "/Set aside/"))
		return false;
	/* After commit C has already succeeded, rolling forward the committed -next or settling its
	 * .gen.unsettled -> .gen on a transient recovery probe is not a new publish or claim. */
	if (g_commit_c_done && g_mode == FS_FAULT_EIO_ONCE &&
	    (!strcmp(op, "rename") || !strcmp(op, "renameat2")) && b &&
	    ((strstr(a, "-next") && !strstr(b, "/Set aside/")) ||
	     (ends_with(a, "/.gen.unsettled") && ends_with(b, "/.gen"))))
		return false;
	if (!strcmp(op, "mkdir")) {
		struct stat st;
		if (__real_lstat(a, &st) == 0 && S_ISDIR(st.st_mode)) return false;
		if (strstr(a, "/Backups") || strstr(a, "/Set aside") || strstr(a, "-build")) return false;
	}
	if ((!strcmp(op, "open") || !strcmp(op, "fopen") || !strcmp(op, "write") || !strcmp(op, "fwrite")) &&
	    strstr(a, "-build/"))
		return false;
	return true;
}

static bool slurp_raw(const char *path, unsigned char *out, size_t cap, size_t *len_out)
{
	struct stat st;
	if (__real_lstat(path, &st) != 0 || !S_ISREG(st.st_mode) || (size_t)st.st_size > cap) return false;
	int fd = __real_open(path, O_RDONLY);
	if (fd < 0) return false;
	size_t got = 0;
	while (got < (size_t)st.st_size) {
		ssize_t r = __real_read(fd, out + got, (size_t)st.st_size - got);
		if (r <= 0) { __real_close(fd); return false; }
		got += (size_t)r;
	}
	__real_close(fd);
	*len_out = got;
	return true;
}

static bool write_raw(const char *path, const unsigned char *data, size_t len)
{
	int fd = __real_open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
	if (fd < 0) return false;
	size_t off = 0;
	while (off < len) {
		ssize_t w = __real_write(fd, data + off, len - off);
		if (w <= 0) { __real_close(fd); return false; }
		off += (size_t)w;
	}
	return __real_close(fd) == 0;
}

static tracked_fd *find_fd(int fd)
{
	if (fd < 0) return NULL;
	for (unsigned i = 0; i < TRACK_MAX_FDS; i++)
		if (g_fds[i].used && g_fds[i].fd == fd) return &g_fds[i];
	return NULL;
}

static void track_fd(int fd, const char *path, bool is_write, bool existed, bool has_old,
	const unsigned char *old_b, size_t old_l)
{
	tracked_fd *slot = find_fd(fd);
	if (!slot) {
		for (unsigned i = 0; i < TRACK_MAX_FDS; i++)
			if (!g_fds[i].used) { slot = &g_fds[i]; break; }
	}
	if (!slot) return;
	memset(slot, 0, sizeof *slot);
	slot->used = true;
	slot->is_write = is_write;
	slot->fd = fd;
	snprintf(slot->path, sizeof slot->path, "%s", norm_card_rel(path));
	slot->existed_before = existed;
	slot->has_old = has_old;
	slot->old_len = old_l;
	if (has_old && old_l) memcpy(slot->old_bytes, old_b, old_l);
}

static tracked_dir *find_dir(DIR *d)
{
	if (!d) return NULL;
	for (unsigned i = 0; i < TRACK_MAX_DIRS; i++)
		if (g_dirs[i].used && g_dirs[i].dir == d) return &g_dirs[i];
	return NULL;
}

static void track_dir(DIR *d, const char *path)
{
	if (!d) return;
	tracked_dir *slot = find_dir(d);
	if (!slot) {
		for (unsigned i = 0; i < TRACK_MAX_DIRS; i++)
			if (!g_dirs[i].used) { slot = &g_dirs[i]; break; }
	}
	if (!slot) return;
	slot->used = true;
	slot->dir = d;
	snprintf(slot->path, sizeof slot->path, "%s", norm_card_rel(path));
}

static void record_dir_op(fs_op_kind kind, const char *a, const char *b, bool has_pre, const unsigned char *pre, size_t pre_len)
{
	fs_dir_op op;
	memset(&op, 0, sizeof op);
	op.kind = kind;
	if (a) snprintf(op.a, sizeof op.a, "%s", norm_card_rel(a));
	if (b) snprintf(op.b, sizeof op.b, "%s", norm_card_rel(b));
	op.has_preimg = has_pre;
	op.preimg_len = pre_len;
	if (has_pre && pre_len) memcpy(op.preimg, pre, pre_len);
	if (g_nwin < 2) {
		g_win[g_nwin++] = op;
	} else {
		g_win[0] = g_win[1];
		g_win[1] = op;
	}
}

static void emit_and_die(const char *op, const char *a, const char *b)
{
	if (g_shared) {
		g_shared->cut_ord = g_ord;
		if (b) snprintf(g_shared->call_desc, sizeof g_shared->call_desc, "%s(%s -> %s)", op, a ? a : "", b);
		else snprintf(g_shared->call_desc, sizeof g_shared->call_desc, "%s(%s)", op, a ? a : "");
		g_shared->nwin = g_nwin;
		for (unsigned i = 0; i < g_nwin; i++) g_shared->win[i] = g_win[i];
		unsigned no = 0;
		for (unsigned i = 0; i < TRACK_MAX_FDS && no < FS_MAX_OPEN; i++) {
			if (!g_fds[i].used || !g_fds[i].is_write) continue;
			fs_open_snap *s = &g_shared->open_files[no++];
			s->active = true;
			snprintf(s->path, sizeof s->path, "%s", g_fds[i].path);
			s->existed_before = g_fds[i].existed_before;
			s->has_old = g_fds[i].has_old;
			s->old_len = g_fds[i].old_len;
			if (s->has_old && s->old_len) memcpy(s->old_bytes, g_fds[i].old_bytes, s->old_len);
		}
		g_shared->nopen = no;
	}
	_exit(FS_CUT_EXIT);
}

static void append_log(const char *op, const char *a, const char *b, bool is_write, bool owner_rec)
{
	if (!g_log || !g_log_len || *g_log_len >= g_log_cap) return;
	fs_call_meta *m = &g_log[(*g_log_len)++];
	memset(m, 0, sizeof *m);
	m->ord = g_ord;
	m->is_write = is_write;
	m->is_owner_rec = owner_rec;
	if (is_write && a) {
		if (strstr(a, ".owner") || (b && strstr(b, ".owner"))) m->is_claim = true;
		if (b && strstr(a, "-build") && strstr(b, "-next")) m->is_commit_c = true;
		if (b && strstr(b, "/Whole/")) m->is_r1 = true;
		if (b && strstr(a, "-next") && !strstr(b, "/Set aside/")) m->is_r2 = true;
	}
	snprintf(m->op, sizeof m->op, "%s", op);
	if (b) snprintf(m->desc, sizeof m->desc, "%s(%s -> %s)", op, a ? a : "", b);
	else snprintf(m->desc, sizeof m->desc, "%s(%s)", op, a ? a : "");
}

/* Returns 0 to proceed, or positive errno (EIO / ENOSPC) to inject an error on this call. */
static int tick_locked(const char *op, const char *a, const char *b, bool is_write)
{
	if (!g_armed || g_paused) return 0;
	if (g_mode == FS_FAULT_CUT) {
		if (!is_write) return 0;
		g_ord++;
		if (g_shared) g_shared->total_ops = g_ord;
		append_log(op, a, b, true, false);
		if (g_cut_at > 0 && g_ord == g_cut_at) emit_and_die(op, a, b);
		return 0;
	}

	g_ord++;
	if (g_shared) g_shared->io_total_ops = g_ord;
	bool owner_rec = !is_write && (is_owner_record_path(a) || is_owner_record_path(b));
	append_log(op, a, b, is_write, owner_rec);

	int inject = 0;
	if (g_mode == FS_FAULT_EIO_ONCE && g_cut_at > 0 && g_ord == g_cut_at) {
		inject = EIO;
	} else if (g_mode == FS_FAULT_EIO_PERSIST && g_cut_at > 0 && (g_ord == g_cut_at || g_persist_active)) {
		g_persist_active = true;
		inject = EIO;
	} else if (g_mode == FS_FAULT_ENOSPC && g_cut_at > 0 && g_ord == g_cut_at && is_write) {
		inject = ENOSPC;
	}

	if (inject != 0) {
		if (g_shared && !g_shared->io_hit) {
			g_shared->io_hit = true;
			g_shared->io_hit_is_write = is_write;
			g_shared->io_hit_owner_rec = owner_rec;
			if (b) snprintf(g_shared->io_hit_desc, sizeof g_shared->io_hit_desc, "%s(%s -> %s)", op, a ? a : "", b);
			else snprintf(g_shared->io_hit_desc, sizeof g_shared->io_hit_desc, "%s(%s)", op, a ? a : "");
		}
		if (owner_rec) g_owner_err_seen = true;
		return inject;
	}
	if (is_write && (!strcmp(op, "rename") || !strcmp(op, "renameat2")) &&
	    a && b && strstr(a, "-build") && strstr(b, "-next"))
		g_commit_c_done = true;
	if (is_write && g_owner_err_seen && g_shared && is_forbidden_post_err_mut(op, a, b)) {
		if (!g_shared->io_mutated_after_owner_err) {
			if (b) snprintf(g_shared->io_mut_desc, sizeof g_shared->io_mut_desc, "%s(%s -> %s)", op, a ? a : "", b);
			else snprintf(g_shared->io_mut_desc, sizeof g_shared->io_mut_desc, "%s(%s)", op, a ? a : "");
		}
		g_shared->io_mutated_after_owner_err = true;
	}
	return 0;
}

static void arm_common(fs_cut_shared *shared, fs_fault_mode mode, unsigned long target)
{
	pthread_mutex_lock(&g_mtx);
	g_shared = shared;
	g_mode = mode;
	g_ord = 0;
	g_cut_at = target;
	g_persist_active = false;
	g_owner_err_seen = false;
	g_commit_c_done = false;
	g_nwin = 0;
	memset(g_win, 0, sizeof g_win);
	memset(g_fds, 0, sizeof g_fds);
	memset(g_dirs, 0, sizeof g_dirs);
	g_armed = true;
	g_paused = false;
	pthread_mutex_unlock(&g_mtx);
}

void fs_cut_arm(fs_cut_shared *shared, unsigned long cut_at) { arm_common(shared, FS_FAULT_CUT, cut_at); }
void fs_ioerr_arm(fs_cut_shared *shared, fs_fault_mode mode, unsigned long target_ord) { arm_common(shared, mode, target_ord); }

void fs_cut_set_log(fs_call_meta *buf, unsigned cap, unsigned *len_out)
{
	pthread_mutex_lock(&g_mtx);
	g_log = buf;
	g_log_cap = cap;
	g_log_len = len_out;
	if (g_log_len) *g_log_len = 0;
	pthread_mutex_unlock(&g_mtx);
}

void fs_cut_disarm(void)
{
	pthread_mutex_lock(&g_mtx);
	if (g_shared && g_cut_at == 0) {
		if (g_mode == FS_FAULT_CUT) g_shared->total_ops = g_ord;
		else g_shared->io_total_ops = g_ord;
	}
	g_armed = false;
	g_paused = false;
	pthread_mutex_unlock(&g_mtx);
}

void fs_cut_pause(void)
{
	pthread_mutex_lock(&g_mtx);
	g_paused = true;
	pthread_mutex_unlock(&g_mtx);
}

void fs_cut_resume(void)
{
	pthread_mutex_lock(&g_mtx);
	g_paused = false;
	pthread_mutex_unlock(&g_mtx);
}

void fs_cut_settle(void)
{
	pthread_mutex_lock(&g_mtx);
	g_nwin = 0;
	memset(g_win, 0, sizeof g_win);
	pthread_mutex_unlock(&g_mtx);
}

unsigned long fs_cut_count(void)
{
	pthread_mutex_lock(&g_mtx);
	unsigned long n = g_ord;
	pthread_mutex_unlock(&g_mtx);
	return n;
}

int __wrap_open(const char *path, int flags, ...)
{
	mode_t mode = 0;
	if (flags & (O_CREAT | O_TMPFILE)) {
		va_list ap;
		va_start(ap, flags);
		mode = (mode_t)va_arg(ap, int);
		va_end(ap);
	}
	bool mut = (flags & (O_WRONLY | O_RDWR | O_CREAT | O_TRUNC)) != 0;
	if (!is_card_path(path))
		return (flags & (O_CREAT | O_TMPFILE)) ? __real_open(path, flags, mode) : __real_open(path, flags);

	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused || (!mut && g_mode == FS_FAULT_CUT)) {
		pthread_mutex_unlock(&g_mtx);
		return (flags & (O_CREAT | O_TMPFILE)) ? __real_open(path, flags, mode) : __real_open(path, flags);
	}
	int err = tick_locked(mut ? "open" : "open_r", path, NULL, mut);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	struct stat st;
	bool existed = mut && __real_lstat(path, &st) == 0;
	unsigned char old_b[FS_PREIMG_CAP];
	size_t old_l = 0;
	bool has_old = existed && slurp_raw(path, old_b, sizeof old_b, &old_l);
	int fd = (flags & (O_CREAT | O_TMPFILE)) ? __real_open(path, flags, mode) : __real_open(path, flags);
	if (fd >= 0) {
		track_fd(fd, path, mut, existed, has_old, old_b, old_l);
		if (mut && !existed && (flags & O_CREAT)) record_dir_op(FS_OP_CREATE, path, NULL, false, NULL, 0);
	}
	pthread_mutex_unlock(&g_mtx);
	return fd;
}

FILE *__wrap_fopen(const char *path, const char *mode)
{
	bool mut = mode && strpbrk(mode, "wa+") != NULL;
	if (!is_card_path(path)) return __real_fopen(path, mode);

	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused || (!mut && g_mode == FS_FAULT_CUT)) {
		pthread_mutex_unlock(&g_mtx);
		return __real_fopen(path, mode);
	}
	int err = tick_locked(mut ? "fopen" : "fopen_r", path, NULL, mut);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return NULL; }
	struct stat st;
	bool existed = mut && __real_lstat(path, &st) == 0;
	unsigned char old_b[FS_PREIMG_CAP];
	size_t old_l = 0;
	bool has_old = existed && slurp_raw(path, old_b, sizeof old_b, &old_l);
	FILE *f = __real_fopen(path, mode);
	if (f) {
		track_fd(fileno(f), path, mut, existed, has_old, old_b, old_l);
		if (mut && !existed) record_dir_op(FS_OP_CREATE, path, NULL, false, NULL, 0);
	}
	pthread_mutex_unlock(&g_mtx);
	return f;
}

int __wrap_mkdir(const char *path, mode_t mode)
{
	if (!is_card_path(path)) return __real_mkdir(path, mode);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused) {
		pthread_mutex_unlock(&g_mtx);
		return __real_mkdir(path, mode);
	}
	int err = tick_locked("mkdir", path, NULL, true);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	int r = __real_mkdir(path, mode);
	if (r == 0) record_dir_op(FS_OP_MKDIR, path, NULL, false, NULL, 0);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_rename(const char *oldpath, const char *newpath)
{
	if (!is_card_path(oldpath) && !is_card_path(newpath)) return __real_rename(oldpath, newpath);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused) {
		pthread_mutex_unlock(&g_mtx);
		return __real_rename(oldpath, newpath);
	}
	int err = tick_locked("rename", oldpath, newpath, true);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	unsigned char pre[FS_PREIMG_CAP];
	size_t pre_len = 0;
	bool has_pre = slurp_raw(newpath, pre, sizeof pre, &pre_len);
	int r = __real_rename(oldpath, newpath);
	if (r == 0) record_dir_op(FS_OP_RENAME, oldpath, newpath, has_pre, pre, pre_len);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_renameat2(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned flags)
{
	if (!is_card_path(oldpath) && !is_card_path(newpath))
		return __real_renameat2(olddirfd, oldpath, newdirfd, newpath, flags);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused) {
		pthread_mutex_unlock(&g_mtx);
		return __real_renameat2(olddirfd, oldpath, newdirfd, newpath, flags);
	}
	int err = tick_locked("renameat2", oldpath, newpath, true);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	unsigned char pre[FS_PREIMG_CAP];
	size_t pre_len = 0;
	bool has_pre = (flags == 0) && slurp_raw(newpath, pre, sizeof pre, &pre_len);
	int r = __real_renameat2(olddirfd, oldpath, newdirfd, newpath, flags);
	if (r == 0) record_dir_op(FS_OP_RENAME, oldpath, newpath, has_pre, pre, pre_len);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_unlink(const char *path)
{
	if (!is_card_path(path)) return __real_unlink(path);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused) {
		pthread_mutex_unlock(&g_mtx);
		return __real_unlink(path);
	}
	int err = tick_locked("unlink", path, NULL, true);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	unsigned char pre[FS_PREIMG_CAP];
	size_t pre_len = 0;
	bool has_pre = slurp_raw(path, pre, sizeof pre, &pre_len);
	int r = __real_unlink(path);
	if (r == 0) record_dir_op(FS_OP_UNLINK, path, NULL, has_pre, pre, pre_len);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_rmdir(const char *path)
{
	if (!is_card_path(path)) return __real_rmdir(path);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused) {
		pthread_mutex_unlock(&g_mtx);
		return __real_rmdir(path);
	}
	int err = tick_locked("rmdir", path, NULL, true);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	int r = __real_rmdir(path);
	if (r == 0) record_dir_op(FS_OP_RMDIR, path, NULL, false, NULL, 0);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_remove(const char *path)
{
	if (!is_card_path(path)) return __real_remove(path);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused) {
		pthread_mutex_unlock(&g_mtx);
		return __real_remove(path);
	}
	int err = tick_locked("remove", path, NULL, true);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	struct stat st;
	bool is_dir = __real_lstat(path, &st) == 0 && S_ISDIR(st.st_mode);
	unsigned char pre[FS_PREIMG_CAP];
	size_t pre_len = 0;
	bool has_pre = !is_dir && slurp_raw(path, pre, sizeof pre, &pre_len);
	int r = __real_remove(path);
	if (r == 0) record_dir_op(is_dir ? FS_OP_RMDIR : FS_OP_UNLINK, path, NULL, has_pre, pre, pre_len);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_link(const char *oldpath, const char *newpath)
{
	if (!is_card_path(newpath)) return __real_link(oldpath, newpath);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused) {
		pthread_mutex_unlock(&g_mtx);
		return __real_link(oldpath, newpath);
	}
	int err = tick_locked("link", oldpath, newpath, true);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	int r = __real_link(oldpath, newpath);
	if (r == 0) record_dir_op(FS_OP_CREATE, newpath, NULL, false, NULL, 0);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

ssize_t __wrap_write(int fd, const void *buf, size_t count)
{
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused) ? find_fd(fd) : NULL;
	if (!slot || !slot->is_write) {
		pthread_mutex_unlock(&g_mtx);
		return __real_write(fd, buf, count);
	}
	int err = tick_locked("write", slot->path, NULL, true);
	if (err) { slot->io_err = true; pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	ssize_t r = __real_write(fd, buf, count);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

size_t __wrap_fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
	int fd = stream ? fileno(stream) : -1;
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused) ? find_fd(fd) : NULL;
	if (!slot || !slot->is_write) {
		pthread_mutex_unlock(&g_mtx);
		return __real_fwrite(ptr, size, nmemb, stream);
	}
	int err = tick_locked("fwrite", slot->path, NULL, true);
	if (err) { slot->io_err = true; pthread_mutex_unlock(&g_mtx); errno = err; return 0; }
	size_t r = __real_fwrite(ptr, size, nmemb, stream);
	if (r > 0) fflush(stream);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

ssize_t __wrap_read(int fd, void *buf, size_t count)
{
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused && g_mode != FS_FAULT_CUT) ? find_fd(fd) : NULL;
	if (!slot) {
		pthread_mutex_unlock(&g_mtx);
		return __real_read(fd, buf, count);
	}
	int err = tick_locked("read", slot->path, NULL, false);
	if (err) { slot->io_err = true; pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	ssize_t r = __real_read(fd, buf, count);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

size_t __wrap_fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
	int fd = stream ? fileno(stream) : -1;
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused && g_mode != FS_FAULT_CUT) ? find_fd(fd) : NULL;
	if (!slot) {
		pthread_mutex_unlock(&g_mtx);
		return __real_fread(ptr, size, nmemb, stream);
	}
	int err = tick_locked("fread", slot->path, NULL, false);
	if (err) { slot->io_err = true; pthread_mutex_unlock(&g_mtx); errno = err; return 0; }
	size_t r = __real_fread(ptr, size, nmemb, stream);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_ferror(FILE *stream)
{
	int fd = stream ? fileno(stream) : -1;
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused && g_mode != FS_FAULT_CUT) ? find_fd(fd) : NULL;
	bool err = slot && slot->io_err;
	pthread_mutex_unlock(&g_mtx);
	return err ? 1 : __real_ferror(stream);
}

int __wrap_stat(const char *path, struct stat *st)
{
	if (!is_card_path(path)) return __real_stat(path, st);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused || g_mode == FS_FAULT_CUT) {
		pthread_mutex_unlock(&g_mtx);
		return __real_stat(path, st);
	}
	int err = tick_locked("stat", path, NULL, false);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	int r = __real_stat(path, st);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

int __wrap_lstat(const char *path, struct stat *st)
{
	if (!is_card_path(path)) return __real_lstat(path, st);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused || g_mode == FS_FAULT_CUT) {
		pthread_mutex_unlock(&g_mtx);
		return __real_lstat(path, st);
	}
	int err = tick_locked("lstat", path, NULL, false);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return -1; }
	int r = __real_lstat(path, st);
	pthread_mutex_unlock(&g_mtx);
	return r;
}

DIR *__wrap_opendir(const char *path)
{
	if (!is_card_path(path)) return __real_opendir(path);
	pthread_mutex_lock(&g_mtx);
	if (!g_armed || g_paused || g_mode == FS_FAULT_CUT) {
		pthread_mutex_unlock(&g_mtx);
		return __real_opendir(path);
	}
	int err = tick_locked("opendir", path, NULL, false);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return NULL; }
	DIR *d = __real_opendir(path);
	if (d) track_dir(d, path);
	pthread_mutex_unlock(&g_mtx);
	return d;
}

struct dirent *__wrap_readdir(DIR *d)
{
	pthread_mutex_lock(&g_mtx);
	tracked_dir *slot = (g_armed && !g_paused && g_mode != FS_FAULT_CUT) ? find_dir(d) : NULL;
	if (!slot) {
		pthread_mutex_unlock(&g_mtx);
		return __real_readdir(d);
	}
	int err = tick_locked("readdir", slot->path, NULL, false);
	if (err) { pthread_mutex_unlock(&g_mtx); errno = err; return NULL; }
	struct dirent *e = __real_readdir(d);
	pthread_mutex_unlock(&g_mtx);
	return e;
}

int __wrap_closedir(DIR *d)
{
	pthread_mutex_lock(&g_mtx);
	tracked_dir *slot = find_dir(d);
	if (slot) slot->used = false;
	pthread_mutex_unlock(&g_mtx);
	return __real_closedir(d);
}

int __wrap_fsync(int fd)
{
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused) ? find_fd(fd) : NULL;
	int err = (slot && slot->is_write) ? tick_locked("fsync", slot->path, NULL, true) : 0;
	pthread_mutex_unlock(&g_mtx);
	if (err) { errno = err; return -1; }
	/* Page cache is coherent across fork/_exit on Linux; M1/M2 crash semantics are modeled in software
	 * without stalling host SSD journals on thousands of simulated cuts. */
	return fcntl(fd, F_GETFD) < 0 ? -1 : 0;
}

int __wrap_close(int fd)
{
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused) ? find_fd(fd) : NULL;
	if (!slot || !slot->is_write) {
		if (slot) slot->used = false;
		pthread_mutex_unlock(&g_mtx);
		return __real_close(fd);
	}
	int err = tick_locked("close", slot->path, NULL, true);
	slot->used = false;
	int r = __real_close(fd);
	pthread_mutex_unlock(&g_mtx);
	if (err) { errno = err; return -1; }
	return r;
}

int __wrap_fclose(FILE *stream)
{
	int fd = stream ? fileno(stream) : -1;
	pthread_mutex_lock(&g_mtx);
	tracked_fd *slot = (g_armed && !g_paused) ? find_fd(fd) : NULL;
	if (!slot || !slot->is_write) {
		if (slot) slot->used = false;
		pthread_mutex_unlock(&g_mtx);
		return __real_fclose(stream);
	}
	int err = tick_locked("fclose", slot->path, NULL, true);
	slot->used = false;
	int r = __real_fclose(stream);
	pthread_mutex_unlock(&g_mtx);
	if (err) { errno = err; return EOF; }
	return r;
}

/* ---- M2 post-cut transforms on a copied card tree (runs in parent with g_armed == false) --------------------- */
static void full_at(char out[1024], const char *root, const char *rel)
{
	snprintf(out, 1024, "%s/%s", root, rel);
}

static void undo_op(const char *root, const fs_dir_op *op)
{
	char pa[1024], pb[1024];
	full_at(pa, root, op->a);
	full_at(pb, root, op->b);
	switch (op->kind) {
	case FS_OP_MKDIR:
		(void)__real_rmdir(pa);
		break;
	case FS_OP_CREATE:
		(void)__real_unlink(pa);
		break;
	case FS_OP_RENAME:
		if (__real_rename(pb, pa) == 0 && op->has_preimg)
			(void)write_raw(pb, op->preimg, op->preimg_len);
		break;
	case FS_OP_UNLINK:
		if (op->has_preimg) (void)write_raw(pa, op->preimg, op->preimg_len);
		else (void)write_raw(pa, (const unsigned char *)"", 0);
		break;
	case FS_OP_RMDIR:
		(void)__real_mkdir(pa, 0777);
		break;
	default:
		break;
	}
}

static void replay_op(const char *root, const fs_dir_op *op, bool has_created, const unsigned char *created, size_t clen)
{
	char pa[1024], pb[1024];
	full_at(pa, root, op->a);
	full_at(pb, root, op->b);
	switch (op->kind) {
	case FS_OP_MKDIR:
		(void)__real_mkdir(pa, 0777);
		break;
	case FS_OP_CREATE:
		if (has_created) (void)write_raw(pa, created, clen);
		else (void)write_raw(pa, (const unsigned char *)"", 0);
		break;
	case FS_OP_RENAME:
		(void)__real_rename(pa, pb);
		break;
	case FS_OP_UNLINK:
		(void)__real_unlink(pa);
		break;
	case FS_OP_RMDIR:
		(void)__real_rmdir(pa);
		break;
	default:
		break;
	}
}

static bool tear_one(const char *root, const fs_open_snap *s, unsigned tear_mode)
{
	if (!s->active || tear_mode == FS_TEAR_ASIS) return true;
	char p[1024];
	full_at(p, root, s->path);
	struct stat st;
	if (__real_lstat(p, &st) != 0 || !S_ISREG(st.st_mode)) return true;
	if (tear_mode == FS_TEAR_ZERO) {
		size_t n = (size_t)st.st_size;
		unsigned char *z = calloc(1, n ? n : 1);
		if (!z) return false;
		bool ok = write_raw(p, z, n);
		free(z);
		return ok;
	}
	if (tear_mode == FS_TEAR_SHORT) return truncate(p, st.st_size / 2) == 0;
	if (tear_mode == FS_TEAR_STALE) {
		if (s->has_old) return write_raw(p, s->old_bytes, s->old_len);
		return truncate(p, 0) == 0;
	}
	return true;
}

bool fs_apply_m2(const char *card_root, const fs_cut_shared *info, unsigned drop_mask, unsigned tear_mode)
{
	if (!info) return true;
	if (drop_mask != 0 && info->nwin > 0) {
		unsigned char op1_saved[FS_PREIMG_CAP];
		size_t op1_len = 0;
		bool op1_has = false;
		bool keep_op1 = info->nwin == 2 && (drop_mask & 1u) != 0 && (drop_mask & 2u) == 0;
		if (keep_op1 && info->win[1].kind == FS_OP_CREATE) {
			char p1[1024];
			full_at(p1, card_root, info->win[1].a);
			op1_has = slurp_raw(p1, op1_saved, sizeof op1_saved, &op1_len);
		}
		if (info->nwin == 2 && ((drop_mask & 2u) || keep_op1))
			undo_op(card_root, &info->win[1]);
		if (drop_mask & 1u)
			undo_op(card_root, &info->win[0]);
		if (keep_op1)
			replay_op(card_root, &info->win[1], op1_has, op1_saved, op1_len);
	}
	bool ok = true;
	for (unsigned i = 0; i < info->nopen; i++)
		if (!tear_one(card_root, &info->open_files[i], tear_mode)) ok = false;
	return ok;
}
