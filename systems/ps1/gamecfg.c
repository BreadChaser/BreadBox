// Per-game settings: sdmc:/3ds/PSX3D/games/<game>.ini, "key=value" lines
// (screen mode, rewind, button mapping...). Loaded when a game starts,
// written back whenever a value changes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include "safefile.h"
#include "app_paths.h"
#include "gamecfg.h"
#include "control_record.h"
#include "cold_code.h"
#include "config_scope.h"
#include "bb_save.h"
#include "bb_writers.h"
#include "app_log.h"
#ifdef __3DS__
#include <3ds.h>
/* The queued writer shrinks this fixed cold window by 48 bytes. Keep the
 * following video, save-stream and system callback entries at their slots. */
__asm__(".pushsection .psx3d_cold.text,\"ax\",%progbits\n.subsection 1\n.space 48\n.popsection");
#else
#include <pthread.h>
#endif

#define DIR_ BBP_GAMES_DIR
#if BB_PS1_FOLDERS
#include "ps1_progress_paths.h"
/* A folder build reads and writes the settings of a moved game in its folder
 * (same call shape as the release snprintf: gamecfg_load keeps its slot). */
#define FORMAT_SETTINGS(out, len, key) ps1_format_settings((out), (len), BBP_LOOSE_SETTINGS_FMT, (key))
#else
#define FORMAT_SETTINGS BBP_FORMAT_LOOSE_SETTINGS
#endif
#define MAX_KEYS 64

typedef control_record setting;
static setting kv[MAX_KEYS];
static int nkv;
static char game[PATH_LEN];
static bool read_failed;

static void path_of(char *out, size_t len)
{
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	FORMAT_SETTINGS(out, len, game);
#pragma GCC diagnostic pop
}

/* Both PS1 settings readers accept legacy raw IDs and the extended physical
 * IDs. Refuse a damaged or future record before a save could discard it. */
BB_MENU_CODE __attribute__((optimize("Oz"))) bool control_record_valid(const char *key,const char *text)
{
 if(!strcmp(key,"settings_format"))return text[0]>='1' && text[0]<='3' && !text[1];
 if(!strcmp(key,"format") || !strcmp(key,"version"))return false;
 if(strncmp(key,"map_",4))return true;
 bool touch=!strncmp(key,"map_TOUCH_",10);
 if(text[0]=='-')return (text[1]=='1' || (touch && text[1]=='2')) && !text[2] && strcmp(key,"map_singles");
 if(!*text)return false;
 unsigned id=0;
 while(*text) {
  if(*text<'0' || *text>'9')return false;
  id=id*10+*text++-'0';
  if(id>CV_PAUSE)return false;
 }
 if(!strcmp(key,"map_singles"))return !(id&~12u);
 return touch?id<=20:control_physical_valid(id);
}

static BB_MENU_CODE bool valid_setting(const char *key,const char *value)
{
 return strlen(key)<sizeof(kv[0].key) && strlen(value)<sizeof(kv[0].value) &&
        control_record_valid(key,value);
}

static PSX3D_COLD bool read_keys(FILE *f, void *data)
{
	int *count = data;
	char line[128];
	while (fgets(line, sizeof(line), f)) {
		if (!strchr(line, '\n') && (!feof(f) || !strncmp(line,"map_",4)))
			return false;
		line[strcspn(line, "\r\n")] = 0;
		char *eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq++ = 0;
		if (*count == MAX_KEYS || !valid_setting(line,eq))
			return false;
		strcpy(kv[*count].key, line);
		strcpy(kv[*count].value, eq);
		++*count;
	}
	return true;
}

/* Keep the newest queued snapshot of each file. The active snapshot remains
 * readable until its final rename, so a menu reload never waits for the SD. */
typedef struct write_job {
	struct write_job *next;
	int count;   /* -1 deletes the file and its recovery copies */
	char path[PATH_LEN];
	setting values[];
} write_job;
static write_job *pending BB_LATE_BSS, *writing BB_LATE_BSS;
#ifdef __3DS__
static LightLock write_lock BB_LATE_BSS;
static bool write_lock_ready BB_LATE_BSS;
#define LOCK_WRITES() LightLock_Lock(&write_lock)
#define UNLOCK_WRITES() LightLock_Unlock(&write_lock)
#else
static pthread_mutex_t write_lock = PTHREAD_MUTEX_INITIALIZER;
#define LOCK_WRITES() pthread_mutex_lock(&write_lock)
#define UNLOCK_WRITES() pthread_mutex_unlock(&write_lock)
#endif

/* The main thread initializes once before it can start the writer. */
static inline void write_lock_init(void)
{
#ifdef __3DS__
	if (!write_lock_ready) {
		LightLock_Init(&write_lock);
		write_lock_ready = true;
	}
#endif
}

static __attribute__((noinline,section(".bb_menu.text.gamecfg_write"))) __attribute__((optimize("Oz"))) bool gamecfg_write(const write_job *job)
{
	if (job->count < 0) {
		char other[PATH_LEN + 8];
		static const char *const suffixes[] __attribute__((section(".bb_menu.rodata.gamecfg_suffixes"))) = {".bak", ".tmp", ".rep", ""};
		for (unsigned i = 0; i < sizeof(suffixes) / sizeof(*suffixes); i++) {
			snprintf(other, sizeof(other), "%s%s", job->path, suffixes[i]);
			if (remove(other) && errno != ENOENT) return false;
		}
		return true;
	}
#if BB_PS1_FOLDERS
	if (!bbp_new_state_base(job->path))
#endif
		mkdir(DIR_, 0777);
	FILE *f = safe_begin(job->path);
	if (!f) return false;
	for (int i = 0; i < job->count; i++)
		if (fprintf(f, "%s=%s\n", job->values[i].key, job->values[i].value) < 0)
			return safe_finish(f, job->path, false);
	return safe_finish(f, job->path, true);
}

static __attribute__((noinline,section(".bb_menu.text.gamecfg_write_run"))) __attribute__((optimize("Oz"))) void write_run(void *unused)
{
	(void)unused;
	write_job *finished = NULL;
	for (;;) {
		LOCK_WRITES();
		write_job *job = writing = pending;
		if (job) pending = job->next;
		UNLOCK_WRITES();
		if (finished) { free(finished); bb_writer_end(); }
		if (!job) return;
		if (!gamecfg_write(job)) {bb_scope_report_failure();log_printf("PS1 settings: write failed for %s\n", job->path);}
		finished = job;
	}
}

/* Also returns the link to an empty slot if this file is not queued. Holding
 * the lock protects the list, active job and values, never any I/O. */
static write_job **queued_file(const char *path)
{
	write_job **link = &pending;
	while (*link && strcmp((*link)->path, path)) link = &(*link)->next;
	return link;
}

static __attribute__((noinline,section(".bb_menu.text.gamecfg_pending_load"))) bool pending_load(const char *path)
{
	write_lock_init();
	LOCK_WRITES();
	const write_job *job = *queued_file(path);
	if (!job && writing && !strcmp(writing->path, path)) job = writing;
	if (job && job->count > 0) {
		nkv = job->count;
		memcpy(kv, job->values, (size_t)nkv * sizeof(*kv));
	}
	bool found = job != NULL;
	UNLOCK_WRITES();
	return found;
}

#if BB_PS1_FOLDERS
extern int gamecfg_batch_depth;
__attribute__((noinline,section(".bb_menu.text.gamecfg_write_pending"))) bool gamecfg_write_pending(const char *path)
{
	write_lock_init();
	LOCK_WRITES();
	bool busy = *queued_file(path) || (writing && !strcmp(writing->path, path));
	UNLOCK_WRITES();
	return busy || gamecfg_batch_depth > 0;
}
#endif

/* Quit and Settings cleanup can still queue writes without menu ownership. A write that cannot be queued raises the
 * save-failed notice here, for every caller. */
static __attribute__((noinline,section(".bb_menu.text.gamecfg_hand_over"))) bool hand_over(int count)
{
	if (!game[0]) return false;
	size_t bytes = count > 0 ? (size_t)count * sizeof(*kv) : 0;
	write_job *job = malloc(sizeof(*job) + bytes);
	if (!job || !bb_writer_begin()) { free(job); bb_scope_report_failure(); return false; }
	job->count = count;
	path_of(job->path, sizeof(job->path));
	if (bytes) memcpy(job->values, kv, bytes);

	write_lock_init();
	LOCK_WRITES();
	bool start = !writing && !pending;
	write_job **link = queued_file(job->path);
	write_job *old = *link;
	job->next = old ? old->next : NULL;
	*link = job;
	UNLOCK_WRITES();
	if (old) { free(old); bb_writer_end(); }
	if (!start || bb_later_try(BB_JOB_SETTINGS, write_run, NULL)) return true;

	/* The menu is the sole producer. When starting the drain is refused
	 * there is no other job or worker that could see this snapshot. */
	LOCK_WRITES();
	pending = NULL;
	UNLOCK_WRITES();
	free(job);
	bb_writer_end();
	bb_scope_report_failure();
	return false;
}

static void save(void)
{
	if (!hand_over(nkv) && game[0]) log_printf("PS1 settings: could not queue %s\n", game);
}

void gamecfg_load(const char *name)
{
	char path[PATH_LEN];
	int count = 0;
	int length = snprintf(game, sizeof(game), "%s", name);
	nkv = 0;
	path_of(path, sizeof(path));
	read_failed = length < 0 || length > (int)(sizeof(path) - sizeof(DIR_ "/.ini")) ||
		!bb_scope_can_write(bb_scope_load(path, read_keys, &count));
	/* The parser's table entries stay private until EOF and close succeed. */
	if (!read_failed)
		nkv = count;
}

__attribute__((noinline,section(".bb_menu.text.gamecfg_open"))) void gamecfg_open(const char *name)
{
	char path[PATH_LEN];
	int n=snprintf(game,sizeof(game),"%s",name);
	if(n>=0 && n<=(int)(sizeof(path)-sizeof(DIR_ "/.ini"))){
		nkv=0;
		path_of(path,sizeof(path));
		if(pending_load(path)){read_failed=false;return;}
	}
	gamecfg_load(name);
}

PSX3D_COLD bool gamecfg_read_failed(void)
{
	return game[0] && read_failed;
}

static PSX3D_COLD __attribute__((noclone)) bool inspect_keys(FILE *f, void *data)
{
	int count = 0;
	bool *unsupported = data;
	*unsupported = !read_keys(f, &count);
	/* An unsupported entry can precede an SD error. Check the rest of the
	 * file before treating it as safe to set aside. */
	if (*unsupported) {
		char tail[512];
		while (fread(tail, 1, sizeof(tail), f) == sizeof(tail)) {}
	}
	return true;
}

static PSX3D_COLD __attribute__((noclone)) bool inspect_recovery(char *path, char *backup, bool *has_primary, bool *has_backup)
{
	if (!gamecfg_read_failed() || strlen(game) > PATH_LEN - sizeof(DIR_ "/.ini")) return false;
	path_of(path, PATH_LEN);
	if (!path[0]) return false;
	snprintf(backup, PATH_LEN + 8, "%s.bak", path);
	bool unsupported = false;
	bb_scope_read primary = bb_scope_read_file(path, inspect_keys, &unsupported);
	if (primary != BB_SCOPE_MISSING && (primary != BB_SCOPE_READ || !unsupported)) return false;
	*has_primary = primary == BB_SCOPE_READ;
	unsupported = false;
	bb_scope_read other = bb_scope_read_file(backup, inspect_keys, &unsupported);
	*has_backup = other == BB_SCOPE_READ;
	return *has_primary ? bb_scope_can_write(other) : *has_backup && unsupported;
}

PSX3D_COLD bool gamecfg_can_start_over(void)
{
	char path[PATH_LEN], backup[PATH_LEN + 8];
	bool has_primary, has_backup;
	return inspect_recovery(path, backup, &has_primary, &has_backup);
}

PSX3D_COLD bool gamecfg_start_over(void)
{
	char path[PATH_LEN], backup[PATH_LEN + 8];
	bool has_primary, has_backup;
	if (!inspect_recovery(path, backup, &has_primary, &has_backup)) return false;
	/* Park the backup first so an interruption cannot promote it after the
	 * primary moves. Both originals keep their bytes. */
	if ((has_backup && !safe_park(backup)) || (has_primary && !safe_park(path))) return false;
	read_failed = false;
	return true;
}


/* A batch is one player action (gamecfg_hold.c): while one is open set_value and unset_value only mark the file stale and the
 * batch's end writes it once, through gamecfg_writer. */
extern int gamecfg_batch_depth;
extern bool gamecfg_batch_dirty;
BB_MENU_CONST void (*const gamecfg_writer)(void) = save;

const char *gamecfg_get(const char *key)
{
	for (int i = 0; i < nkv; i++)
		if (!strcmp(kv[i].key, key))
			return kv[i].value;
	return NULL;
}

int gamecfg_int(const char *key, int def)
{
	const char *v = gamecfg_get(key);
	return v ? atoi(v) : def;
}

static PSX3D_COLD void set_value(const char *key, const char *value)
{
	int i;
	for (i = 0; i < nkv; i++)
		if (!strcmp(kv[i].key, key))
			break;
	if (i == nkv) {
		if (nkv == MAX_KEYS) {bb_scope_report_failure();return;}
		nkv++;
		snprintf(kv[i].key, sizeof(kv[i].key), "%s", key);
		kv[i].value[0] = 0;
	} else if (!strcmp(kv[i].value, value)) {
		return;   // unchanged
	}
	snprintf(kv[i].value, sizeof(kv[i].value), "%s", value);
	if (gamecfg_batch_depth) gamecfg_batch_dirty = true; else save();
}

__attribute__((noinline, noclone))
void gamecfg_set(const char *key, const char *value)
{
	if (!read_failed)
		set_value(key, value);
}

void gamecfg_set_int(const char *key, int v)
{
	char b[16];
	snprintf(b, sizeof(b), "%d", v);
	gamecfg_set(key, b);
}

void gamecfg_end(void)
{
	game[0] = 0;
	nkv = 0;
}

static PSX3D_COLD void unset_value(const char *key)
{
	for (int i = 0; i < nkv; i++)
		if (!strcmp(kv[i].key, key)) {
			memmove(&kv[i], &kv[i+1], (nkv-i-1) * sizeof(kv[0]));
			nkv--;
			if (gamecfg_batch_depth) gamecfg_batch_dirty = true; else save();
			return;
		}
}

void gamecfg_unset(const char *key)
{
	if (!read_failed)
		unset_value(key);
}

static PSX3D_COLD bool reset_values(void)
{
	if (!hand_over(-1)) return false;
	nkv = 0;
	return true;
}

bool gamecfg_reset(void)
{
	return !read_failed && reset_values();
}

/* A remap can displace a second binding. A queued write alone cannot tell
 * the picker whether the card accepted the swap. Drain older snapshots and
 * build the new one privately, leaving the live batch alone on failure. */
BB_LATE_COLD __attribute__((optimize("Oz"))) bool gamecfg_commit_maps(control_edit *edit,control_stage stage)
{
 if(read_failed || !game[0] || gamecfg_batch_depth)return false;
 write_job *job=malloc(sizeof(*job)+sizeof kv);
 if(!job)return false;
 path_of(job->path,sizeof job->path);
 job->count=nkv;
 memcpy(job->values,kv,nkv*sizeof *kv);
 bool ok=false;
 if(!stage(edit,job->values,&job->count,MAX_KEYS))goto done;
 if(bb_writer_begin()) {
  ok=gamecfg_write(job);
  bb_writer_end();
  if(ok) {
   nkv=job->count;
   memcpy(kv,job->values,nkv*sizeof *kv);
  }
 }
done:
 free(job);
 return ok;
}
