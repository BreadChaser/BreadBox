/* bbfs on the real card (3DS: newlib's sdmc device, plus the SD archive's own renames, which never replace a target)
 * and on a host disk (renameat2 with RENAME_NOREPLACE). */
#define _GNU_SOURCE
#pragma GCC optimize("Oz")
#include "cold_code.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bbfs.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __3DS__
#include <3ds.h>
BB_MENU_OBJECT_TEXT_CONST;
#else
#include <sys/statvfs.h>
#if defined(__linux__) && !defined(RENAME_NOREPLACE)   /* a header a host test -include'd came before _GNU_SOURCE */
int renameat2(int olddirfd, const char *oldpath, int newdirfd, const char *newpath, unsigned int flags);
#define RENAME_NOREPLACE (1 << 0)
#endif
#endif

struct bbfs_file { FILE *f; uint64_t left; bool sized; };

static bbfs_rc from_errno(int e)
{
	return e == ENOENT || e == ENOTDIR ? BBFS_ABSENT : e == EEXIST ? BBFS_EXISTS : e == ENOSPC ? BBFS_NOSPACE : BBFS_ERR;
}

bbfs_rc bbfs_stat(const char *path, bool *is_dir, uint64_t *size)
{
	struct stat st;
	if (safe_read_cancelled(NULL)) return BBFS_ERR;
	if (stat(path, &st)) return from_errno(errno);
	if (is_dir) *is_dir = S_ISDIR(st.st_mode);
	if (size) *size = (uint64_t)st.st_size;
	return BBFS_OK;
}

/* A folder transaction's step (a new folder, a new file, a rename): the close watch sees the save worker move on
 * (bb_platform_saves.c), however long the card takes for the whole folder. */
static bbfs_rc step_done(bbfs_rc rc)
{
#if defined(__3DS__) && defined(BB_UI_FIXTURES)
	static int slow = -1;   /* tests: a slow card, 2 s inside every step (marker sdmc:/first-folder-slow, read once) */
	if (slow < 0) slow = !access("sdmc:/first-folder-slow", F_OK);
	if (slow) svcSleepThread(2000000000LL);
#endif
	safe_worker_note(1);
	return rc;
}

bbfs_rc bbfs_mkdir(const char *path) { return step_done(mkdir(path, 0777) ? from_errno(errno) : BBFS_OK); }

static bbfs_rc wrap(FILE *f, uint64_t left, bool sized, bbfs_file **out)
{
	bbfs_file *h = f ? malloc(sizeof *h) : NULL;
	if (!h) {
		if (f) fclose(f);
		return BBFS_ERR;
	}
	h->f = f;
	h->left = left;
	h->sized = sized;
	*out = h;
	return BBFS_OK;
}

/* Invalidate before create/rename/unlink/rmdir (not after). This is safe today because:
 * - rename uses RENAME_NOREPLACE / FSUSER_Rename*, so the destination did not exist before and the source
 *   does not exist after; the next folder taking a path invalidates it again before its own rename;
 * - missing/bad reads are never cached, and moves/installs end in bbg_fence() (advances bbg_changes()).
 * A future change that replaces an existing valid game.id in place without fencing or post-invalidating,
 * or that caches absent/negative results, would make pre-only invalidation unsafe. */
extern void bbg_owner_id_invalidate_path(const char *path) __attribute__((weak));
static void invalidate_owner_id(const char *path) { if (bbg_owner_id_invalidate_path) bbg_owner_id_invalidate_path(path); }

bbfs_rc bbfs_create(const char *path, bbfs_file **out)
{
	invalidate_owner_id(path);
	int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
	if (fd < 0) return step_done(from_errno(errno));
	FILE *f = fdopen(fd, "wb");
	if (!f) { close(fd); return BBFS_ERR; }
	return step_done(wrap(f, 0, false, out));
}

bbfs_rc bbfs_open_read(const char *path, bbfs_file **out)
{
	if (safe_read_cancelled(NULL)) return BBFS_ERR;
	FILE *f = fopen(path, "rb");
	if (!f) return from_errno(errno);
	(void)setvbuf(f, NULL, _IONBF, 0);
	struct stat st;
	bool sized = !safe_read_cancelled(NULL) && !fstat(fileno(f), &st) && S_ISREG(st.st_mode) && st.st_size >= 0;
	return wrap(f, sized ? (uint64_t)st.st_size : 0, sized, out);
}

bbfs_rc bbfs_write(bbfs_file *h, const void *data, size_t len)
{
	return fwrite(data, 1, len, h->f) == len ? BBFS_OK : from_errno(errno);
}

bbfs_rc bbfs_read(bbfs_file *h, void *data, size_t cap, size_t *got)
{
	if (safe_read_cancelled(NULL)) { *got = 0; return BBFS_ERR; }
	size_t want = cap;
	if (h->sized && cap) {
		if (!h->left) want = 1;
		else if (h->left < want) want = (size_t)h->left;
	}
	size_t n = fread(data, 1, want, h->f);
	*got = n;
	if (h->sized) {
		if (n <= h->left) h->left -= n;
		else { h->left = 0; h->sized = false; }
	}
	return ferror(h->f) ? BBFS_ERR : BBFS_OK;
}

bbfs_rc bbfs_sync(bbfs_file *h)
{
	return fflush(h->f) || fsync(fileno(h->f)) ? from_errno(errno) : BBFS_OK;
}

bbfs_rc bbfs_close(bbfs_file *h)
{
	int r = fclose(h->f);
	free(h);
	return r ? BBFS_ERR : BBFS_OK;
}

#ifdef __3DS__
static bool sd_path(const char *path, uint16_t out[512])
{
	if (!strncmp(path, "sdmc:", 5)) path += 5;
	ssize_t n = utf8_to_utf16(out, (const uint8_t *)path, 511);
	if (n <= 0 || n >= 512) return false;
	out[n] = 0;
	return true;
}
#endif

static bbfs_rc rename_once(const char *from, const char *to)
{
	invalidate_owner_id(from);
	invalidate_owner_id(to);
#ifdef __3DS__
	bool dir = false;
	bbfs_rc rc = bbfs_stat(from, &dir, NULL);
	if (rc != BBFS_OK) return rc;
	if (bbfs_stat(to, NULL, NULL) == BBFS_OK) return BBFS_EXISTS;
	uint16_t a[512], b[512];
	FS_Archive sd;
	if (!sd_path(from, a) || !sd_path(to, b) || R_FAILED(FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
		return BBFS_ERR;
	Result r = dir ? FSUSER_RenameDirectory(sd, fsMakePath(PATH_UTF16, a), sd, fsMakePath(PATH_UTF16, b))
	               : FSUSER_RenameFile(sd, fsMakePath(PATH_UTF16, a), sd, fsMakePath(PATH_UTF16, b));
	FSUSER_CloseArchive(sd);
	return R_SUCCEEDED(r) ? BBFS_OK : bbfs_stat(to, NULL, NULL) == BBFS_OK ? BBFS_EXISTS : BBFS_ERR;
#elif defined(__linux__)
	return renameat2(AT_FDCWD, from, AT_FDCWD, to, RENAME_NOREPLACE) ? from_errno(errno) : BBFS_OK;
#else
	if (!access(to, F_OK)) return BBFS_EXISTS;
	return rename(from, to) ? from_errno(errno) : BBFS_OK;
#endif
}

bbfs_rc bbfs_rename(const char *from, const char *to) { return step_done(rename_once(from, to)); }

bbfs_rc bbfs_unlink(const char *path) { invalidate_owner_id(path); return unlink(path) ? from_errno(errno) : BBFS_OK; }
bbfs_rc bbfs_rmdir(const char *path) { invalidate_owner_id(path); return rmdir(path) ? from_errno(errno) : BBFS_OK; }

bbfs_rc bbfs_list(const char *dir, bbfs_visit visit, void *context)
{
	if (safe_read_cancelled(NULL)) return BBFS_ERR;
	DIR *d = opendir(dir);
	if (!d) return from_errno(errno);
	bbfs_rc rc = BBFS_OK;
	for (;;) {
		if (safe_read_cancelled(NULL)) { rc = BBFS_ERR; break; }
		errno = 0;
		struct dirent *e = readdir(d);
		if (!e) { if (errno) rc = BBFS_ERR; break; }
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
		bool is_dir = false;
#ifdef DT_DIR
		if (e->d_type == DT_DIR) is_dir = true;
		else if (e->d_type == DT_UNKNOWN)
#endif
		{
			char full[1024];
			struct stat st;
			if (safe_read_cancelled(NULL) || snprintf(full, sizeof full, "%s/%s", dir, e->d_name) >= (int)sizeof full || stat(full, &st)) {
				rc = BBFS_ERR;
				break;
			}
			is_dir = S_ISDIR(st.st_mode);
		}
		if (!visit(e->d_name, is_dir, context)) break;
	}
	if (closedir(d) && rc == BBFS_OK) rc = BBFS_ERR;
	return rc;
}

uint64_t bbfs_free_bytes(const char *path)
{
#ifdef __3DS__
	(void)path;
	FS_ArchiveResource r;
	if (R_FAILED(FSUSER_GetArchiveResource(&r, SYSTEM_MEDIATYPE_SD))) return 0;
	return (uint64_t)r.freeClusters * r.clusterSize;
#else
	struct statvfs v;
	return statvfs(path, &v) ? 0 : (uint64_t)v.f_bavail * v.f_frsize;
#endif
}
#endif
