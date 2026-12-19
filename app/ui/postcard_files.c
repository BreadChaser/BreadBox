#include "bb_progress_build.h"
#include "postcard_files.h"
#include "bb_save.h"
#include "bb_slots.h"
#if BB_PROGRESS_PATHS
#include "bb_paths.h"
#endif
#include "cold_code.h"
#include <dirent.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

#ifndef BB_RESIDENT_MODULE_BUILD
/* One directory pass avoids a scan of the SD folder for each slot. A failed or
 * partial listing tells the save service to check the names individually.
 * Numbered slots treat temporary files as occupied. For system slots, the
 * save service checks whether a temporary file is a usable recovery copy. */
BB_MENU_CODE bool bb_slot_token_equal(const bb_slot_token *a,const bb_slot_token *b)
{
 return a && b && a->kind!=BB_SLOT_TOKEN_NONE && a->kind==b->kind && (a->kind==BB_SLOT_TOKEN_EMPTY ||
  (a->source==b->source && a->present==b->present && a->crc==b->crc && a->version==b->version && a->bytes==b->bytes));
}

BB_MENU_CODE bool postcard_scan_shared_slots(const char *state_base, uint32_t *present, uint32_t *recovery)
{
#if BB_PROGRESS_PATHS
	return bbp_scan_state_slots(state_base, present, recovery);
#else
	const char *slash = strrchr(state_base, '/');
	const char *base = slash ? slash + 1 : state_base;
	size_t base_len = strlen(base);
	char dir[SAFE_PATH_CAP];
	int len = snprintf(dir, sizeof(dir), "%.*s", slash ? (int)(slash - state_base) : 1,
		slash ? state_base : ".");
	if (len < 0 || (size_t)len >= sizeof(dir)) return false;
	DIR *d = safe_read_cancelled(NULL) ? NULL : opendir(dir);
	if (!d) return false;

	*present = *recovery = 0;
	struct dirent *entry;
	for (errno = 0; !safe_read_cancelled(NULL) && (entry = readdir(d)); errno = 0) {
		const char *name = entry->d_name;
		if (strncasecmp(name, base, base_len) ||
		    strncasecmp(name + base_len, ".state", sizeof(".state") - 1)) continue;
		const char *digits = name + base_len + sizeof(".state") - 1;
		size_t digits_len = strspn(digits, "0123456789");
		if (!digits_len || digits_len > 2 || (digits_len > 1 && digits[0] == '0')) continue;
		const char *suffix = digits + digits_len;
		if (*suffix && strcasecmp(suffix, ".bak") && strcasecmp(suffix, ".tmp")) continue;
		unsigned slot = (unsigned)atoi(digits);
		if (slot > BB_SLOT_LAST) continue;
		if (bb_slot_card((int)slot) < 0 && !strcasecmp(suffix, ".tmp")) *recovery |= 1u << slot;
		else *present |= 1u << slot;
	}
	bool ok = errno == 0 && !safe_read_cancelled(NULL);
	closedir(d);
	return ok;
#endif
}

bool postcard_present(const char *path)
{
	unsigned present;
	return safe_candidates(path, &present) != SAFE_NAME_ABSENT;
}

#endif /* !BB_RESIDENT_MODULE_BUILD */

#if !defined(BB_USE_FOLDERS_MODULE) || !BB_NEW_GAME_FOLDERS
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#define TOSS_RECOVERY_SECTION(name)
#else
#define TOSS_RECOVERY_SECTION(name) __attribute__((section(".bb_menu.text." name)))
#endif

BB_MENU_CODE uint32_t postcard_slots_present(const char *base,bool (*exists)(unsigned))
{
 uint32_t present,recovery;
#ifdef BB_RESIDENT_MODULE_BUILD
 bool listed=bbp_scan_state_slots(base,&present,&recovery);
#else
 bool listed=postcard_scan_shared_slots(base,&present,&recovery);
#endif
 if(!listed) {
  present=0;
  recovery=(1u<<(BB_SLOT_LAST+1))-1u;
 }
 for(unsigned slot=0;slot<=BB_SLOT_LAST;slot++)
  if((recovery & ~present & (1u<<slot)) && exists(slot))present|=1u<<slot;
 return present;
}

BB_MENU_CODE bool postcard_archive_continue(const char *path,const char *key,const char *magic,
 uint32_t (*saved)(const char *,const char *),hist_kind_t (*prior)(const char *,time_t *),hist_kind_t kind,
 const safe_format_t *keep_live,const postcard_metadata *meta)
{
 if(keep_live) {
  /* A postcard start keeps the live files in place until the next normal
   * Continue write, and publishes the previous Continue in Earlier saves. */
  if(history_archive_pending(key))return false;
  postcard_result r=postcard_archive(path,keep_live,key,".state10",kind,meta,false).result;
  return r==POSTCARD_KEPT || r==POSTCARD_MISSING;
 }
 char bak[SAFE_PATH_CAP],tmp[SAFE_PATH_CAP],thm[544],stamp[544];
 if(!safe_candidate_path(bak,path,SAFE_BACKUP) || !safe_candidate_path(tmp,path,SAFE_TEMP))return false;
 snprintf(thm,sizeof(thm),"%s.thm",path);snprintf(stamp,sizeof(stamp),"%s.time",path);
 char picture[544];snprintf(picture,sizeof picture,"%s.thm.bak",path);
 time_t before;hist_kind_t cause=prior(bak,&before);
 const hist_copy copies[]={{bak,picture,cause,before},
  {tmp,NULL,HIST_EXIT,saved(tmp,magic)},{path,thm,kind,saved(path,magic)}};
 bool ok=history_adopt_copies(key,".state10",copies,3,NULL);
 if(ok)safe_remove(stamp);
 return ok;
}

/* Raw history and rollback copies must fit even after the core used the heap.
 * Verify the entire staging file before making it visible. */
static bool copy_bytes(const char *source, const char *target, bool exclusive, long *size)
{
	long bytes;
	*size = -1;
	safe_name_t name = safe_name(source, &bytes);
	if (name == SAFE_NAME_ABSENT) return true;
	if (name != SAFE_NAME_PRESENT || bytes < 0) return false;
	safe_name_t target_state = safe_name(target, NULL);
	if (target_state == SAFE_NAME_UNREADABLE || (exclusive && target_state == SAFE_NAME_PRESENT)) return false;
	char stage[SAFE_PATH_CAP];
	int n = snprintf(stage, sizeof(stage), "%s.pcopy", target);
	if (n < 0 || n >= (int)sizeof(stage)) return false;
	bool ok = safe_copy_stage(source, stage, (size_t)bytes) &&
		((!exclusive && target_state == SAFE_NAME_ABSENT) ||
		 safe_name(target, NULL) == SAFE_NAME_ABSENT || (!exclusive && safe_park(target))) &&
		!rename(stage, target);
	if (!ok) unlink(stage);
	if (ok) *size = bytes;
	return ok;
}

static bool choose_sidecar(char source[SAFE_PATH_CAP], const char *path, safe_source_t from,
	const char *suffix, const postcard_metadata *meta, const void *state, time_t *saved)
{
	char base[SAFE_PATH_CAP];
	if (snprintf(base, sizeof(base), "%s%s", path, suffix) >= (int)sizeof(base)) return false;
	if (!state || !meta || !meta->sidecar_matches) {
		if (!safe_candidate_path(source, base, from)) return false;
		safe_name_t at = safe_name(source, NULL);
		if (at == SAFE_NAME_ABSENT) source[0] = 0;
		return at != SAFE_NAME_UNREADABLE;
	}
	/* A save and its companions are published separately. Prefer the same
	 * recovery name directly before statting all three candidates. */
	unsigned present = 1u << from;
	bool scanned = false;
	for (; present; ) {
		unsigned candidate = (unsigned)__builtin_ctz(present);
		present &= ~(1u << candidate);
		if (!safe_candidate_path(source, base, (safe_source_t)candidate)) return false;
		FILE *file = fopen(source, "rb");
		if (!file) {
			if (scanned || errno != ENOENT) return false;
		} else {
			time_t date = 0;
			safe_name_t match = meta->sidecar_matches(state, suffix, file, &date);
			if (fclose(file) || match == SAFE_NAME_UNREADABLE) return false;
			if (match == SAFE_NAME_PRESENT) {
				if (date && !*saved) *saved = date;
				return true;
			}
		}
		if (!scanned) {
			scanned = true;
			if (safe_candidates(base, &present) == SAFE_NAME_UNREADABLE) return false;
			present &= ~(1u << from);
		}
	}
	source[0] = 0;
	return true;
}

static bool keep_sidecar(const char *source, const hist_entry_t *entry,
	const char *suffix, bool *copied)
{
	*copied = false;
	if (!*source) return true;
	char target[sizeof(entry->path) + 8];
	snprintf(target, sizeof(target), "%s%s", entry->path, suffix);
	long size;
	bool ok = copy_bytes(source, target, false, &size);
	*copied = ok && size >= 0;
	return *copied;
}

/* Journal bits for the state candidates and their companions. The first three
 * indices are safe_source_t. Do not reorder this list: it is stored on disk. */
static const char *const extra[] = {
	".rep", ".thm", ".thm.bak", ".thm.tmp", ".thm.rep", ".time", ".time.bak", ".time.tmp", ".time.rep"
};
static bool candidate_name(char name[SAFE_PATH_CAP], const char *path, unsigned index)
{
	if (index <= SAFE_TEMP) return safe_candidate_path(name, path, (safe_source_t)index);
	int n = snprintf(name, SAFE_PATH_CAP, "%s%s", path, extra[index - SAFE_TEMP - 1]);
	return n >= 0 && n < SAFE_PATH_CAP;
}
static bool preflight(const char *path, unsigned *present, safe_source_t chosen)
{
	for (unsigned i = SAFE_CURRENT; i <= SAFE_TEMP + sizeof(extra) / sizeof(*extra); i++) {
		char name[SAFE_PATH_CAP];
		if (i == chosen || (i <= SAFE_TEMP && !(*present & (1u << i)))) continue;
		if (!candidate_name(name, path, i)) return false;
		if (i > SAFE_TEMP) {
			safe_name_t at = safe_name(name, NULL);
			if (at == SAFE_NAME_ABSENT) continue;
			if (at != SAFE_NAME_PRESENT) return false;
			*present |= 1u << i;
		}
		if (safe_read_candidate(name) != SAFE_NAME_PRESENT) return false;
	}
	return true;
}

/* A private directory owns the stages. Its synced manifest binds the bit mask
 * to this slot and to the already verified Undo entry. Prepared journals
 * roll back. Publishing the same manifest as "committed" is the commit point,
 * after all visible names are gone and before any stage is destroyed. */
#define TOSS_OPT BB_MENU_CODE __attribute__((optimize("Os"), noinline))
#define TOSS_BITS ((1u << (SAFE_TEMP + 1 + sizeof(extra) / sizeof(*extra))) - 1)

typedef struct {
 uint32_t magic, present, selected, bytes;
 char slot[256];
 char archive[sizeof(((hist_entry_t *)0)->path)];
} toss_journal;

enum { TOSS_MAGIC = 0x31544242 };   /* BBT1 on disk */
static const char toss_suffix[] BB_MENU_CONST = ".toss-journal";

static TOSS_OPT const char *basename_of(const char *path)
{
 const char *slash = strrchr(path, '/');
 return slash ? slash + 1 : path;
}

static TOSS_OPT bool journal_paths(const char *path, char dir[SAFE_PATH_CAP],
 char prepared[SAFE_PATH_CAP], char committed[SAFE_PATH_CAP])
{
 return snprintf(dir, SAFE_PATH_CAP, "%s%s", path, toss_suffix) < SAFE_PATH_CAP &&
  snprintf(prepared, SAFE_PATH_CAP, "%s/prepared", dir) < SAFE_PATH_CAP &&
  snprintf(committed, SAFE_PATH_CAP, "%s/committed", dir) < SAFE_PATH_CAP;
}

static TOSS_OPT bool journal_read(const char *path, const char *slot, toss_journal *j)
{
 FILE *f = fopen(path, "rb");
 if (!f) return false;
 bool ok = fread(j, sizeof(*j), 1, f) == 1 && fgetc(f) == EOF && !ferror(f);
 if (fclose(f) || !ok) return false;
 return j->magic == TOSS_MAGIC && j->selected <= SAFE_TEMP &&
  (j->present & (1u << j->selected)) && !(j->present & ~TOSS_BITS) &&
  memchr(j->slot, 0, sizeof(j->slot)) && !strcmp(slot, j->slot) &&
  memchr(j->archive, 0, sizeof(j->archive)) && j->archive[0];
}

static TOSS_OPT bool journal_write(const char *path, const toss_journal *j)
{
 FILE *f = fopen(path, "wb");
 if (!f) return false;
 bool ok = fwrite(j, sizeof(*j), 1, f) == 1 && !fflush(f) && !fsync(fileno(f));
 return fclose(f) == 0 && ok;
}

static TOSS_OPT bool sync_backup(const char *path)
{
 FILE *f = fopen(path, "r+b");
 if (!f) return false;
 bool ok = fsync(fileno(f)) == 0;
 return fclose(f) == 0 && ok;
}

static TOSS_OPT bool stage_path(char stage[SAFE_PATH_CAP], const char *dir, unsigned index)
{
 return snprintf(stage, SAFE_PATH_CAP, "%s/%u", dir, index) < SAFE_PATH_CAP;
}

/* Leave a journal intact over an I/O error or destination collision. Recovery
 * may retry it, but never overwrites an original name that has been reused. */
static TOSS_OPT bool finish_journal(const char *path, const char *dir, const char *marker,
 const toss_journal *j, bool committed, postcard_change *change
 )
{
 if (committed) {
  long bytes;
  safe_name_t arch = safe_name(j->archive, &bytes);
  if (arch != SAFE_NAME_PRESENT || bytes != (long)j->bytes) {
   return false;
  }
  if (!change) {
   char stage[SAFE_PATH_CAP];
   if (!stage_path(stage, dir, j->selected)) return false;
   safe_name_t copy = safe_name(stage, NULL);
   if (copy != SAFE_NAME_ABSENT && (copy != SAFE_NAME_PRESENT ||
       !safe_compare_files(stage, j->archive, j->bytes))) {
    return false;
   }
  }
 }
 unsigned selected = 1u << j->selected;
 bool ok = true;
 for (unsigned remaining = j->present; remaining;) {
  unsigned earlier = remaining & ~selected;
  unsigned bit = earlier ? earlier & -earlier : selected;
  remaining &= ~bit;
  unsigned index = (unsigned)__builtin_ctz(bit);
  char source[SAFE_PATH_CAP], stage[SAFE_PATH_CAP];
  if (!stage_path(stage, dir, index)) return false;
  struct stat st;
  int found = lstat(stage, &st);
  if (found && errno == ENOENT) continue;
  if (!found && S_ISREG(st.st_mode) && (committed ? (ok && unlink(stage) == 0) :
    (candidate_name(source, path, index) && safe_name(source, NULL) == SAFE_NAME_ABSENT &&
     rename(stage, source) == 0))) {
   if (change && !committed) change->restored |= bit;
  } else {
   if (change) change->retained |= bit;
   ok = false;
  }
 }
 if (!ok || unlink(marker)) return false;
 (void)rmdir(dir);   /* an extra file is never ours; leave it where it is */
 return true;
}

/* A cut before publication can leave an inert scratch directory. Use the
 * SD archive's mkdir directly and skip occupied names without touching them. */
static TOSS_OPT bool journal_scratch(const char *dir, char init[SAFE_PATH_CAP])
{
 for (unsigned i = 0; i < 100; ++i) {
  int n = snprintf(init, SAFE_PATH_CAP, "%s.init%u", dir, i);
  if (n < 0 || (size_t)n + sizeof("/prepared") > SAFE_PATH_CAP) return false;
  if (!mkdir(init, 0777)) return true;
  if (errno != EEXIST) return false;
 }
 return false;
}

static TOSS_OPT postcard_result remove_candidates(const char *path, unsigned present, safe_source_t chosen,
 postcard_change *change, const void *data, bool stamped)
{
 char dir[SAFE_PATH_CAP], prepared[SAFE_PATH_CAP], committed[SAFE_PATH_CAP];
 char source[SAFE_PATH_CAP], stage[SAFE_PATH_CAP], init[SAFE_PATH_CAP], init_marker[SAFE_PATH_CAP];
 const char *archived = change->entry.path, *slot = basename_of(path);
 toss_journal j = { .magic = TOSS_MAGIC, .present = present, .selected = chosen, .bytes = (uint32_t)change->entry.size };
 if (strlen(slot) >= sizeof(j.slot) || !journal_paths(path, dir, prepared, committed)) return POSTCARD_ARCHIVE_FAILED;
 strcpy(j.slot, slot);
 strcpy(j.archive, archived);
 if (change->entry.thumb) {
  snprintf(source, sizeof(source), "%s.thm", archived);
  if (!sync_backup(source)) return POSTCARD_ARCHIVE_FAILED;
 }
 if (stamped) {
  snprintf(source, sizeof(source), "%s.time", archived);
  if (!sync_backup(source)) return POSTCARD_ARCHIVE_FAILED;
 }
 if (!sync_backup(archived)) return POSTCARD_ARCHIVE_FAILED;
 safe_name_t existing = safe_name(dir, NULL);
 /* A cut between removing the manifest and removing its directory leaves an
  * empty name. rmdir never removes files from a live or foreign journal. */
 if ((existing != SAFE_NAME_ABSENT && (existing != SAFE_NAME_PRESENT || rmdir(dir))) ||
     !journal_scratch(dir, init)) return POSTCARD_ARCHIVE_FAILED;
 /* Publish a complete pending journal in one rename. A power cut during
  * creation leaves only an inert scratch directory and no moved files. */
 strcpy(init_marker, init);
 strcat(init_marker, "/prepared");
 if (!journal_write(init_marker, &j) || safe_name(dir, NULL) != SAFE_NAME_ABSENT || rename(init, dir)) {
  (void)unlink(init_marker);
  (void)rmdir(init);
  return POSTCARD_ARCHIVE_FAILED;
 }
 postcard_result result = POSTCARD_REMOVE_FAILED;
 unsigned selected = 1u << chosen;
 for (unsigned remaining = present; remaining;) {
  unsigned earlier = remaining & ~selected;
  unsigned bit = earlier ? earlier & -earlier : selected;
  unsigned index = (unsigned)__builtin_ctz(bit);
  if (!candidate_name(source, path, index) || !stage_path(stage, dir, index) ||
      safe_name(stage, NULL) != SAFE_NAME_ABSENT || rename(source, stage)) {
   change->failed = bit;
   goto rollback;
  }
  remaining &= ~bit;
  change->staged |= bit;
  change->removed |= bit;
 }
 unsigned visible;
 if ((data ? !safe_verify(stage, data, j.bytes) : !safe_compare_files(stage, archived, j.bytes)) ||
     safe_candidates(path, &visible) != SAFE_NAME_ABSENT) {
  result = POSTCARD_STALE;
  goto rollback;
 }
 if (rename(prepared, committed)) goto rollback;
 if (sync_backup(committed)) (void)finish_journal(path, dir, committed, &j, true, change);
 return POSTCARD_KEPT;
rollback:
 /* If the card reported an ambiguous commit error, leave the journal for
  * startup rather than undoing a commit that may already be visible. */
 if (safe_name(committed, NULL) == SAFE_NAME_ABSENT)
  (void)finish_journal(path, dir, prepared, &j, false, change);
 return result;
}

static postcard_change archive(const char *path, const safe_format_t *fmt, const char *group,
	const char *ext, hist_kind_t kind, const postcard_metadata *meta, bool remove_slot, bool only_unverified,
	const void *expected)
{
	postcard_change change = {.result = POSTCARD_READ_FAILED};
	unsigned present;
	safe_name_t names = safe_candidates(path, &present);
	if (names == SAFE_NAME_ABSENT) {
		if (expected && meta && meta->matches && !meta->matches(NULL, NULL, 0, SAFE_NONE, 0, expected))
			change.result = POSTCARD_STALE;
		else
			change.result = POSTCARD_MISSING;
	}
	if (names != SAFE_NAME_PRESENT) return change;
	safe_source_t selected = SAFE_NONE;
	void *data = NULL;
	size_t verified_bytes = 0;
	for (safe_source_t from = SAFE_CURRENT; from <= SAFE_TEMP && !data; from++) {
		if (!(present & (1u << from))) continue;
		if (only_unverified && fmt->deep) {
			char name[SAFE_PATH_CAP];
			if (!safe_candidate_path(name, path, from)) return change;
			safe_outcome_t outcome = safe_check_state_copy(name, fmt);
			if (outcome == SAFE_LOADED) {
				if (expected && meta && meta->matches &&
				    !meta->matches(name, NULL, fmt->size, from, present, expected)) {
					change.result = POSTCARD_STALE;
					return change;
				}
				change.result = POSTCARD_KEPT;
				return change;
			}
			if (outcome == SAFE_NO_MEMORY) break;
			if (outcome != SAFE_DAMAGED) return change;
			continue;
		}
		safe_info_t info;
		unsigned skip = ~(1u << from);
		data = safe_load(path, fmt, skip, &info);
		if (info.outcome == SAFE_NO_MEMORY) break;
		if (info.outcome != SAFE_LOADED && info.outcome != SAFE_DAMAGED) return change;
		if (info.weak) { safe_release(data); data = NULL; }
		if (data) { selected = from; verified_bytes = info.bytes; }
	}
	if (data && only_unverified) {
		char name[SAFE_PATH_CAP];
		bool ok = !expected || !meta || !meta->matches ||
			(safe_candidate_path(name, path, selected) &&
			 meta->matches(name, data, verified_bytes, selected, present, expected));
		safe_release(data);
		change.result = ok ? POSTCARD_KEPT : POSTCARD_STALE;
		return change;
	}
	bool unverified = !data;
	/* With no copy verified the first may be the damaged one and a later one the
	 * only good copy (without memory to check them, or an older-format backup this
	 * build cannot verify): keep them all and let the caller report it. Picking the
	 * lowest candidate would archive the damaged one and destroy the rest. */
	if (unverified && (present & (present - 1))) {
		change.result = POSTCARD_ARCHIVE_FAILED;
		return change;
	}
	if (unverified) selected = (safe_source_t)__builtin_ctz(present);
	char source[SAFE_PATH_CAP], stamp[SAFE_PATH_CAP], picture[SAFE_PATH_CAP], history_ext[16];
	if (!safe_candidate_path(source, path, selected)) {
		safe_release(data);
		return change;
	}
	if (expected && meta && meta->matches &&
	    !meta->matches(source, data, verified_bytes, selected, present, expected)) {
		safe_release(data);
		change.result = POSTCARD_STALE;
		return change;
	}
	if (remove_slot && !preflight(path, &present, selected)) {
		safe_release(data);
		return change;
	}
	safe_format_t exact = {.size = verified_bytes};
	time_t date = 0;
	if (!choose_sidecar(stamp, path, selected, ".time", meta, data, &date) ||
	    !choose_sidecar(picture, path, selected, ".thm", meta, data, &date)) {
		safe_release(data);
		return change;
	}
	change.result = POSTCARD_ARCHIVE_FAILED;
	hist_entry_t *entry = &change.entry;
	entry->when = date;
	if (!entry->when && meta && meta->saved) entry->when = meta->saved(source);
	if (!entry->when) entry->when = history_now();
	bool stamped;
	long bytes = (long)exact.size;
	bool reserved = snprintf(history_ext, sizeof(history_ext), "%s%s", ext, unverified ? "u" : "") < (int)sizeof(history_ext) &&
		history_next(group, kind, history_ext, entry->when, entry->path, sizeof(entry->path)) &&
		safe_name(entry->path, NULL) == SAFE_NAME_ABSENT;
	bool kept = reserved && (unverified ? copy_bytes(source, entry->path, true, &bytes) && bytes >= 0 :
		safe_write(entry->path, &exact, data, false) && safe_verify(entry->path, data, exact.size)) &&
		keep_sidecar(picture, entry, ".thm", &entry->thumb) &&
		keep_sidecar(stamp, entry, ".time", &stamped);
	if (!kept) {
		if (reserved && kind == HIST_START) {
			char sidecar[SAFE_PATH_CAP];
			unlink(entry->path);
			if (safe_candidate_path(sidecar,entry->path,SAFE_TEMP)) unlink(sidecar);
			snprintf(sidecar,sizeof(sidecar),"%s.thm",entry->path);unlink(sidecar);
			snprintf(sidecar,sizeof(sidecar),"%s.time",entry->path);unlink(sidecar);
		}
		safe_release(data);
		return change;
	}
	if (unverified && expected && meta && meta->matches &&
	    !meta->matches(entry->path, NULL, 0, selected, present & ((1u << (SAFE_TEMP + 1)) - 1u), expected)) {
		safe_release(data);
		change.result = POSTCARD_STALE;
		return change;
	}
	entry->size = bytes;
	entry->kind = kind;
	snprintf(entry->ext, sizeof(entry->ext), "%s", history_ext);
	history_added(group, entry->path);
	long retained;
	if (safe_name(entry->path, &retained) != SAFE_NAME_PRESENT || retained != bytes) {
		safe_release(data);
		return change;
	}
	change.result = remove_slot
		? remove_candidates(path, present, selected, &change, data, stamped)
		: POSTCARD_KEPT;
	safe_release(data);
	return change;
}

postcard_change postcard_archive(const char *path, const safe_format_t *fmt, const char *group,
	const char *ext, hist_kind_t kind, const postcard_metadata *meta, bool remove_slot)
{
	return archive(path, fmt, group, ext, kind, meta, remove_slot, false, NULL);
}

BB_MENU_CODE postcard_change postcard_archive_expected(const char *path, const safe_format_t *fmt,
	const char *group, const char *ext, hist_kind_t kind, const postcard_metadata *meta, bool remove_slot,
	const void *expected)
{
	return archive(path, fmt, group, ext, kind, meta, remove_slot, false, expected);
}

bool postcard_preserve_unverified(const char *path, const safe_format_t *fmt, const char *group, const char *ext)
{
	postcard_change change = archive(path, fmt, group, ext, HIST_SAVE, NULL, false, true, NULL);
	return change.result == POSTCARD_KEPT || change.result == POSTCARD_MISSING;
}

BB_MENU_CODE postcard_result postcard_preserve_expected(const char *path, const safe_format_t *fmt,
	const char *group, const char *ext, const postcard_metadata *meta, const void *expected)
{
	return archive(path, fmt, group, ext, HIST_SAVE, meta, false, true, expected).result;
}

bool postcard_last_deleted(const char *group, const char *base, const char *slot_prefix,
	hist_entry_t *out, unsigned *slot)
{
	hist_entry_t *entries = malloc(3 * HIST_RING * sizeof(*entries));
	if (!entries) return false;
	int count = history_list(group, false, entries, 3 * HIST_RING);
	bool found = false;
	for (int i = 0; i < count && !found; i++) {
		hist_entry_t *e = &entries[i];
		char expected[16], path[SAFE_PATH_CAP];
		unsigned n, present;
		if (e->kind != HIST_DELETE || strncmp(e->ext, slot_prefix, strlen(slot_prefix)) ||
		    sscanf(e->ext + strlen(slot_prefix), "%u", &n) != 1 || n > 14) continue;
		snprintf(expected, sizeof(expected), "%s%u", slot_prefix, n);
		size_t len = strlen(expected);
#if BB_PROGRESS_PATHS
		if (strncmp(e->ext, expected, len) || (e->ext[len] && strcmp(e->ext + len, "u"))) continue;
		int wrote = bbp_new_state_base(base) && !strcmp(slot_prefix, BBP_STATE_FILE_STEM) ?
			bbp_shared_state_path(path, sizeof path, base, n, "") : snprintf(path, sizeof path, "%s%s", base, expected);
		if (wrote < 0 || wrote >= (int)sizeof path || safe_candidates(path, &present) != SAFE_NAME_ABSENT) continue;
#else
		if ((strncmp(e->ext, expected, len) || (e->ext[len] && strcmp(e->ext + len, "u"))) || snprintf(path, sizeof(path), "%s%s", base, expected) >= (int)sizeof(path) ||
		    safe_candidates(path, &present) != SAFE_NAME_ABSENT) continue;
#endif
		*out = *e;
		*slot = n;
		found = true;
	}
	free(entries);
	return found;
}

static bool restore_sidecar(const char *path, const hist_entry_t *entry, const char *suffix)
{
	char source[sizeof(entry->path) + 8], target[SAFE_PATH_CAP];
	long copied;
	snprintf(source, sizeof(source), "%s%s", entry->path, suffix);
	return snprintf(target, sizeof(target), "%s%s", path, suffix) < (int)sizeof(target) &&
		copy_bytes(source, target, false, &copied);
}

postcard_result postcard_restore(const char *path, const hist_entry_t *entry)
{
	unsigned present;
	safe_name_t names = safe_candidates(path, &present);
	if (names == SAFE_NAME_PRESENT) return POSTCARD_OCCUPIED;
	if (names != SAFE_NAME_ABSENT) return POSTCARD_READ_FAILED;
	if (safe_name(entry->path, NULL) == SAFE_NAME_ABSENT) return POSTCARD_MISSING;
	long bytes;
	bool restored = restore_sidecar(path, entry, ".thm") &&
		restore_sidecar(path, entry, ".time") &&
		copy_bytes(entry->path, path, true, &bytes) && bytes >= 0;
	return restored ? POSTCARD_KEPT : POSTCARD_ARCHIVE_FAILED;
}


/* Only our journal directories are interpreted. Legacy standalone .toss or
 * .pcopy files carry no proof of ownership or commit status and stay intact.
 * Returns false if a journal could not be read or fully settled (blocks writes). */
static __attribute__((optimize("Os"), noinline)) TOSS_RECOVERY_SECTION("sd_recover_journal") bool recover_journal(const char *path
 )
{
 char dir[SAFE_PATH_CAP], prepared[SAFE_PATH_CAP], committed[SAFE_PATH_CAP];
 if (!journal_paths(path, dir, prepared, committed)) return false;
 struct stat st;
 if (lstat(dir, &st)) return errno == ENOENT;
 if (!S_ISDIR(st.st_mode)) return false;
 toss_journal j;
 const char *slot = basename_of(path);
 safe_name_t commit = safe_name(committed, NULL);
 if (commit == SAFE_NAME_UNREADABLE) return false;
 if (commit == SAFE_NAME_PRESENT)
  return journal_read(committed, slot, &j) && finish_journal(path, dir, committed, &j, true, NULL);
 safe_name_t prep = safe_name(prepared, NULL);
 if (prep == SAFE_NAME_UNREADABLE) return false;
 if (prep == SAFE_NAME_PRESENT)
  return journal_read(prepared, slot, &j) && finish_journal(path, dir, prepared, &j, false, NULL);
 return rmdir(dir) == 0 || errno == ENOENT;
}

static __attribute__((optimize("Os"), noinline)) TOSS_RECOVERY_SECTION("sd_recover_toss") bool recover_toss(const char *dir, bool subdirs
 )
{
 DIR *d = opendir(dir);
 if (!d) return errno == ENOENT;
 bool ok = true;
 struct dirent *de;
 for (errno = 0; (de = readdir(d)); errno = 0) {
  const char *name = de->d_name;
  size_t n = strlen(name), suffix = sizeof(toss_suffix) - 1;
  char path[SAFE_PATH_CAP];
  if (!n || name[0] == '.' || n >= 256 + suffix) continue;
  if (n > suffix && !strcmp(name + n - suffix, toss_suffix)) {
   if (snprintf(path, sizeof(path), "%s/%.*s", dir, (int)(n - suffix), name) >= (int)sizeof(path) ||
       !recover_journal(path))
    ok = false;
  } else if (subdirs && !strchr(name, '.') &&
             snprintf(path, sizeof(path), "%s/%s", dir, name) < (int)sizeof(path)) {
   struct stat st;
   if (!lstat(path, &st) && S_ISDIR(st.st_mode) &&
       !recover_toss(path, false))
    ok = false;
  }
 }
 if (errno) ok = false;
 if (closedir(d)) ok = false;
 return ok;
}

static TOSS_OPT bool dir_has_pending_toss(const char *dir)
{
 DIR *d = opendir(dir);
 if (!d) return errno != ENOENT;
 bool pending = false;
 struct dirent *de;
 for (errno = 0; !pending && (de = readdir(d)); errno = 0) {
  const char *name = de->d_name;
  size_t n = strlen(name), suffix = sizeof(toss_suffix) - 1;
  if (n > suffix && name[0] != '.' && !strcmp(name + n - suffix, toss_suffix))
   pending = true;
 }
 if (errno) pending = true;
 if (closedir(d)) pending = true;
 return pending;
}

TOSS_OPT bool postcard_recover_toss_tree(const char *states_root)
{
 return recover_toss(states_root, true);
}

static BB_MENU_CODE __attribute__((optimize("Os"))) bool recover_game_slots(const char *game_folder)
{
 char slot[SAFE_PATH_CAP];
 bool ok = true;
 for (unsigned n = 1; n <= 3; n++) {
  if (snprintf(slot, sizeof slot, "%s/Slot %u", game_folder, n) >= (int)sizeof slot ||
      !recover_toss(slot, false))
   ok = false;
 }
 return ok;
}

BB_MENU_CODE __attribute__((optimize("Os"))) bool postcard_recover_toss_folder(const char *game_folder)
{
 if (!game_folder || !*game_folder) return false;
 return recover_game_slots(game_folder);
}

BB_MENU_CODE __attribute__((optimize("Os"))) bool postcard_has_pending_toss(const char *game_folder)
{
 if (!game_folder || !*game_folder) return true;
 char slot[SAFE_PATH_CAP];
 for (unsigned n = 1; n <= 3; n++) {
  if (snprintf(slot, sizeof slot, "%s/Slot %u", game_folder, n) >= (int)sizeof slot ||
      dir_has_pending_toss(slot))
   return true;
 }
 return false;
}

static BB_MENU_CODE __attribute__((optimize("Os"))) bool valid_game_id_file(const char *owner)
{
 struct stat st;
 if (lstat(owner, &st) || !S_ISREG(st.st_mode)) return false;
 if (st.st_size != 36 && st.st_size != 44) return false;
 unsigned char rec[44];
 size_t len = (size_t)st.st_size;
 if (safe_read_exact(owner, rec, len) != SAFE_NAME_PRESENT) return false;
 unsigned off = (len == 44) ? 8u : 0u;
 if (off && (rec[0] != 'B' || rec[1] != 'B')) return false;
 uint32_t stored = 0;
 memcpy(&stored, rec + off + 32, sizeof stored);
 return stored == crc32(0, rec + off, 32);
}

#if BB_PROGRESS_PATHS
/* Opens only the system folders the new layout owns (BBP_SYSTEM_FOLDERS), never a listing of Saves itself: on FAT
 * that is also the 0.9.5 "saves" folder, and its old files would each cost a look at every boot. */
BB_MENU_CODE __attribute__((optimize("Os"))) bool postcard_recover_toss_saves(const char *saves_root)
{
 static const char systems[] BB_MENU_CONST = BBP_SYSTEM_FOLDERS;
 if (!saves_root || !*saves_root) return false;
 bool ok = true;
 for (const char *name = systems; *name; name += strlen(name) + 1) {
  char sys_dir[SAFE_PATH_CAP];
  struct stat st;
  if (snprintf(sys_dir, sizeof sys_dir, "%s/%s", saves_root, name) >= (int)sizeof sys_dir) { ok = false; continue; }
  DIR *games = opendir(sys_dir);
  if (!games) { if (errno != ENOENT && errno != ENOTDIR) ok = false; continue; }
  struct dirent *game;
  for (errno = 0; (game = readdir(games)); errno = 0) {
   if (!game->d_name[0] || game->d_name[0] == '.') continue;
   char game_dir[SAFE_PATH_CAP], owner[SAFE_PATH_CAP];
   if (snprintf(game_dir, sizeof game_dir, "%s/%s", sys_dir, game->d_name) >= (int)sizeof game_dir ||
       snprintf(owner, sizeof owner, "%s/game.id", game_dir) >= (int)sizeof owner ||
       lstat(game_dir, &st) || !S_ISDIR(st.st_mode) ||
       !valid_game_id_file(owner))
    continue;
   if (!recover_game_slots(game_dir)) ok = false;
  }
  if (errno) ok = false;
  if (closedir(games)) ok = false;
 }
 return ok;
}
#else
/* Builds without folders never call this. Trunk's text stays word for word so their merged strings ("Backups",
 * "%s/game.id"), and with them the whole default executable, stay identical to trunk until folders are the default;
 * delete this branch then. */
BB_MENU_CODE __attribute__((optimize("Os"))) bool postcard_recover_toss_saves(const char *saves_root)
{
 if (!saves_root || !*saves_root) return false;
 DIR *root = opendir(saves_root);
 if (!root) return errno == ENOENT;
 bool ok = true;
 struct dirent *sys;
 for (errno = 0; (sys = readdir(root)); errno = 0) {
  if (!sys->d_name[0] || sys->d_name[0] == '.' || !strcmp(sys->d_name, "Backups")) continue;
  char sys_dir[SAFE_PATH_CAP];
  struct stat st;
  if (snprintf(sys_dir, sizeof sys_dir, "%s/%s", saves_root, sys->d_name) >= (int)sizeof sys_dir ||
      lstat(sys_dir, &st) || !S_ISDIR(st.st_mode))
   continue;
  DIR *games = opendir(sys_dir);
  if (!games) { ok = false; continue; }
  struct dirent *game;
  for (errno = 0; (game = readdir(games)); errno = 0) {
   if (!game->d_name[0] || game->d_name[0] == '.') continue;
   char game_dir[SAFE_PATH_CAP], owner[SAFE_PATH_CAP];
   if (snprintf(game_dir, sizeof game_dir, "%s/%s", sys_dir, game->d_name) >= (int)sizeof game_dir ||
       snprintf(owner, sizeof owner, "%s/game.id", game_dir) >= (int)sizeof owner ||
       lstat(game_dir, &st) || !S_ISDIR(st.st_mode) ||
       !valid_game_id_file(owner))
    continue;
   if (!recover_game_slots(game_dir)) ok = false;
  }
  if (errno) ok = false;
  if (closedir(games)) ok = false;
 }
 if (errno) ok = false;
 if (closedir(root)) ok = false;
 return ok;
}
#endif
#endif /* app without folders or resident folders module */
