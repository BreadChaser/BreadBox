/* One file replaced by stage and rename (the receipt, its repair, Drawings / Settings): the new bytes' digest is in
 * the stage's and the pre-image's names, so a restart verifies against the card, never against memory. The replaced
 * file moves to `aside` (Backups); nothing is unlinked. The recovery rows are in bbg_recover_file. */
#pragma GCC optimize("Oz")
#include "cold_code.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)
#ifdef __3DS__
#ifndef BB_RESIDENT_MODULE_BUILD
BB_MENU_OBJECT_TEXT_CONST;
#endif
#endif
#include "bb_gen_internal.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
/* The folder is touched only through its handle (bbg_open_dir): the raw calls are errors. */
#ifndef BB_RESIDENT_MODULE_BUILD
#pragma GCC poison bbfs_rename bbfs_list bbfs_stat bbfs_unlink bbfs_create bbfs_mkdir bbfs_open_read
#endif

enum { MAX_STAGES = 8, STEPS = 8 };

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif

typedef struct { char tx[BBG_OWNER]; uint32_t crc; uint64_t fnv; char rel[BBG_REL]; } staged;
typedef struct {
	const char *name;
	staged stage[MAX_STAGES], old[MAX_STAGES];
	unsigned nstage, nold;
	bool overflow;
} file_scan;

/* "<name>.n-<tx16>-<crc8>-<fnv16>" (stage) or "<name>.o-…" (pre-image) */
static bool file_visit(const char *entry, bool is_dir, void *context)
{
	file_scan *s = context;
	size_t nl = strlen(s->name);
	if (is_dir || strncmp(entry, s->name, nl) || entry[nl] != '.' || (entry[nl + 1] != 'n' && entry[nl + 1] != 'o') ||
	    entry[nl + 2] != '-')
		return true;
	const char *p = entry + nl + 3;
	if (strlen(p) != 16 + 1 + 8 + 1 + 16 || p[16] != '-' || p[25] != '-' || strspn(p, "0123456789abcdef-") != 42)
		return true;
	bool is_old = entry[nl + 1] == 'o';
	unsigned *n = is_old ? &s->nold : &s->nstage;
	if (*n == MAX_STAGES) { s->overflow = true; return false; }
	staged *e = is_old ? &s->old[*n] : &s->stage[*n];
	snprintf(e->tx, BBG_OWNER, "%.16s", p);
	unsigned c = 0;
	unsigned long long h = 0;
	sscanf(p + 17, "%8x-%16llx", &c, &h);
	e->crc = c;
	e->fnv = h;
	if (snprintf(e->rel, BBG_REL, "%s", entry) >= BBG_REL) { s->overflow = true; return false; }
	(*n)++;
	return true;
}

static bbfs_rc matches(const bbg_dir *dir, const char *rel, uint32_t crc, uint64_t fnv)
{
	uint64_t s; uint32_t c; uint64_t h;
	bbfs_rc rc = bbg_dir_hash(dir, rel, &s, &c, &h);
	if (rc != BBFS_OK) return rc;
	return c == crc && h == fnv ? BBFS_OK : BBFS_BAD;
}

static bbg_result res(bbfs_rc rc)
{
	return rc == BBFS_NOSPACE ? BBG_NO_SPACE : rc == BBFS_BAD || rc == BBFS_EXISTS ? BBG_HOLD : BBG_UNKNOWN;
}

/* Move the folder's file `rel` into `aside` (made if needed; its backup parent is made as needed), fenced. */
static bbg_result put_aside(const bbg_dir *dir, const char *rel, const char *aside, const char *name, const char *tx,
	const char *what)
{
	char parent[BBG_PATH], dst[BBG_PATH];
	const char *slash = strrchr(aside, '/');
	if (!slash || snprintf(parent, sizeof parent, "%.*s", (int)(slash - aside), aside) >= (int)sizeof parent)
		return BBG_FAILED;
	bbfs_rc rc = bbg_mkdir_group(parent);
	if (rc == BBFS_OK) rc = bbg_mkdir_ok(aside);
	for (unsigned k = 0; rc == BBFS_OK && k < 100; k++) {
		if (snprintf(dst, sizeof dst, k ? "%s/%s-%s-%s-%u" : "%s/%s-%s-%s", aside, name, tx, what, k) >= (int)sizeof dst)
			return BBG_FAILED;
		rc = bbg_dir_rename(dir, rel, dst);
		if (rc == BBFS_EXISTS) { rc = BBFS_OK; continue; }
		if (rc != BBFS_OK) return res(rc);
		return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
	}
	return rc == BBFS_OK ? BBG_FAILED : res(rc);
}

static bbg_result step(const bbg_dir *dir, const char *name, const char *aside, bool *again)
{
	file_scan s = {.name = name};
	*again = false;
	bbfs_rc rc = bbg_dir_list(dir, NULL, file_visit, &s);
	if (rc == BBFS_ABSENT) return BBG_ABSENT;
	if (rc != BBFS_OK) return res(rc);
	if (s.overflow || s.nold > 1) return BBG_HOLD;
	bbfs_rc fr = bbg_dir_stat(dir, name, NULL);
	if (fr != BBFS_OK && fr != BBFS_ABSENT) return res(fr);
	if (s.nold == 1) {
		const staged *o = &s.old[0];
		if (fr == BBFS_OK) {                                    /* installed: verify, then the pre-image leaves */
			rc = matches(dir, name, o->crc, o->fnv);
			uint64_t s1, s2, h1, h2;
			uint32_t c1, c2;
			if (rc == BBFS_BAD && bbg_dir_hash(dir, name, &s1, &c1, &h1) == BBFS_OK &&
			    bbg_dir_hash(dir, o->rel, &s2, &c2, &h2) == BBFS_OK && s1 == s2 && c1 == c2 && h1 == h2) {
				/* the commit rename was cut and left both names: the current name still holds the pre-image's bytes;
				 * with this transaction's verified stage there, it is set aside and the stage installs next */
				for (unsigned i = 0; i < s.nstage; i++)
					if (!strcmp(s.stage[i].tx, o->tx) && matches(dir, s.stage[i].rel, o->crc, o->fnv) == BBFS_OK) {
						*again = true;
						return put_aside(dir, name, aside, name, o->tx, "twin");
					}
			}
			if (rc != BBFS_OK) return res(rc);
			*again = true;
			return put_aside(dir, o->rel, aside, name, o->tx, "replaced");
		}
		for (unsigned i = 0; i < s.nstage; i++) {               /* committed, not installed */
			if (strcmp(s.stage[i].tx, o->tx)) continue;
			rc = matches(dir, s.stage[i].rel, o->crc, o->fnv);
			if (rc != BBFS_OK) return res(rc);
			rc = bbg_dir_rename_child(dir, s.stage[i].rel, name);
			if (rc != BBFS_OK) return res(rc);
			*again = true;
			return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
		}
		return BBG_HOLD;                                         /* a pre-image alone: outside the model */
	}
	if (fr == BBFS_OK) {                                        /* stages never committed */
		if (!s.nstage) return BBG_OK;
		*again = true;
		return put_aside(dir, s.stage[0].rel, aside, name, s.stage[0].tx, "unused");
	}
	unsigned good = MAX_STAGES, goods = 0;                      /* no file: a complete stage is a first publication */
	for (unsigned i = 0; i < s.nstage; i++) {
		rc = matches(dir, s.stage[i].rel, s.stage[i].crc, s.stage[i].fnv);
		if (rc == BBFS_OK) { good = i; goods++; }
		else if (rc != BBFS_BAD) return res(rc);
	}
	if (goods > 1) return BBG_HOLD;
	*again = s.nstage > 0;
	if (goods == 1) {
		rc = bbg_dir_rename_child(dir, s.stage[good].rel, name);
		if (rc != BBFS_OK) return res(rc);
		return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
	}
	if (s.nstage) return put_aside(dir, s.stage[0].rel, aside, name, s.stage[0].tx, "torn");
	return BBG_ABSENT;
}

bbg_result bbg_recover_file(const bbg_dir *dir, const char *name, const char *aside)
{
	if (!dir || !name || !aside || !*name || strchr(name, '/')) return BBG_FAILED;
	if (dir->state == BBG_DIR_FOREIGN) return BBG_FOREIGN;     /* another game's folder: nothing in it is touched */
	if (dir->state == BBG_DIR_UNKNOWN) return BBG_UNKNOWN;
	if (!bbg_ensure_boot()) return BBG_UNKNOWN;
	for (unsigned i = 0; i < STEPS; i++) {
		bool again;
		bbg_result r = step(dir, name, aside, &again);
		if (!again || (r != BBG_OK && r != BBG_ABSENT)) return r;
	}
	return BBG_HOLD;
}

/* The new bytes under their stage name (leaf), fenced; nothing is published yet. Every allocation of a replacement
 * is here: bbg_install_file only renames. */
static bbg_result stage_file(const bbg_dir *dir, const char *name, const char *src, const void *data, size_t len,
	char *leaf)
{
	uint32_t crc;
	uint64_t fnv, size = len;
	char tx[BBG_OWNER], stage[BBG_PATH];
	if (!src) bbg_hash_mem(data, len, &crc, &fnv);
	else {
		bbfs_rc hr = bbg_hash(src, &size, &crc, &fnv);
		if (hr != BBFS_OK) return hr == BBFS_ABSENT ? BBG_CHANGED : res(hr);
	}
	bbg_hex64(bbg_new_id(), tx);
	if (snprintf(leaf, BBG_REL, "%s.n-%s-%08x-%016llx", name, tx, (unsigned)crc, (unsigned long long)fnv) >= BBG_REL ||
	    !bbg_dir_child(dir, leaf, stage))
		return BBG_FAILED;
	uint64_t s; uint32_t c; uint64_t h;
	bbfs_rc rc = bbg_put(stage, src, data, len, &s, &c, &h);
	if (rc == BBFS_OK && (s != size || c != crc || h != fnv)) return BBG_CHANGED;   /* the stage is parked later */
	if (rc != BBFS_OK) return res(rc == BBFS_EXISTS ? BBFS_ERR : rc);
	return bbg_fence() ? BBG_OK : BBG_UNKNOWN;
}
bbg_result bbg_stage_file(const bbg_dir *dir, const char *name, const void *data, size_t len, char *leaf)
{
	return stage_file(dir, name, NULL, data, len, leaf);
}

/* The commit of a staged replacement: the current file becomes the pre-image, the stage the file. Published once the
 * second rename is fenced: parking the pre-image after that is clean-up (finished by the next recovery), so its
 * failure never turns a published replacement into a failed one. */
bbg_result bbg_install_file(const bbg_dir *dir, const char *name, const char *leaf, const char *aside)
{
	char oleaf[BBG_REL];
	snprintf(oleaf, sizeof oleaf, "%s", leaf);
	oleaf[strlen(name) + 1] = 'o';
	bbfs_rc rc = bbg_dir_stat(dir, name, NULL);
	if (rc != BBFS_OK && rc != BBFS_ABSENT) return res(rc);
	if (rc == BBFS_OK) {                                        /* the commit: the current file becomes the pre-image */
		if ((rc = bbg_dir_rename_child(dir, name, oleaf)) != BBFS_OK) return res(rc);
		if (!bbg_fence()) return BBG_UNKNOWN;
	}
	if ((rc = bbg_dir_rename_child(dir, leaf, name)) != BBFS_OK) return res(rc);
	if (!bbg_fence()) return BBG_UNKNOWN;
	(void)bbg_recover_file(dir, name, aside);
	return BBG_OK;
}

static bbg_result replace(const bbg_dir *dir, const char *name, const char *src, const void *data, size_t len,
	const char *aside)
{
	char leaf[BBG_REL];
	bbg_result r = bbg_recover_file(dir, name, aside);
	if (r == BBG_OK || r == BBG_ABSENT) r = stage_file(dir, name, src, data, len, leaf);
	return r == BBG_OK ? bbg_install_file(dir, name, leaf, aside) : r;
}
bbg_result bbg_replace_file(const bbg_dir *dir, const char *name, const void *data, size_t len, const char *aside)
{
	return replace(dir, name, NULL, data, len, aside);
}

bbg_result bbg_replace_file_from(const bbg_dir *dir, const char *name, const char *src, const char *aside)
{
	return src ? replace(dir, name, src, NULL, 0, aside) : BBG_FAILED;
}
#endif
