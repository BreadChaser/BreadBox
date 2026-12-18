#include "postcard_files.h"
#include "statefile.h"
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static const char *read_fault, *stage_fault;
static bool archive_fault, fail_state_alloc;
static const char *scan_fault;
static DIR *fault_directory;
static unsigned cut_at, mutations;
static enum { NO_COMMIT_CUT, BEFORE_COMMIT, AFTER_COMMIT } commit_cut;
static FILE *writing;
static const char data[] = "the exact bytes of the original postcard";
static bool valid(const void *p,size_t n){return n==sizeof(data) && !memcmp(p,data,n);}
static const safe_format_t format = {.size = sizeof(data)};
void log_printf(const char *text, ...){(void)text;}
FILE *__real_fopen(const char *, const char *);
int __real_fclose(FILE *);
int __real_rename(const char *, const char *);
int __real_remove(const char *);
int __real_mkdir(const char *, mode_t);
int __real_rmdir(const char *);
int __real_fsync(int);
int __real_unlink(const char *);
DIR *__real_opendir(const char *);
struct dirent *__real_readdir(DIR *);
static void cut_after_success(int result)
{
 if (!result && cut_at && ++mutations == cut_at) _exit(91);
}
DIR *__wrap_opendir(const char *path)
{
 DIR *dir = __real_opendir(path);
 if (dir && scan_fault && !strcmp(path, scan_fault)) fault_directory = dir;
 return dir;
}
struct dirent *__wrap_readdir(DIR *dir)
{
 if (dir == fault_directory) {
  fault_directory = NULL;
  scan_fault = NULL;
  errno = EIO;
  return NULL;
 }
 return __real_readdir(dir);
}
FILE *__wrap_fopen(const char *path, const char *mode)
{
 if ((read_fault && !strcmp(path, read_fault) && mode[0] == 'r') ||
     (archive_fault && !strncmp(path, "history/", 8) && mode[0] == 'w')) {
  errno = EIO;
  return NULL;
 }
 FILE *f = __real_fopen(path, mode);
 if (f && mode[0] == 'w' && cut_at) {
  assert(!writing);
  writing = f;
  cut_after_success(0);
 }
 return f;
}
int __wrap_fclose(FILE *f)
{
 bool written = f == writing;
 if (written) writing = NULL;
 int result = __real_fclose(f);
 if (written) cut_after_success(result);
 return result;
}
int __wrap_rename(const char *from, const char *to)
{
 if (stage_fault && !strcmp(from, stage_fault) && strstr(to, ".toss-journal/")) { errno = EIO; return -1; }
 const char *ending = strstr(to, ".toss-journal/committed");
 bool committing = ending && !strcmp(ending, ".toss-journal/committed");
 if (committing && commit_cut == BEFORE_COMMIT) _exit(91);
 int result = __real_rename(from, to);
 if (!result && committing && commit_cut == AFTER_COMMIT) _exit(91);
 cut_after_success(result);
 return result;
}
int __wrap_remove(const char *path)
{
 int result = __real_remove(path);
 cut_after_success(result);
 return result;
}
int __wrap_mkdir(const char *path, mode_t mode)
{
 int result = __real_mkdir(path, mode);
 cut_after_success(result);
 return result;
}
int __wrap_unlink(const char *path)
{
 int result = __real_unlink(path);
 cut_after_success(result);
 return result;
}
int __wrap_rmdir(const char *path)
{
 int result = __real_rmdir(path);
 cut_after_success(result);
 return result;
}
int __wrap_fsync(int fd)
{
 int result = __real_fsync(fd);
 cut_after_success(result);
 return result;
}
void *__real_malloc(size_t);
void *__wrap_malloc(size_t n)
{
 if (fail_state_alloc && n == sizeof(data)) { errno = ENOMEM; return NULL; }
 return __real_malloc(n);
}

static void write_state(const char *path)
{
 FILE *f = fopen(path, "wb");
 assert(f && fwrite(data, 1, sizeof(data), f) == sizeof(data) && !fclose(f));
}

static bool match_legacy(const char *path, const void *buffer, size_t bytes,
                         safe_source_t source, unsigned present, const void *expected)
{
 return path && buffer && bytes == sizeof(data) && !memcmp(buffer, expected, bytes) &&
        source == SAFE_CURRENT && present == (1u << SAFE_CURRENT);
}

static void legacy_round_trip(void)
{
 const char *path = "legacy.state1";
 const safe_format_t legacy = {.size = sizeof(data) + 16, .legacy_size = sizeof(data), .deep = valid};
 const postcard_metadata meta = {.matches = match_legacy};
 write_state(path);
 postcard_change change = postcard_archive_expected(path, &legacy, "legacy", ".state1",
                                                    HIST_DELETE, &meta, true, data);
 assert(change.result == POSTCARD_KEPT && change.entry.size == sizeof(data));
 assert(!postcard_present(path) && safe_verify(change.entry.path, data, sizeof(data)));
 assert(postcard_restore(path, &change.entry) == POSTCARD_KEPT);
 assert(safe_verify(path, data, sizeof(data)));
}

static void round_trip(safe_source_t source, const char *group)
{
 char path[SAFE_PATH_CAP], primary[64];
 snprintf(primary, sizeof(primary), "%s.st0", group);
 assert(safe_candidate_path(path, primary, source));
 write_state(path);
 char times[SAFE_PATH_CAP], state_time[SAFE_PATH_CAP];
 snprintf(state_time,sizeof(state_time),"%s.time",primary);
 assert(safe_candidate_path(times,state_time,source));
 write_state(times);
 time_t when;
 assert(safe_stat(primary, &format, &when));
 safe_info_t info;
 void *loaded = safe_load(primary, &format, 0, &info);
 assert(loaded && info.from == source && !memcmp(loaded, data, sizeof(data)));
 free(loaded);
 read_fault = path;
 assert(postcard_archive(primary, &format, group, ".st0", HIST_DELETE, NULL, true).result == POSTCARD_READ_FAILED);
 read_fault = times;
 assert(postcard_archive(primary, &format, group, ".st0", HIST_DELETE, NULL, true).result == POSTCARD_READ_FAILED);
 read_fault = NULL;
 assert(safe_verify(path, data, sizeof(data)) && safe_verify(times,data,sizeof(data)));
 archive_fault = true;
 assert(postcard_archive(primary, &format, group, ".st0", HIST_DELETE, NULL, true).result == POSTCARD_ARCHIVE_FAILED);
 archive_fault = false;
 assert(safe_verify(path, data, sizeof(data)));
 stage_fault = times;
 assert(postcard_archive(primary,&format,group,".st0",HIST_DELETE,NULL,true).result==POSTCARD_REMOVE_FAILED);
 assert(safe_verify(path,data,sizeof(data)) && safe_verify(times,data,sizeof(data)));
 stage_fault = path;
 postcard_change change = postcard_archive(primary, &format, group, ".st0", HIST_DELETE, NULL, true);
 assert(change.result == POSTCARD_REMOVE_FAILED && change.failed == (1u << source) && change.removed == change.restored);
 stage_fault = NULL;
 assert(safe_verify(path, data, sizeof(data)) && safe_verify(change.entry.path, data, sizeof(data)));
 change = postcard_archive(primary, &format, group, ".st0", HIST_DELETE, NULL, true);
 assert(change.result == POSTCARD_KEPT && (change.removed & (1u << source)) && !change.failed);
 assert(!safe_stat(primary, &format, NULL));
 history_session_begin(false, NULL);
 hist_entry_t entry;
 unsigned slot;
 assert(postcard_last_deleted(group, group, ".st", &entry, &slot) && slot == 0);
 assert(postcard_restore(primary, &entry) == POSTCARD_KEPT && safe_verify(primary, data, sizeof(data)));
 assert(safe_verify(state_time,data,sizeof(data)));
}
static bool ps1_valid(const void *p, size_t size)
{
 return state_check(p, size) == STATE_OK;
}

static void foreign_ps1_postcard(void)
{
 unsigned char previous[256] = "STv4 PCSX";
 state_trailer_t trailer = { .version = 1, .tail = 123, .data_len = 64};
 memcpy(trailer.magic, "PSX3Dsv1", sizeof(trailer.magic));
 memcpy(previous + sizeof(previous) - sizeof(trailer), &trailer, sizeof(trailer));
 assert(state_check(previous,sizeof(previous)) == STATE_VERSION);
 const safe_format_t ps1 = {.size = sizeof(previous), .deep = ps1_valid};
 const safe_format_t raw = {.size = sizeof(previous)};
 assert(safe_write("foreign.st0", &raw, previous, false));
 assert(postcard_present("foreign.st0"));
 postcard_change copy = postcard_archive("foreign.st0", &ps1, "foreign", ".st0", HIST_SAVE, NULL, false);
 assert(copy.result == POSTCARD_KEPT && !strcmp(copy.entry.ext, ".st0u"));
 assert(safe_verify(copy.entry.path, previous, sizeof(previous)));
 unsigned char replacement[sizeof(previous)] = {1};
 assert(safe_write("foreign.st0", &ps1, replacement, true));
 assert(safe_verify("foreign.st0", replacement, sizeof(replacement)));
 assert(safe_verify(copy.entry.path, previous, sizeof(previous)));
 assert(safe_write("foreign.st1", &raw, previous, false));
 assert(postcard_archive("foreign.st1", &ps1, "foreign", ".st1", HIST_DELETE, NULL, true).result == POSTCARD_KEPT);
 hist_entry_t entry;
 unsigned slot;
 assert(postcard_last_deleted("foreign", "foreign", ".st", &entry, &slot) && slot == 1);
 assert(postcard_restore("foreign.st1", &entry) == POSTCARD_KEPT);
 assert(safe_verify("foreign.st1", previous, sizeof(previous)));
}

static void low_memory(void)
{
 write_state("room.st0");
 fail_state_alloc = true;
 postcard_change copy = postcard_archive("room.st0", &format, "room", ".st0", HIST_DELETE, NULL, true);
 fail_state_alloc = false;
 assert(copy.result == POSTCARD_KEPT && !strcmp(copy.entry.ext,".st0u"));
 assert(postcard_restore("room.st0",&copy.entry) == POSTCARD_KEPT);
 assert(safe_verify("room.st0",data,sizeof(data)));
}

/* A primary this build cannot verify beside a backup in an older format it also
 * cannot verify: Delete must refuse and keep both copies. Picking the lowest
 * candidate would archive the damaged primary and destroy the backup, the only
 * copy an older build can still read. */
static void unverified_pair_refused(void)
{
	static const char older[sizeof(data)] = "an older copy this build cannot use";
	const safe_format_t checked = {.size = sizeof(data), .deep = valid};
	char primary[64], backup[64], corrupt[sizeof(data)] = {0};
	assert(snprintf(primary, sizeof(primary), "pair.st0") < (int)sizeof(primary));
	assert(snprintf(backup, sizeof(backup), "pair.st0.bak") < (int)sizeof(backup));
	assert(safe_write(primary, &format, corrupt, false));
	assert(safe_write(backup, &format, older, false));
	history_session_begin(false, NULL);
	postcard_change change = postcard_archive(primary, &checked, "pair", ".st0", HIST_DELETE, NULL, true);
	assert(change.result == POSTCARD_ARCHIVE_FAILED);
	assert(safe_verify(primary, corrupt, sizeof(corrupt)));
	assert(safe_verify(backup, older, sizeof(older)));
	/* With the primary good again the slot tosses normally, backup and all. */
	FILE *f = fopen(primary, "wb");
	assert(f && fwrite(data, 1, sizeof(data), f) == sizeof(data) && !fclose(f));
	history_session_begin(false, NULL);
	change = postcard_archive(primary, &checked, "pair", ".st0", HIST_DELETE, NULL, true);
	assert(change.result == POSTCARD_KEPT && safe_verify(change.entry.path, data, sizeof(data)));
	assert(safe_name(primary, NULL) == SAFE_NAME_ABSENT && safe_name(backup, NULL) == SAFE_NAME_ABSENT);
}

/* A fragmented heap can refuse the verification buffer. The first copy present
 * is then not known to be good: a damaged primary must never replace a good
 * backup in Backups, and the good copies must survive a cut after any step. */
static unsigned low_memory_damaged_primary(const char *ext)
{
 char primary[64], backup[80], temp[80];
 assert(snprintf(primary, sizeof(primary), "low%s", ext) < (int)sizeof(primary));
 snprintf(backup, sizeof(backup), "%s.bak", primary);
 snprintf(temp, sizeof(temp), "%s.tmp", primary);
 const safe_format_t checked = {.size = sizeof(data), .deep = valid};
 char slot_prefix[16];
 snprintf(slot_prefix, sizeof(slot_prefix), "%.*s", (int)strlen(ext) - 1, ext);
 for (unsigned step = 1; step < 128; step++) {
  char fixture[64];
  assert(snprintf(fixture, sizeof(fixture), "low-%s-%u", ext, step) < (int)sizeof(fixture));
  assert(!mkdir(fixture, 0777) && !chdir(fixture));
  history_session_begin(false, NULL);
  char corrupt[sizeof(data)] = {0};
  assert(safe_write(primary, &format, corrupt, false));
  write_state(backup);
  write_state(temp);
  pid_t child = fork();
  assert(child >= 0);
  if (!child) {
   cut_at = step;
   fail_state_alloc = true;
   postcard_result result = postcard_archive(primary, &checked, "low", ext, HIST_DELETE, NULL, true).result;
   _exit(result == POSTCARD_KEPT ? 0 : result == POSTCARD_ARCHIVE_FAILED ? 93 : 92);
  }
  int status;
  assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
  int code = WEXITSTATUS(status);
  assert(code == 0 || code == 91 || code == 93);
  history_session_begin(false, NULL);
  safe_info_t info;
  void *loaded = safe_load(primary, &checked, 0, &info);
  if (loaded) {
   assert(!memcmp(loaded, data, sizeof(data)));
   free(loaded);
  } else {
   hist_entry_t entry;
   unsigned slot;
   assert(postcard_last_deleted("low", "low", slot_prefix, &entry, &slot) && slot == 0);
   assert(postcard_restore(primary, &entry) == POSTCARD_KEPT);
   assert(safe_verify(primary, data, sizeof(data)));   /* Undo brings back the good copy */
  }
  if (code == 93) {   /* refused: nothing was touched */
   assert(safe_verify(backup, data, sizeof(data)) && safe_verify(temp, data, sizeof(data)));
   fail_state_alloc = true;
   assert(!postcard_preserve_unverified(primary, &checked, "low", ext));
   fail_state_alloc = false;
   assert(safe_verify(backup, data, sizeof(data)) && safe_verify(temp, data, sizeof(data)));
   postcard_change change = postcard_archive(primary, &checked, "low", ext, HIST_DELETE, NULL, true);
   assert(change.result == POSTCARD_KEPT && safe_verify(change.entry.path, data, sizeof(data)));
  }
  assert(!chdir(".."));
  if (code != 91) return step - 1;
 }
 assert(!"low-memory delete mutation count exceeded test bound");
 return 0;
}

static void unreadable_history(void)
{
 assert(!mkdir("history/prune", 0777));
 for (unsigned seq = 20; seq < 20 + HIST_RING; seq++) {
  char name[128];
  snprintf(name, sizeof(name), "history/prune/%08u-save-20.st0", seq);
  write_state(name);
 }
 write_state("prune.st0");
 scan_fault = "history/prune";
 postcard_change change = postcard_archive("prune.st0", &format, "prune", ".st0", HIST_DELETE, NULL, true);
 assert(!scan_fault && change.result == POSTCARD_ARCHIVE_FAILED);
 assert(safe_verify("prune.st0", data, sizeof(data)));
 change = postcard_archive("prune.st0", &format, "prune", ".st0", HIST_DELETE, NULL, true);
 assert(change.result == POSTCARD_KEPT && safe_name("prune.st0", NULL) == SAFE_NAME_ABSENT);
 hist_entry_t entry;
 unsigned slot;
 assert(postcard_last_deleted("prune", "prune", ".st", &entry, &slot) && slot == 0);
 assert(postcard_restore("prune.st0", &entry) == POSTCARD_KEPT);
 assert(safe_verify("prune.st0", data, sizeof(data)));
}

static void card_path(char out[128], const char *ext, const char *suffix)
{
 assert(snprintf(out, 128, "cut%s%s", ext, suffix) < 128);
}

static const char alternate[sizeof(data)] = "a different valid backup postcard copy";
static bool valid_either(const void *p, size_t n)
{
 return valid(p, n) || (n == sizeof(alternate) && !memcmp(p, alternate, n));
}

static unsigned power_cuts(const char *ext, bool restore)
{
 static const char picture[] = "the selected backup's picture";
 static const char date[] = "the selected backup's date";
 char primary[128], backup[128], thm[128], time[128], then_thm[128], then_time[128];
 card_path(primary, ext, "");
 card_path(backup, ext, ".bak");
 card_path(thm, ext, ".thm");
 card_path(time, ext, ".time");
 card_path(then_thm, ext, ".thm.bak");
 card_path(then_time, ext, ".time.bak");
 const safe_format_t checked = {.size = sizeof(data), .deep = valid_either};
 const safe_format_t image = {.size = sizeof(picture)}, stamp = {.size = sizeof(date)};
 const char *system = !strcmp(ext, ".st0") ? "ps1" : !strcmp(ext, ".state0") ? "gba" : "gb";
 for (unsigned step = 1; step < 128; step++) {
  char fixture[128];
  assert(snprintf(fixture, sizeof(fixture), "cut-%s-%u-%u", ext, restore, step) < (int)sizeof(fixture));
  assert(!mkdir(fixture, 0777) && !chdir(fixture));
  assert(!mkdir("states", 0777));
  if (strcmp(system, "ps1")) assert(!chdir("states") && !mkdir(system, 0777) && !chdir(system));
  else assert(!chdir("states"));
  history_session_begin(false, NULL);
  write_state(primary);
  assert(safe_write(backup, &format, alternate, false));
  assert(safe_write(thm, &image, picture, false) && safe_write(time, &stamp, date, false));
  assert(safe_write(then_thm, &image, picture, false) && safe_write(then_time, &stamp, date, false));
  hist_entry_t entry;
  unsigned slot;
  char slot_prefix[16];
  assert(snprintf(slot_prefix, sizeof(slot_prefix), "%.*s", (int)strlen(ext) - 1, ext) < (int)sizeof(slot_prefix));
  if (restore) {
   assert(postcard_archive(primary, &checked, "cut", ext, HIST_DELETE, NULL, true).result == POSTCARD_KEPT);
   assert(postcard_last_deleted("cut", "cut", slot_prefix, &entry, &slot) && slot == (unsigned)(ext[strlen(ext) - 1] - '0'));
  }
  pid_t child = fork();
  assert(child >= 0);
  if (!child) {
   cut_at = step;
   postcard_result result = restore ? postcard_restore(primary, &entry) :
    postcard_archive(primary, &checked, "cut", ext, HIST_DELETE, NULL, true).result;
   _exit(result == POSTCARD_KEPT ? 0 : 92);
  }
  int status;
  assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
  int code = WEXITSTATUS(status);
  assert(code == 0 || code == 91);
  history_session_begin(false, NULL);
  bool kept = false;
  if (!restore) {
   char pending[192];
   assert(snprintf(pending, sizeof(pending), "%s.toss-journal/prepared", primary) < (int)sizeof(pending));
   kept = postcard_present(primary) || safe_name(pending, NULL) == SAFE_NAME_PRESENT;
   char foreign[192];
   assert(snprintf(foreign, sizeof(foreign), "%s.thm.toss.pcopy", primary) < (int)sizeof(foreign));
   write_state(foreign);
   postcard_recover_toss_tree(".");
   postcard_recover_toss_tree(".");
   assert(safe_verify(foreign, data, sizeof(data)));
   assert(postcard_present(primary) == kept);
   if (kept) {
    assert(safe_verify(primary, data, sizeof(data)));
    assert(safe_verify(backup, alternate, sizeof(alternate)));
    assert(safe_verify(then_thm, picture, sizeof(picture)) && safe_verify(then_time, date, sizeof(date)));
    /* The interrupted attempt can be run again, including after a cut during manifest creation. */
    postcard_result retried = postcard_archive(primary, &checked, "cut", ext, HIST_DELETE, NULL, true).result;
    if (retried != POSTCARD_KEPT) fprintf(stderr, "%s cut %u retry: %d\n", ext, step, retried);
    assert(retried == POSTCARD_KEPT);
   } else assert(!postcard_present(primary) && safe_name(backup, NULL) == SAFE_NAME_ABSENT);
  }
  if (!postcard_present(primary)) {
   assert(postcard_last_deleted("cut", "cut", slot_prefix, &entry, &slot) && slot == (unsigned)(ext[strlen(ext) - 1] - '0'));
   assert(postcard_restore(primary, &entry) == POSTCARD_KEPT);
  }
  assert(safe_verify(primary, data, sizeof(data)));
  assert(safe_verify(thm, picture, sizeof(picture)));
  assert(safe_verify(time, date, sizeof(date)));
  if (!restore) {
   /* Undo after a committed cut must leave a slot that can be tossed again. */
   postcard_result again = postcard_archive(primary, &checked, "cut", ext, HIST_DELETE, NULL, true).result;
   if (again != POSTCARD_KEPT) fprintf(stderr, "%s cut %u re-toss after Undo: %d\n", ext, step, again);
   assert(again == POSTCARD_KEPT);
  }
  assert(!chdir(strcmp(system, "ps1") ? "../../.." : "../.."));
  if (!code) return step - 1;
 }
 assert(!"postcard transaction mutation count exceeded test bound");
 return 0;
}

static void recovery_power_cuts(bool committed, bool foreign)
{
 const char *path = "states/cut.st0";
 const char *unknown = "states/cut.st0.toss-journal/14";
 const safe_format_t checked = {.size = sizeof(data), .deep = valid_either};
 for (unsigned step = 1; step <= 16; ++step) {
  char fixture[80];
  snprintf(fixture, sizeof(fixture), "recovery-cut-%u-%u-%u", committed, foreign, step);
  assert(!mkdir(fixture, 0777) && !chdir(fixture) && !mkdir("states", 0777));
  history_session_begin(false, NULL);
  write_state(path);
  assert(safe_write("states/cut.st0.bak", &format, alternate, false));
  write_state("states/cut.st0.thm");
  pid_t child = fork();
  assert(child >= 0);
  if (!child) {
   commit_cut = committed ? AFTER_COMMIT : BEFORE_COMMIT;
   (void)postcard_archive(path, &checked, "cut", ".st0", HIST_DELETE, NULL, true);
   _exit(92);
  }
  int status;
  assert(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 91);
  assert(!postcard_present(path));
  if (foreign) write_state(unknown);
  child = fork();
  assert(child >= 0);
  if (!child) {
   cut_at = step;
   postcard_recover_toss_tree("states");
   _exit(0);
  }
  assert(waitpid(child, &status, 0) == child && WIFEXITED(status));
  int code = WEXITSTATUS(status);
  assert(code == 0 || code == 91);

  postcard_recover_toss_tree("states");
  if (foreign) assert(safe_verify(unknown, data, sizeof(data)));
  if (committed) {
   assert(!postcard_present(path));
   hist_entry_t entry;
   unsigned slot;
   assert(postcard_last_deleted("cut", "states/cut", ".st", &entry, &slot) && slot == 0);
   assert(postcard_restore(path, &entry) == POSTCARD_KEPT);
  } else assert(safe_verify("states/cut.st0.bak", alternate, sizeof(alternate)));
  assert(safe_verify(path, data, sizeof(data)) && safe_verify("states/cut.st0.thm", data, sizeof(data)));
  if (!foreign) {
   assert(safe_name("states/cut.st0.toss-journal", NULL) == SAFE_NAME_ABSENT);
   assert(postcard_archive(path, &checked, "cut", ".st0", HIST_DELETE, NULL, true).result == POSTCARD_KEPT);
  }
  assert(!chdir(".."));
  if (!code) {
   assert(step > 1);
   printf("%s recovery, %s directory: each of %u mutations PASS\n", committed ? "Committed" : "Pending",
          foreign ? "foreign file in" : "clean", step - 1);
   return;
  }
 }
 assert(!"postcard recovery mutation count exceeded test bound");
}

static void recover_toss_cases(void)
{
 assert(!mkdir("recover", 0777) && !chdir("recover"));
 assert(!mkdir("states", 0777) && !mkdir("states/gb", 0777));
 write_state("states/gb/card.state3.toss");
 write_state("states/foreign.toss.pcopy");
 assert(!mkdir("states/user.st0.toss-journal", 0777));
 write_state("states/user.st0.toss-journal/0");
 write_state("states/user.st0.toss-journal/prepared");
 postcard_recover_toss_tree("states");
 assert(safe_verify("states/gb/card.state3.toss", data, sizeof(data)));
 assert(safe_verify("states/foreign.toss.pcopy", data, sizeof(data)));
 assert(safe_verify("states/user.st0.toss-journal/0", data, sizeof(data)));
 assert(safe_verify("states/user.st0.toss-journal/prepared", data, sizeof(data)));
 assert(!postcard_present("states/user.st0") && !postcard_present("states/gb/card.state3"));
 assert(!chdir(".."));
 puts("Startup leaves standalone .toss, .pcopy and unowned journal files intact");
}

int main(void)
{
 history_set_root("history");
 recover_toss_cases();
 recovery_power_cuts(false, false);
 recovery_power_cuts(true, false);
 recovery_power_cuts(false, true);
 recovery_power_cuts(true, true);
 foreign_ps1_postcard();
 legacy_round_trip();
 low_memory();
 unverified_pair_refused();
 for (unsigned i = 0; i < 3; i++) {
  const char *ext = i == 0 ? ".st0" : i == 1 ? ".state0" : ".state1";
  unsigned steps = low_memory_damaged_primary(ext);
  printf("%s: damaged primary, good backup and temp, no memory to verify: %s PASS\n", ext,
         steps ? "good copy recoverable after a cut at every step" : "refused with every copy kept");
 }
 unreadable_history();
 round_trip(SAFE_CURRENT, "primary");
 round_trip(SAFE_BACKUP, "backup");
 round_trip(SAFE_TEMP, "temp");
 write_state("shadow.st0");
 write_state("shadow.st0.tmp");
 read_fault = "shadow.st0.tmp";
 assert(postcard_archive("shadow.st0", &format, "shadow", ".st0", HIST_DELETE, NULL, true).result == POSTCARD_READ_FAILED);
 read_fault = NULL;
 stage_fault = "shadow.st0.tmp";
 assert(postcard_archive("shadow.st0", &format, "shadow", ".st0", HIST_DELETE, NULL, true).result == POSTCARD_REMOVE_FAILED);
 assert(safe_verify("shadow.st0", data, sizeof(data)) && safe_verify("shadow.st0.tmp", data, sizeof(data)));
 stage_fault = "shadow.st0";
 postcard_change failed=postcard_archive("shadow.st0", &format, "shadow", ".st0", HIST_DELETE, NULL, true);
 assert(failed.result==POSTCARD_REMOVE_FAILED && failed.failed==(1u<<SAFE_CURRENT) &&
        failed.removed==(1u<<SAFE_TEMP) && failed.restored==(1u<<SAFE_TEMP));
 assert(safe_verify("shadow.st0",data,sizeof(data)) && safe_verify("shadow.st0.tmp",data,sizeof(data)));
 stage_fault=NULL;
 static const char stale[] = "older rollback data";
 safe_format_t stale_fmt={.size=sizeof(stale)};
 assert(safe_write("shadow.st0.tmp.toss",&stale_fmt,stale,false));
 assert(postcard_archive("shadow.st0",&format,"shadow",".st0",HIST_DELETE,NULL,true).result==POSTCARD_KEPT);
 assert(safe_verify("shadow.st0.tmp.toss",stale,sizeof(stale)));
 const safe_format_t checked={.size=sizeof(data),.deep=valid};
 char broken[sizeof(data)]={0};
 FILE *f=fopen("corrupt.st0","wb");
 assert(f && fwrite(broken,1,sizeof(broken),f)==sizeof(broken) && !fclose(f));
 write_state("corrupt.st0.bak");
 postcard_change recovered=postcard_archive("corrupt.st0",&checked,"corrupt",".st0",HIST_DELETE,NULL,true);
 assert(recovered.result==POSTCARD_KEPT && safe_verify(recovered.entry.path,data,sizeof(data)));
 assert(postcard_restore("corrupt.st0",&recovered.entry) == POSTCARD_KEPT && safe_verify("corrupt.st0",data,sizeof(data)));
 for (unsigned i = 0; i < 3; i++) {
  const char *ext = i == 0 ? ".st0" : i == 1 ? ".state0" : ".state1";
  unsigned deleting = power_cuts(ext, false), restoring = power_cuts(ext, true);
  assert(deleting && restoring);
  printf("%s: process cut after each of %u delete and %u Undo mutations PASS\n", ext, deleting, restoring);
 }
 puts("Postcard delete and cold Undo: primary, backup, temp, and read/archive/stage faults PASS");
}
