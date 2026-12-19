/* The file calls of the progress transactions (bb_gen*.c), in one small surface so a host test can run the same
 * code on a fake card that models power cuts (tests/gen_tx/fakefs.c). The app links bbfs_posix.c. Every rename is
 * no-clobber (an existing target is BBFS_EXISTS, never replaced) and moves a file or a whole directory. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
	BBFS_OK,
	BBFS_ABSENT,  /* the name does not exist (never used for an I/O error) */
	BBFS_EXISTS,  /* mkdir / create / rename target already exists */
	BBFS_ERR,     /* an I/O error: nothing can be concluded about the name */
	BBFS_NOSPACE,
	BBFS_BAD      /* content check failed (used by the bb_gen helpers, never by a file call) */
} bbfs_rc;

typedef struct bbfs_file bbfs_file;

bbfs_rc bbfs_stat(const char *path, bool *is_dir, uint64_t *size);
bbfs_rc bbfs_mkdir(const char *path);
bbfs_rc bbfs_create(const char *path, bbfs_file **out);   /* exclusive: an existing name is BBFS_EXISTS */
bbfs_rc bbfs_open_read(const char *path, bbfs_file **out);
bbfs_rc bbfs_write(bbfs_file *f, const void *data, size_t len);
bbfs_rc bbfs_read(bbfs_file *f, void *data, size_t cap, size_t *got);
bbfs_rc bbfs_sync(bbfs_file *f);                          /* flush + fsync */
bbfs_rc bbfs_close(bbfs_file *f);
bbfs_rc bbfs_rename(const char *from, const char *to);    /* no-clobber; files and non-empty directories */
bbfs_rc bbfs_unlink(const char *path);
bbfs_rc bbfs_rmdir(const char *path);
typedef bool (*bbfs_visit)(const char *name, bool is_dir, void *context);   /* false stops the listing */
bbfs_rc bbfs_list(const char *dir, bbfs_visit visit, void *context);
uint64_t bbfs_free_bytes(const char *path);

/* ASCII case-insensitive whole-name equality (3DS FAT32 rule). */
static inline bool bbfs_ascii_ieq(const char *a, const char *b)
{
	for (; *a && *b; a++, b++) {
		unsigned char x = (unsigned char)*a, y = (unsigned char)*b;
		if (x >= 'A' && x <= 'Z') x = (unsigned char)(x + ('a' - 'A'));
		if (y >= 'A' && y <= 'Z') y = (unsigned char)(y + ('a' - 'A'));
		if (x != y) return false;
	}
	return *a == *b;
}

#if !defined(__3DS__) && !(defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__))
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#endif

/* Match a directory entry against a canonical control name using the filesystem's case rule:
 * ASCII case-insensitive on the 3DS FAT card; on host, exact on case-sensitive POSIX and
 * case-folded when the directory itself is case-insensitive (vfat / ext4 casefold harness). */
static inline bool bbfs_name_eq(const char *dir, const char *entry, const char *want)
{
#if defined(__3DS__) || (defined(BB_RESIDENT_MODULE_BUILD) && defined(__arm__))
	(void)dir;
	return bbfs_ascii_ieq(entry, want);
#else
	if (!strcmp(entry, want)) return true;
	if (!dir || !*dir || !bbfs_ascii_ieq(entry, want)) return false;
	char p[512];
	struct stat st;
	return snprintf(p, sizeof p, "%s/%s", dir, want) < (int)sizeof p && stat(p, &st) == 0;
#endif
}
