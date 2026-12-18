// Save backups (see history.h). Files are only ever renamed into the
// backups or written through safefile.c, so a power cut leaves either the
// old or the new set of entries, never a cut-off one under a final name.
#include "history.h"
#include "history_retention.h"
#include "history_budget.h"
#ifdef __3DS__
#include "resident_module.h"
#endif
#include "bb_paths.h"
#include "fs_path.h"
#include "app_policy.h"
#include "cold_code.h"
#include "safefile.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef HISTORY_ROOT
#define HISTORY_ROOT BBP_BACKUPS_DIR
#endif

void log_printf(const char *fmt, ...);

#ifdef __3DS__
#include <3ds.h>
#define HIST_COLD __attribute__((optimize("Oz")))
static void *checkpoint_thread;
static bool (*history_checkpoint)(void *);
static void *history_checkpoint_ctx;
void history_set_checkpoint(bool (*fn)(void *),void *ctx)
{
 __atomic_store_n(&checkpoint_thread,NULL,__ATOMIC_RELEASE);
 history_checkpoint=fn;history_checkpoint_ctx=ctx;
 if(fn)__atomic_store_n(&checkpoint_thread,getThreadLocalStorage(),__ATOMIC_RELEASE);
}
static bool checkpoint(void)
{return __atomic_load_n(&checkpoint_thread,__ATOMIC_ACQUIRE)!=getThreadLocalStorage() || !history_checkpoint || history_checkpoint(history_checkpoint_ctx);}
#else
#define HIST_COLD
static _Thread_local bool (*history_checkpoint)(void *);
static _Thread_local void *history_checkpoint_ctx;
void history_set_checkpoint(bool (*fn)(void *),void *ctx)
{history_checkpoint=fn;history_checkpoint_ctx=ctx;}
static bool checkpoint(void)
{return !history_checkpoint || history_checkpoint(history_checkpoint_ctx);}
#endif
/* An import checkpoint is a scheduler permit. Check every filesystem call,
 * including dot entries and missing thumbnails, rather than allowing a
 * directory entry to group several blocking SD operations into one permit. */
static int history_stat(const char *p,struct stat *s)
{if(!checkpoint()){errno=ECANCELED;return -1;}safe_observe_io("history:stat",p,true);return stat(p,s);}
static int history_mkdir(const char *p,mode_t m)
{if(!checkpoint()){errno=ECANCELED;return -1;}safe_observe_io("history:mkdir",p,true);return mkdir(p,m);}
static BB_MENU_CODE int checked_remove(const char *p)
{ if(!checkpoint()){errno=ECANCELED;return -1;} safe_observe_io("history:remove",p,true); int r=remove(p); safe_worker_note(r==0); return r; }
static BB_MENU_CODE int history_remove(const char *p) { return checked_remove(p); }
static DIR *history_opendir(const char *p) { if(!checkpoint()){errno=ECANCELED;return NULL;} safe_observe_io("history:opendir",p,true); return opendir(p); }
static BB_MENU_CODE struct dirent *history_readdir(DIR *d,const char *path)
{ if(!checkpoint()){errno=ECANCELED;return NULL;} safe_observe_io("history:readdir",path,true); errno=0; struct dirent *e=readdir(d); safe_worker_note(e!=NULL); return e; }
static int history_closedir(DIR *d,const char *path) { (void)checkpoint(); safe_observe_io("history:closedir",path,true); return closedir(d); }
static int history_rename(const char *a,const char *b) { if(!checkpoint()){errno=ECANCELED;return -1;} safe_observe_io("history:rename",a,true); return rename(a,b); }
#define closedir_at(d,p) history_closedir(d,p)
#define rename history_rename
#define stat(...) history_stat(__VA_ARGS__)
#define mkdir history_mkdir
#define remove history_remove
#define opendir history_opendir
#define readdir_at(d,p) history_readdir(d,p)
static char root[300] = HISTORY_ROOT;
enum { ARCHIVE_COPIES = 3, ARCHIVE_MAGIC = 0x324f5342 };
typedef struct {
	int64_t bytes, picture;
	char name[56];
} archive_item;
typedef struct {
	char source[SAFE_PATH_CAP];
	archive_item item[ARCHIVE_COPIES];
	uint32_t magic, checksum;
} archive_record;

static BB_MENU_CODE bool continue_entry(const hist_entry_t *entry)
{ return !strcmp(entry->ext, BBP_LOOSE_AUTO_EXT) || !strcmp(entry->ext, ".state10"); }
time_t history_fake_now;

time_t history_now(void) { return history_fake_now ? history_fake_now : time(NULL); }
#define now history_now
static const char *const kind_name[HIST_KINDS] = {
	[HIST_PAUSE]="pause", [HIST_HOME]="home", [HIST_SLEEP]="sleep",
	[HIST_TIMER] = "timer", [HIST_EXIT] = "exit", [HIST_LOAD] = "load", [HIST_SAVE] = "save",
	[HIST_RESET] = "reset", [HIST_START] = "start", [HIST_DELETE] = "delete", [HIST_RESTORE] = "restore",
	[HIST_CARD_SESSION] = "session", [HIST_CARD_DAY] = "day", [HIST_CARD_PIN] = "pin",
};

/* Conservative upper bound on the backup root's ring-budgeted bytes. Counts
 * every file in the root and never subtracts trims; invalidated by root switch,
 * bbg_changes() fence, Start over, history_take, adopt failure, or overflow. */
static unsigned long long session_bound;
static bool session_bound_valid, quiet_writer, session_group_valid;
static char session_group[300];
/* A battery overwrite shares the state budget but never a state slot. */
static BB_MENU_CODE bool battery_entry(const hist_entry_t *e)
{ return !strcmp(e->ext, ".sav"); }
static hist_entry_t session_entries[HIST_RING];
static int session_count;
static uint32_t session_bound_gen BB_LATE_BSS;
static bool session_bound_progress BB_LATE_BSS;
static uint32_t history_gen(void) { extern uint32_t bbg_changes(void) __attribute__((weak)); return bbg_changes ? bbg_changes() : 0; }
#if BB_PROGRESS_PATHS
static bool bound_is_progress(const char *p) { return !strcmp(p, BBP_PROGRESS_BACKUPS_DIR); }
#else
static bool bound_is_progress(const char *p) { (void)p; return false; }
#endif
static bool bound_valid_for(const char *parent) { return session_bound_valid && parent && session_bound_progress == bound_is_progress(parent) && session_bound_gen == history_gen(); }
static void bound_store(const char *parent, unsigned long long bytes, uint32_t gen)
{ if (!parent || bytes > HIST_BUDGET) { session_bound_valid = false; return; }
  session_bound_progress = bound_is_progress(parent); session_bound = bytes; session_bound_gen = gen; session_bound_valid = true; }
BB_MENU_CODE void history_budget_invalidate(void) { session_bound_valid = false; }
static hist_entry_t *scan(const char *,int *,bool *,bool *);
static bool archive_marker_at(const char *dir);
static bool archive_pending_at(const char *dir);
static bool archive_path(const char *dir, char path[SAFE_PATH_CAP]);
static archive_record *archive_read(const char *path, safe_outcome_t *outcome);

static BB_MENU_CODE hist_entry_t *scan_reusable_group(const char *group, int *n, bool *complete)
{
	bool held;
	hist_entry_t *entries = scan(group, n, complete, &held);
	if (held) *complete = false;
	return entries;
}

#if BB_PROGRESS_PATHS
#if BB_PS1_FOLDERS
static const char *history_alias_from;
static const char *history_alias_to;
void history_set_alias(const char *from, const char *to)
{
	history_alias_from = from;
	history_alias_to = to;
}
static const char *history_resolve(const char *group)
{
	if (group && history_alias_from && history_alias_to && !strcmp(group, history_alias_from))
		return history_alias_to;
	return group;
}
#else
#define history_resolve(group) (group)
#endif
static const char *history_leaf(const char *group)
{
	group = history_resolve(group);
	if (!strncmp(group, BBP_PROGRESS_BACKUPS_DIR "/", sizeof BBP_PROGRESS_BACKUPS_DIR))
		return group + sizeof BBP_PROGRESS_BACKUPS_DIR;
	return group;
}

static const char *history_root(const char *group)
{
	group = history_resolve(group);
	return group && history_leaf(group) != group ? BBP_PROGRESS_BACKUPS_DIR : root;
}

static bool history_dir(char *out, size_t cap, const char *group)
{
	return BBP_BACKUP_DIR_PATH(out, cap, history_root(group), history_leaf(group));
}
#else
#define history_resolve(group) (group)
#define history_leaf(group) (group)
#define history_root(group) root
#define history_dir(out, cap, group) BBP_BACKUP_DIR_PATH(out, cap, root, group)
#endif

enum history_level { HISTORY_ROOT_LEVEL, HISTORY_GROUP_LEVEL, HISTORY_REMOVED_LEVEL };

static BB_MENU_CODE HIST_COLD enum history_level history_group_level(const char *parent, const char *name)
{
#if BB_PROGRESS_PATHS
	if (!strcmp(name, BBP_REMOVED_SLOTS_NAME) && !strcmp(parent, BBP_PROGRESS_BACKUPS_DIR))
		return HISTORY_REMOVED_LEVEL;
#else
	(void)parent; (void)name;
#endif
	return HISTORY_GROUP_LEVEL;
}

/* The exact ring inventory also ignores these archives. Anything outside
 * the known subdirectories makes this estimate fall back to that inventory. */
static BB_MENU_CODE HIST_COLD bool history_archive_child(enum history_level level, const char *name)
{
#if BB_PROGRESS_PATHS
	if (level == HISTORY_REMOVED_LEVEL) {
		for (const char *system = BBP_SYSTEM_FOLDERS; *system; system += strlen(system) + 1)
			if (!strcmp(name, system)) return true;
	}
#else
	(void)level;
#endif
	return !strcmp(name, "Whole") || !strcmp(name, "Set aside") || !strcmp(name, "Replaced");
}

#ifdef __3DS__
enum { HISTORY_DIR_BATCH = 32 };

/* Both levels share scratch. The parent only needs its entries after
 * opening a child. Keep the paths off the periodic writer's small stack. */
typedef struct {
    FS_DirectoryEntry entries[2 * HISTORY_DIR_BATCH];
    uint16_t native_path[600];
    char name[768], child[600];
} history_inventory;

static BB_MENU_CODE bool history_sd_bound_at(FS_Archive archive, const char *path, history_inventory *work,
                                            enum history_level level, const char *root_path, unsigned long long *total)
{
    bool group = level != HISTORY_ROOT_LEVEL;
    FS_DirectoryEntry *entries = work->entries + (group ? HISTORY_DIR_BATCH : 0);
    uint16_t *native_path = work->native_path;
    ssize_t units = utf8_to_utf16(native_path, (const uint8_t *)path, 599);
    if (units <= 0 || units >= 600) return false;
    native_path[units] = 0;
    Handle directory;
    if (!checkpoint() || R_FAILED(FSUSER_OpenDirectory(&directory, archive, fsMakePath(PATH_UTF16, native_path))))
        return false;
    bool ok = true;
    while (ok) {
        u32 count = 0;
        ok = checkpoint() && R_SUCCEEDED(FSDIR_Read(directory, &count, HISTORY_DIR_BATCH, entries)) &&
             count <= HISTORY_DIR_BATCH;
        if (!ok || !count) break;
        for (u32 i = 0; ok && i < count; i++) {
            char *name = work->name;
            ssize_t length = utf16_to_utf8((uint8_t *)name, entries[i].name, sizeof(work->name) - 1);
            if (length <= 0 || length >= (ssize_t)sizeof(work->name)) { ok = false; break; }
            name[length] = 0;
            if (group ? (!strcmp(name, ".") || !strcmp(name, "..")) : name[0] == '.') continue;
            if (entries[i].attributes & FS_ATTRIBUTE_DIRECTORY) {
                if (group && history_archive_child(level, name)) continue;
                ok = !group && fs_path_join(work->child, sizeof(work->child), path, name) &&
                     history_sd_bound_at(archive, work->child, work,
                         history_group_level(root_path, name), NULL, total);
            } else {
                *total += entries[i].fileSize;
            }
        }
    }
    return R_SUCCEEDED(FSDIR_Close(directory)) && ok;
}

static BB_MENU_CODE bool history_sd_bound(const char *path, unsigned long long *total)
{
    if (strncmp(path, "sdmc:/", 6)) return false;
    history_inventory *work = malloc(sizeof(*work));
    if (!work) return false;
    FS_Archive archive;
    bool ok = checkpoint() && R_SUCCEEDED(FSUSER_OpenArchive(&archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")));
    if (ok) {
        ok = history_sd_bound_at(archive, path + 5, work, HISTORY_ROOT_LEVEL, path, total);
        if (R_FAILED(FSUSER_CloseArchive(archive))) ok = false;
    }
    free(work);
    return ok;
}

typedef struct {
    FS_Archive archive;
    FS_DirectoryEntry entries[HISTORY_DIR_BATCH];
    uint16_t native_path[600];
    char name[768];
} history_sd_list_ctx;

static history_sd_list_ctx *sd_list_active BB_LATE_BSS;

static BB_MENU_CODE HIST_COLD int history_sd_list_dir(const char *path, bb_budget_entry visit, void *ctx)
{
    if (!path || !visit || strncmp(path, "sdmc:/", 6) || !checkpoint()) return -1;
    history_sd_list_ctx *work = sd_list_active;
    bool own = !work;
    if (own) {
        work = malloc(sizeof(*work));
        if (!work || R_FAILED(FSUSER_OpenArchive(&work->archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {
            free(work);
            return -1;
        }
    }
    ssize_t units = utf8_to_utf16(work->native_path, (const uint8_t *)(path + 5), 599);
    int rc = -1;
    if (units > 0 && units < 600) {
        work->native_path[units] = 0;
        Handle directory;
        Result opened = checkpoint() ? FSUSER_OpenDirectory(&directory, work->archive, fsMakePath(PATH_UTF16, work->native_path)) : -1;
        if (R_SUCCEEDED(opened)) {
            bool ok = true;
            while (ok) {
                u32 count = 0;
                ok = checkpoint() && R_SUCCEEDED(FSDIR_Read(directory, &count, HISTORY_DIR_BATCH, work->entries)) &&
                     count <= HISTORY_DIR_BATCH;
                if (!ok || !count) break;
                safe_worker_note(true);
                for (u32 i = 0; ok && i < count; i++) {
                    ssize_t length = utf16_to_utf8((uint8_t *)work->name, work->entries[i].name, sizeof(work->name) - 1);
                    if (length <= 0 || length >= (ssize_t)sizeof(work->name)) { ok = false; break; }
                    work->name[length] = 0;
                    ok = visit(work->name, (work->entries[i].attributes & FS_ATTRIBUTE_DIRECTORY) != 0,
                               work->entries[i].fileSize, ctx);
                }
            }
            if (R_SUCCEEDED(FSDIR_Close(directory)) && ok) rc = 1;
        } else if ((u32)opened == 0xc8804478u || (u32)opened == 0xc92044fau) {
            struct stat st;
            if (stat(path, &st) && errno == ENOENT) rc = 0;
        }
    }
    if (own) {
        if (R_FAILED(FSUSER_CloseArchive(work->archive))) rc = -1;
        free(work);
    }
    return rc;
}
#endif

static BB_MENU_CODE bool history_tree_bound(DIR *d,const char *path,unsigned long long *total)
{
    bool ok=true;struct dirent *de;
    while((errno=0,(de=readdir_at(d,path)))) {
        if(de->d_name[0]=='.')continue;
        char dir[600];struct stat st;
        if(!fs_path_join(dir,sizeof(dir),path,de->d_name) || stat(dir,&st)){ok=false;break;}
        if(!S_ISDIR(st.st_mode)){*total+=st.st_size;continue;}
        DIR *g=opendir(dir);if(!g){ok=false;break;}
        enum history_level level = history_group_level(path, de->d_name);
        struct dirent *ge;
        while((errno=0,(ge=readdir_at(g,dir)))) {
            if(!strcmp(ge->d_name,".") || !strcmp(ge->d_name,".."))continue;
            char file[900];
            if(!fs_path_join(file,sizeof(file),dir,ge->d_name) || stat(file,&st)){ok=false;break;}
            if(S_ISDIR(st.st_mode)){if(history_archive_child(level,ge->d_name))continue;ok=false;break;}
            if(!S_ISREG(st.st_mode)){ok=false;break;}
            *total+=(unsigned long long)st.st_size;
        }
        if(!ge && errno)ok=false;
        if(closedir_at(g,dir))ok=false;
        if(!ok)break;
    }
    if(!de && errno)ok=false;
    return !closedir_at(d,path) && ok;
}

static bool quick_bytes(const char *,unsigned long long *);
BB_MENU_CODE void history_session_begin(bool enable,const char *group)
{
    session_group_valid=false;
    if(!enable)return;
#if BB_PROGRESS_PATHS
    /* Moved sessions resolve their backup group inside bb_save_begin (which clears
     * session_group_valid); scanning the old backups root here wastes launch time
     * and clobbers the cross-session Saves/Backups budget bound. */
    extern const char *bb_session_progress_folder(const char *key) __attribute__((weak));
    if(bb_session_progress_folder && group && bb_session_progress_folder(group))return;
#endif
    session_bound_valid=false; session_bound=0;
    group=history_resolve(group);
    bool complete = false;
    const char *parent = history_root(group);
    uint32_t gen = history_gen();
#ifdef __3DS__
    /* The SD service returns name, type and size together. If it cannot
     * complete the scan, go through the ordinary checked inventory. */
    complete = history_sd_bound(parent, &session_bound);
#endif
    if (!complete) {
        session_bound=0;
        DIR *d=opendir(parent); if(!d)return;
        complete=history_tree_bound(d,parent,&session_bound);
    }
    if (complete && quick_bytes(parent,&session_bound)) bound_store(parent, session_bound, gen);
    if(!group || strlen(group)>=sizeof(session_group))return;
    int n;bool scan_complete;hist_entry_t *entries=scan_reusable_group(group,&n,&scan_complete);
    bool cache=scan_complete && n<=HIST_RING;
    for(int i=0;i<n;i++)if(hist_is_card(entries[i].kind) || battery_entry(&entries[i]) || hist_auto(entries[i].kind)!=hist_auto(entries[0].kind))cache=false;
    if(cache) {
        strcpy(session_group,group);session_count=n;
        if(n)memcpy(session_entries,entries,n*sizeof(*entries));
        session_group_valid=true;
    }
    free(entries);
}

void history_set_root(const char *r)
{
	snprintf(root, sizeof(root), "%s", r);
	session_bound_valid=false;session_group_valid=false;
}

const char *history_kind_name(hist_kind_t kind)
{
	return kind < HIST_KINDS ? kind_name[kind] : "?";
}

// "<seq>-<kind>-<time><ext>" -> entry; false for anything else (thumbnails, temp files)
static bool parse(const char *name, hist_entry_t *e)
{
	char *end;
	unsigned long seq = strtoul(name, &end, 10);
	if (end != name + 8 || *end != '-')
		return false;
	end++;
	for (int k = 0; k < HIST_KINDS; k++) {
		size_t n = strlen(kind_name[k]);
		if (strncmp(end, kind_name[k], n) || end[n] != '-' || end[n + 1] < '0' || end[n + 1] > '9')
			continue;
		// the time: digits (no library parser: it would move library code)
		const char *ext = end + n + 1;
		long long when = 0;
		for (int d = 0; *ext >= '0' && *ext <= '9'; ext++)
			if (++d <= 12)
				when = when * 10 + (*ext - '0');
		size_t len = strlen(ext);
		if (ext[0] != '.' || len < 2 || len >= sizeof(e->ext) || strchr(ext + 1, '.'))   // .thm, .tmp, .bak...
			return false;
		e->seq = (unsigned)seq;
		e->kind = (hist_kind_t)k;
		e->when = (time_t)when;
		memcpy(e->ext, ext, len + 1);
		return true;
	}
	return false;
}

/* A letter replaces the first sequence digit while a backup is staged.
 * Both names fit wherever a regular backup fits, including long UTF-8 keys. */
static BB_MENU_CODE bool staged_name(const char *name, char out[64])
{
	if (name[0] < 'A' || name[0] > 'J' || strlen(name) >= 64) return false;
	strcpy(out, name);
	out[0] += '0' - 'A';
	return true;
}

static BB_MENU_CODE bool archive_names(const archive_record *record, const char *name)
{
	for (unsigned i = 0; i < ARCHIVE_COPIES; i++) {
		const archive_item *item = &record->item[i];
		if (item->bytes >= 0 && memchr(item->name, 0, sizeof(item->name)) && !strcmp(item->name, name))
			return true;
	}
	return false;
}

static BB_MENU_CODE bool archive_stamp(const char *slot, char *path, size_t cap)
{
	/* The state and thumbnail share one completion stamp. */
	size_t n = strlen(slot);
	if (n > 4 && !strcmp(slot + n - 4, ".thm")) n -= 4;
	if (n + sizeof(".kept") > cap) return false;
	memcpy(path, slot, n);
	memcpy(path + n, ".kept", sizeof(".kept"));
	return true;
}

static BB_MENU_CODE safe_name_t archive_published(const char *path)
{
	char stamp[600];
	return archive_stamp(path, stamp, sizeof(stamp)) ? safe_name(stamp, NULL) : SAFE_NAME_UNREADABLE;
}

static BB_MENU_CODE void remove_archive_stamp(const char *path, char *scratch, size_t cap)
{
	const char *name = strrchr(path, '/');
	char normal[64];
	if (name && staged_name(name + 1, normal) && archive_stamp(path, scratch, cap))
		remove(scratch);
}

static BB_MENU_CODE bool drop_archived_file(const char *path, char scratch[620])
{
	if (checked_remove(path)) return false;
	snprintf(scratch, 620, "%s.time", path);
	remove(scratch);
	remove_archive_stamp(path, scratch, 620);
	return true;
}

typedef struct { char (*names)[68]; int n, cap; bool ok, marker_seen; } scan_aux;
typedef struct { const char *dir; bool *sidecars, *ok, any_staged; hist_entry_t *all; int n, cap; scan_aux aux; } scan_state;

static PSX3D_COLD void scan_aux_add(scan_aux *aux, const char *name)
{
	if (!strcmp(name, ".start-over")) { aux->marker_seen = true; return; }
	size_t len = strlen(name);
	if (len < 5 || (strcmp(name + len - 4, ".thm") && strcmp(name + len - 5, ".kept"))) return;
	if (!aux->ok || len >= sizeof(aux->names[0])) { aux->ok = false; return; }
	if (aux->n == aux->cap) {
		int next = aux->cap ? aux->cap * 2 : 16;
		char (*more)[68] = realloc(aux->names, (size_t)next * sizeof(*more));
		if (!more) { aux->ok = false; return; }
		aux->names = more; aux->cap = next;
	}
	memcpy(aux->names[aux->n++], name, len + 1);
}

static PSX3D_COLD bool scan_aux_has_ext(const scan_aux *aux, const char *base, size_t blen, const char *ext)
{
	size_t elen = strlen(ext);
	for (int i = 0; i < aux->n; i++)
		if (strlen(aux->names[i]) == blen + elen && !memcmp(aux->names[i], base, blen) && !memcmp(aux->names[i] + blen, ext, elen))
			return true;
	return false;
}

static PSX3D_COLD void scan_visit(scan_state *st, const char *name,
	bool size_known, bool is_dir, uint64_t file_size, bool regular_name)
{
	if (st->sidecars) {
		const char *dot = strchr(name, '.');
		if (dot && strchr(dot + 1, '.') && strcmp(name, "..") && strlen(name) > 9 && name[8] == '-' &&
		    (!strncmp(name + 9, "session-", 8) || !strncmp(name + 9, "day-", 4) || !strncmp(name + 9, "pin-", 4)))
			*st->sidecars = true;
	}
	scan_aux_add(&st->aux, name);
	char normal[64];
	bool staged = staged_name(name, normal);
	hist_entry_t e = {0};
	if (!parse(staged ? normal : name, &e) || (staged && !continue_entry(&e))) return;
	if (!fs_path_join(e.path, sizeof(e.path), st->dir, name)) { *st->ok = false; return; }
	if (staged) st->any_staged = true;
	if (!regular_name || staged) {
		if (size_known) {
			if (is_dir) { *st->ok = false; return; }
			e.size = (long)file_size;
		} else {
			struct stat sb;
			if (stat(e.path, &sb) || !S_ISREG(sb.st_mode)) { *st->ok = false; return; }
			e.size = (long)sb.st_size;
		}
	}
	if (st->n == st->cap) {
		int next = st->cap ? st->cap * 2 : 16;
		hist_entry_t *more = realloc(st->all, (size_t)next * sizeof(*more));
		if (!more) { *st->ok = false; return; }
		st->all = more; st->cap = next;
	}
	st->all[st->n++] = e;
}

static PSX3D_COLD void scan_finish(scan_state *st, bool *held, bool skip_plain)
{
	char marker[SAFE_PATH_CAP], normal[64], thm[620];
	if (held && st->aux.marker_seen) *held = true;
	archive_record *record = held && *held && st->any_staged && archive_path(st->dir, marker) ? archive_read(marker, NULL) : NULL;
	for (int i = 0; *st->ok && i < st->n; i++) {
		hist_entry_t *e = &st->all[i];
		const char *base = strrchr(e->path, '/');
		base = base ? base + 1 : e->path;
		size_t blen = strlen(base);
		bool staged = staged_name(base, normal);
		if (skip_plain && !staged) continue;
		if (staged) {
			bool pub = (st->aux.ok && blen + sizeof(".kept") <= sizeof(st->aux.names[0]))
				? scan_aux_has_ext(&st->aux, base, blen, ".kept")
				: archive_published(e->path) == SAFE_NAME_PRESENT;
			e->archive_held = (record && archive_names(record, normal)) || !pub;
			if (held && e->archive_held) *held = true;
		}
		if (st->aux.ok && blen + sizeof(".thm") <= sizeof(st->aux.names[0])) {
			e->thumb = scan_aux_has_ext(&st->aux, base, blen, ".thm");
		} else {
			struct stat sb;
			snprintf(thm, sizeof(thm), "%s.thm", e->path);
			e->thumb = stat(thm, &sb) == 0;
			if (!e->thumb && errno != ENOENT) *st->ok = false;
		}
	}
	safe_release(record);
}

#ifdef __3DS__
/* Read one backup group from the SD service in batches of HISTORY_DIR_BATCH:
 * name, directory flag and file size arrive together (zero per-entry stat()).
 * Returns 1 handled (found or absent), 0 to fall back to POSIX opendir. */
static PSX3D_COLD int scan_dir_sd(const char *dir, scan_state *st, bool *missing)
{
	if (strncmp(dir, "sdmc:/", 6)) return 0;
	struct { FS_DirectoryEntry entries[HISTORY_DIR_BATCH]; uint16_t path[600]; char name[768]; } *w = malloc(sizeof(*w));
	if (!w) return 0;
	ssize_t units = utf8_to_utf16(w->path, (const uint8_t *)(dir + 5), 599);
	FS_Archive arc; Handle dh;
	if (units <= 0 || units >= 600 || !checkpoint() ||
	    R_FAILED(FSUSER_OpenArchive(&arc, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) { free(w); return 0; }
	w->path[units] = 0;
	safe_observe_io("history:opendir", dir, true);
	Result rc = FSUSER_OpenDirectory(&dh, arc, fsMakePath(PATH_UTF16, w->path));
	if (R_FAILED(rc)) {
		FSUSER_CloseArchive(arc); free(w);
		if (R_DESCRIPTION(rc) == RD_NOT_FOUND) { *missing = true; return 1; }
		return 0;
	}
	while (*st->ok) {
		u32 count = 0;
		if (!checkpoint()) { *st->ok = false; break; }
		safe_observe_io("history:readdir", dir, true);
		if (R_FAILED(FSDIR_Read(dh, &count, HISTORY_DIR_BATCH, w->entries)) || count > HISTORY_DIR_BATCH) { *st->ok = false; break; }
		if (!count) break;
		safe_worker_note(count);
		for (u32 i = 0; *st->ok && i < count; i++) {
			ssize_t len = utf16_to_utf8((uint8_t *)w->name, w->entries[i].name, sizeof(w->name) - 1);
			if (len <= 0 || len >= (ssize_t)sizeof(w->name)) { *st->ok = false; break; }
			w->name[len] = 0;
			if (!strcmp(w->name, ".") || !strcmp(w->name, "..")) continue;
			bool is_dir = (w->entries[i].attributes & FS_ATTRIBUTE_DIRECTORY) != 0;
			scan_visit(st, w->name, true, is_dir, w->entries[i].fileSize, st->sidecars && !is_dir);
		}
	}
	safe_observe_io("history:closedir", dir, true);
	if (R_FAILED(FSDIR_Close(dh))) *st->ok = false;
	if (R_FAILED(FSUSER_CloseArchive(arc))) *st->ok = false;
	free(w);
	return 1;
}
#endif

static int newest_first(const void *a, const void *b)
{
	(void)checkpoint();
	const hist_entry_t *x = a, *y = b;
	return x->seq < y->seq ? 1 : x->seq > y->seq ? -1 : 0;
}

// every entry of a group, newest first, in a new array (count in *n)
static __attribute__((noinline, section(".bb_menu.text.scan_dir"))) HIST_COLD
hist_entry_t *scan_dir(const char *dir, int *n, bool *complete, bool *held, bool *sidecars)
{
	if (complete) *complete = false;
	*n = 0;
	bool ok = true;
	scan_state st = { .dir = dir, .sidecars = sidecars, .ok = &ok, .aux = { .ok = true } };
#ifdef __3DS__
	bool missing = false;
	if (scan_dir_sd(dir, &st, &missing)) {
		if (missing) { if (complete) *complete = true; return NULL; }
		goto done;
	}
#endif
	DIR *d = opendir(dir);
	if (!d) {
		struct stat sb;
		if (complete && errno == ENOENT && stat(dir, &sb) && errno == ENOENT) *complete = true;
		return NULL;
	}
	struct dirent *de;
	while ((errno = 0, (de = readdir_at(d, dir)))) {
		if (!checkpoint()) { ok = false; break; }
		scan_visit(&st, de->d_name, false, false, 0, sidecars && de->d_type == DT_REG);
	}
	if (!de && errno) ok = false;
	if (closedir_at(d, dir)) ok = false;
#ifdef __3DS__
done:
#endif
	scan_finish(&st, held, sidecars != NULL);
	free(st.aux.names);
	if (!ok && held) *held = true;
	if (complete) *complete = ok;
	*n = st.n;
	if (*n) qsort(st.all, *n, sizeof(*st.all), newest_first);
	return st.all;
}

static hist_entry_t *scan(const char *group, int *n, bool *complete, bool *held)
{
	char dir[600];
	if (held) *held = false;
	if (history_dir(dir, sizeof dir, group)) {
		char marker[SAFE_PATH_CAP];
		if (held && !archive_path(dir, marker)) *held = true;
		return scan_dir(dir, n, complete, held, NULL);
	}
	*n = 0;
	if (complete) *complete = false;
	return NULL;
}

/* The board moved the previous generation out of .bak. Only Pause Undo
 * needs this lookup. The caller verifies the recorded CRC before writing. */
BB_MENU_CODE bool history_last_save(const char *group,const char *ext,hist_entry_t *out)
{
 int n;
 bool complete,found=false;
 hist_entry_t *all=scan_reusable_group(group,&n,&complete);
 if(complete)for(int i=0;i<n;i++){
  if(all[i].kind==HIST_SAVE && !strcmp(all[i].ext,ext)){
   *out=all[i];
   found=true;
   break;
  }
 }
 free(all);
 return found;
}

static BB_MENU_CODE int list_group(const char *group, int cards, const char *ext, hist_entry_t *out, int max)
{
	int n, k = 0;
	bool complete;
	hist_entry_t *all = scan(group, &n, &complete, NULL);
	if (!complete) k = -1;
	else for (int i = 0; i < n && k < max; i++)
		if ((!ext || !strcmp(all[i].ext, ext)) && (cards==2 ?
            !all[i].archive_held && (hist_is_card(all[i].kind) || (battery_entry(&all[i]) && all[i].kind==HIST_SAVE)) :
            hist_is_card(all[i].kind)==cards)) out[k++]=all[i];
	free(all);
	return k;
}

BB_MENU_CODE int history_game_saves(const char *group,const char *ext,hist_entry_t *out,int max)
{ return list_group(group,2,ext,out,max); }
int history_list(const char *group, bool cards, hist_entry_t *out, int max)
{
	return list_group(group, cards, NULL, out, max);
}

#if BB_PS1_FOLDERS
BB_MENU_CODE int history_list_card(const char *group, const char *ext, hist_entry_t *out, int max)
{
	return list_group(group, true, ext, out, max);
}
#endif

static bool drop_entry(const hist_entry_t *e, bool sidecars)
{
	char thm[620];
	bool removed;
	if (sidecars) {
		removed = drop_archived_file(e->path, thm);
		if (removed) {
			snprintf(thm, sizeof(thm), "%s.thm", e->path);
			remove(thm);
		}
	} else removed = !checked_remove(e->path);
	if(!quiet_writer)
	log_printf(removed ? "backups: dropped %s\n" : "backups: could not drop %s\n", e->path);
	return removed;
}


static BB_MENU_CODE int budget_error(void){return errno;}
static BB_MENU_CODE bool removed_group(const char *parent,const char *name)
{return history_group_level(parent,name)==HISTORY_REMOVED_LEVEL;}
static const bb_budget_io budget_io BB_MENU_DATA={
 history_opendir,history_readdir,history_closedir,history_stat,budget_error,fs_path_join,
 checkpoint,removed_group,archive_path,scan_dir,drop_entry,
#ifdef __3DS__
 history_sd_list_dir
#else
 NULL
#endif
};
#ifdef __3DS__
static BB_MENU_CODE const bb_budget_api *budget_api(void)
{
 const bb_resident_exports *e=bb_resident_exports_get();
 return e?e->history_budget:NULL;
}
#else
#include "../../modules/resident/history_budget.c"
static const bb_budget_api *budget_api(void)
{
 static const bb_budget_api api={mod_history_quick,mod_history_trim,mod_history_entries};
 return &api;
}
#endif
static BB_MENU_CODE bool trim_entries(hist_entry_t *all,int n,const char *keep,const char *spare,bool sidecars)
{
 const bb_budget_api *api=budget_api();
 return api && api->entries(&budget_io,all,n,keep,spare,sidecars);
}

static HIST_COLD void trim(const char *group, const char *keep, const char *spare)
{
	int n;
	bool complete, held;
	hist_entry_t *all = scan(group, &n, &complete, &held);
	if (complete) trim_entries(all, n, keep, spare, true);
	free(all);
}

static BB_MENU_CODE bool quick_bytes(const char *parent,unsigned long long *bytes)
{
 const bb_budget_api *api=budget_api();
 if(!api)return false;
#ifdef __3DS__
 history_sd_list_ctx *ctx=malloc(sizeof(*ctx));
 if(!ctx || !checkpoint() || R_FAILED(FSUSER_OpenArchive(&ctx->archive,ARCHIVE_SDMC,fsMakePath(PATH_EMPTY,"")))){
  free(ctx);
  return false;
 }
 sd_list_active=ctx;
 bool ok=api->quick(&budget_io,bound_is_progress(parent),bytes);
 sd_list_active=NULL;
 if(R_FAILED(FSUSER_CloseArchive(ctx->archive)))ok=false;
 free(ctx);
 return ok;
#else
 return api->quick(&budget_io,bound_is_progress(parent),bytes);
#endif
}

static BB_MENU_CODE HIST_COLD void enforce_budget(const char *keep, const char *spare, const char *parent)
{
	uint32_t gen = history_gen();
 unsigned long long total=0;
 if(!quick_bytes(parent,&total))return;
#ifdef __3DS__
	/* A complete count including cards and sidecars can only overestimate
	 * the state budget. Anything uncertain still uses the exact inventory. */
	unsigned long long sd_bytes = total;
#if !defined(BB_DEV_REMOTE) || BB_DEV_REMOTE
	u64 sd_start = svcGetSystemTick();
	bool sd_ok = history_sd_bound(parent, &sd_bytes);
	bool sd_fits = sd_ok && sd_bytes <= HIST_BUDGET;
	log_printf("history: sd_fits ok=%d fits=%d bytes=%llu us=%lu\n", sd_ok, sd_fits, sd_bytes,
		(unsigned long)((svcGetSystemTick() - sd_start) / (SYSCLOCK_ARM11 / 1000000)));
#else
	bool sd_fits = history_sd_bound(parent, &sd_bytes) && sd_bytes <= HIST_BUDGET;
#endif
	if (sd_fits) { bound_store(parent, sd_bytes, gen); return; }
#endif
 if(budget_api()->trim(&budget_io,keep,spare,parent,now(),&total))bound_store(parent,total,gen);
}

/* The record is published before moving anything. A moved filename carries
 * its own protection if the record's directory entry disappears. */
static BB_MENU_CODE bool archive_path(const char *dir, char path[SAFE_PATH_CAP])
{
	return fs_path_join(path, SAFE_PATH_CAP, dir, ".start-over") &&
	       strlen(path) + sizeof(".tmp") <= SAFE_PATH_CAP;
}

static BB_MENU_CODE safe_name_t archive_staged(const char *dir, char *name, size_t cap)
{
	DIR *d = opendir(dir);
	if (!d) return errno == ENOENT ? SAFE_NAME_ABSENT : SAFE_NAME_UNREADABLE;
	safe_name_t result = SAFE_NAME_ABSENT;
	struct dirent *entry;
	while ((entry = readdir_at(d, dir))) {
		char candidate[64];
		if (!staged_name(entry->d_name, candidate)) continue;
		size_t length = strlen(candidate);
		if (length > 4 && !strcmp(candidate + length - 4, ".thm")) candidate[length - 4] = 0;
		hist_entry_t item;
		if (!parse(candidate, &item) || !continue_entry(&item)) continue;
		char path[600];
		if (!fs_path_join(path, sizeof(path), dir, entry->d_name)) {
			result = SAFE_NAME_UNREADABLE;
			break;
		}
		safe_name_t published = archive_published(path);
		if (published == SAFE_NAME_PRESENT) continue;
		if (published == SAFE_NAME_UNREADABLE) {
			result = published;
			break;
		}
		if (name && strlen(entry->d_name) >= cap) result = SAFE_NAME_UNREADABLE;
		else {
			if (name) strcpy(name, entry->d_name);
			result = SAFE_NAME_PRESENT;
		}
		break;
	}
	if (!entry && errno) result = SAFE_NAME_UNREADABLE;
	if (closedir_at(d, dir)) return SAFE_NAME_UNREADABLE;
	return result;
}

static BB_MENU_CODE bool archive_marker_at(const char *dir)
{
	char path[SAFE_PATH_CAP];
	struct stat st;
	return !archive_path(dir, path) || !stat(path, &st) || errno != ENOENT;
}

static BB_MENU_CODE bool archive_pending_at(const char *dir)
{ return archive_marker_at(dir) || archive_staged(dir, NULL, 0) != SAFE_NAME_ABSENT; }

BB_MENU_CODE bool history_archive_pending(const char *group)
{
	char dir[600];
	return !history_dir(dir, sizeof dir, group) || archive_pending_at(dir);
}

static BB_MENU_CODE bool archive_protects_at(const char *dir, const char *name)
{
	char path[SAFE_PATH_CAP], normal[64], slot[600];
	if (!staged_name(name, normal)) return false;
	if (!fs_path_join(slot, sizeof(slot), dir, name) || archive_published(slot) != SAFE_NAME_PRESENT ||
	    !archive_path(dir, path)) return true;
	archive_record *record = archive_marker_at(dir) ? archive_read(path, NULL) : NULL;
	bool held = record && archive_names(record, normal);
	safe_release(record);
	return held;
}

BB_MENU_CODE bool history_archive_protects(const char *group, const hist_entry_t *entry)
{
	if (!continue_entry(entry)) return false;
	const char *name = strrchr(entry->path, '/');
	char dir[600];
	return !name || !history_dir(dir, sizeof dir, group) || archive_protects_at(dir, name + 1);
}

BB_MENU_CODE bool history_can_swap(const char *path, const char *group,
	const hist_entry_t *entry, unsigned *present)
{
	if (history_archive_protects(group, entry)) return false;
	safe_name_t names = safe_candidates(path, present);
	return names != SAFE_NAME_UNREADABLE && (!*present || (*present & (1u << SAFE_CURRENT)));
}

static BB_MENU_CODE uint32_t archive_checksum(const archive_record *record)
{
	const unsigned char *data = (const unsigned char *)record;
	uint32_t hash = 2166136261u;
	for (size_t i = 0; i < offsetof(archive_record, checksum); i++)
		hash = (hash ^ data[i]) * 16777619u;
	return hash;
}

static BB_MENU_CODE bool archive_record_valid(const void *data, size_t size)
{
	const archive_record *r = data;
	return size == sizeof(*r) && r->magic == ARCHIVE_MAGIC && r->checksum == archive_checksum(r);
}

static const safe_format_t archive_format BB_MENU_CONST = {
	.size = sizeof(archive_record), .deep = archive_record_valid,
};

static BB_MENU_CODE archive_record *archive_read(const char *path, safe_outcome_t *outcome)
{
	safe_info_t info;
	archive_record *r = safe_load(path, &archive_format, (1u << SAFE_BACKUP) | (1u << SAFE_TEMP), &info);
	if (outcome) *outcome = r && info.weak ? SAFE_DAMAGED : info.outcome;
	if (!r || !info.weak) return r;
	safe_release(r);
	return NULL;
}

/* Ordinary backups can still be written during an interrupted Start over.
 * Skip every sequence reserved by the journal before picking a name. */
static BB_MENU_CODE bool archive_sequence(const char *dir, unsigned *seq)
{
	char path[SAFE_PATH_CAP];
	if (!archive_path(dir, path)) return false;
	struct stat st;
	if (stat(path, &st) && errno == ENOENT) return true;
	safe_outcome_t outcome;
	archive_record *r = archive_read(path, &outcome);
	/* The normal inventory sees files that have already moved. A lost
	 * record cannot reserve names for copies that still live in the slot. */
	if (!r) return outcome == SAFE_ABSENT || outcome == SAFE_DAMAGED;
	bool ok = true;
	for (unsigned i = 0; i < ARCHIVE_COPIES && ok; i++) {
		const archive_item *file = &r->item[i];
		if (file->bytes < 0) continue;
		hist_entry_t e;
		ok = memchr(file->name, 0, sizeof(file->name)) && parse(file->name, &e);
		if (ok && e.seq >= *seq) *seq = e.seq + 1;
	}
	safe_release(r);
	return true;
}

static bool available(const char *path)
{
	struct stat st;
	return stat(path, &st) && errno == ENOENT;
}

static bool next_path(const char *dir, unsigned seq, hist_kind_t kind, const char *ext,
	time_t when, char *out, size_t len)
{
	char name[160];
	int w = snprintf(name, sizeof(name), BBP_BACKUP_NAME_FMT, seq, kind_name[kind], (long long)when, ext);
	if (seq > 99999999 || w <= 0 || (size_t)w >= sizeof(name) || !fs_path_join(out,len,dir,name))
		return false;
	char thm[620];
	w = snprintf(thm, sizeof(thm), "%s.thm", out);
	return w > 0 && (size_t)w < sizeof(thm) && available(out) && available(thm);
}

static PSX3D_COLD unsigned next_archive_sequence(const char *group, const char *dir)
{
	int n;
	bool complete, held = false;
	hist_entry_t *all = scan(group, &n, &complete, &held);
	unsigned seq = n ? all[0].seq + 1 : 1;
	free(all);
	if (!complete) return 0;
	if (!n) {
		mkdir(history_root(group), 0777);
		mkdir(dir, 0777);
		struct stat st;
		if (stat(dir, &st) || !S_ISDIR(st.st_mode)) return 0;
	}
	/* An incomplete inventory cannot safely assign a new destination.
	 * If the complete scan saw no .start-over marker, skip re-statting it. */
	return !held || archive_sequence(dir, &seq) ? seq : 0;
}

static BB_MENU_CODE bool next_dir(const char *group, hist_kind_t kind, const char *ext, char dir[600])
{
	const char *leaf = group ? history_leaf(group) : NULL;
	if (!leaf || !*leaf || !strcmp(leaf,".") || !strcmp(leaf,"..") || strchr(leaf, '/') ||
	    !ext || ext[0]!='.' || !ext[1] || strlen(ext)>=sizeof(((hist_entry_t *)0)->ext) ||
	    strchr(ext+1,'.') || strchr(ext,'/') || (unsigned)kind >= HIST_KINDS)
		return false;
	return history_dir(dir, 600, group);
}

bool history_next(const char *group, hist_kind_t kind, const char *ext, time_t when, char *out, size_t len)
{
	char dir[600];
	if (!next_dir(group, kind, ext, dir)) return false;
	if (!when) when = now();
	const char *parent = history_root(group);
    if(session_group_valid && !strcmp(group,session_group) && !hist_is_card(kind)) {
        unsigned seq=session_count?session_entries[0].seq+1:1;
        if(!session_count){mkdir(parent, 0777);mkdir(dir, 0777);}   /* a first-played game: no folder yet */
        if(next_path(dir,seq,kind,ext,when,out,len))return true;
        session_group_valid=false;
    }
	unsigned seq = next_archive_sequence(group, dir);
	return seq && next_path(dir,seq,kind,ext,when,out,len);
}

void history_added(const char *group, const char *path) { history_added_sparing(group, path, NULL); }

// A file made for history_added that is not wanted after all: gone with its thumbnail, the ring as it was
void history_discard(const char *path)
{
	hist_entry_t e = {0};
	snprintf(e.path, sizeof(e.path), "%s", path);
	drop_entry(&e, true);
}

/* spare: one entry (or NULL) this addition's retention must not drop: the caller is about to read it (a restore's safety copy) */
void history_added_sparing(const char *group, const char *path, const char *spare)
{
    group = history_resolve(group);
    if(spare)session_group_valid=false;   /* the cached ring knows nothing of a spared entry: this addition trims from the folder */
    /* Account before trimming, including any thumbnail. Fail closed on I/O
     * errors or exhaustion: the original global enforcement takes over. */
    const char *parent = history_root(group);
    bool bounded = bound_valid_for(parent);
    bool cached = session_group_valid && !strcmp(group,session_group);
    long size = -1;
    if (cached || bounded) {
        struct stat st;
        if (!stat(path, &st) && S_ISREG(st.st_mode)) size = (long)st.st_size;
    }
    if (bounded) {
        bounded = false;
        if (size >= 0) {
            char thm[620]; struct stat st;
            session_bound += (unsigned long long)size;
            snprintf(thm, sizeof(thm), "%s.thm", path);
            if (stat(thm, &st) == 0) session_bound += (unsigned long long)st.st_size;
            else if (errno != ENOENT) session_bound = HIST_BUDGET + 1ULL;
            bounded = session_bound <= HIST_BUDGET;
        }
        if (!bounded) session_bound_valid = false;
    }
    const char *name=strrchr(path,'/');
    hist_entry_t entry={0};
    bool known=name && parse(name+1,&entry);
    if(cached) {
        if(size >= 0 && known && !hist_is_card(entry.kind) && !battery_entry(&entry) &&
           (!session_count || hist_auto(entry.kind)==hist_auto(session_entries[0].kind)) && strlen(path)<sizeof(entry.path)) {
            strcpy(entry.path,path);
            entry.size = size;
            if (state_ring_cached_full(session_entries, session_count, size) &&
                !drop_entry(&session_entries[--session_count], true)) session_group_valid = false;
            memmove(session_entries+1,session_entries,session_count*sizeof(entry));
            session_entries[0]=entry;session_count++;
        } else {session_group_valid=false;trim(group,path,spare);}
    } else trim(group,path,spare);
    if (bounded) {
#if defined(__3DS__) && (!defined(BB_DEV_REMOTE) || BB_DEV_REMOTE)
        if (!quiet_writer && (!known || !hist_is_card(entry.kind)))
            log_printf("history: sd_fits cached=1 bytes=%llu\n", session_bound);
#endif
        return;
    }
    session_group_valid=false;
    if(!known || !hist_is_card(entry.kind))enforce_budget(path, spare, parent);
}

/* Archive writers are serialized. SD/FAT additionally refuses rename onto
 * an existing file. Never attempt a rename when the destination is unknown. */
static bool move_into_free_name(const char *from, const char *to)
{
	return available(to) && !rename(from, to);
}

static bool archived_file(const char *path, off_t size)
{
	struct stat st;
	return !stat(path, &st) && S_ISREG(st.st_mode) && st.st_size == size;
}

static bool archive_present(const char *to, const struct stat *state, bool has_picture,
	const char *thm, const struct stat *picture)
{
	return archived_file(to, state->st_size) && (!has_picture || archived_file(thm, picture->st_size));
}

static HIST_COLD bool adopt(const char *group, hist_kind_t kind, const char *ext, const char *file, const char *thm,
	time_t when, hist_entry_t *out, const char *spare)
{
	char to[600], to_thm[620];
	struct stat state, picture;
	if (!file || stat(file, &state) || !S_ISREG(state.st_mode))
		return false;
	bool has_picture = thm && !stat(thm, &picture);
	if (thm && (has_picture ? !S_ISREG(picture.st_mode) : errno != ENOENT))
		return false;
	if (!when)
		when = now();
	hist_entry_t entry = {0};
	if (!history_next(group, kind, ext, when, to, sizeof(entry.path)) || !move_into_free_name(file, to)) {
		log_printf("backups: could not keep %s in %s/%s\n", file, history_root(group), group);
		return false;
	}
	snprintf(to_thm, sizeof(to_thm), "%s.thm", to);
	bool picture_moved = has_picture && move_into_free_name(thm, to_thm);
	if ((!has_picture || picture_moved) && archive_present(to, &state, has_picture, to_thm, &picture)) {
		history_added_sparing(group, to, spare);
		if (archive_present(to, &state, has_picture, to_thm, &picture)) {
			parse(strrchr(to, '/') + 1, &entry);
			strcpy(entry.path, to);  // fits: history_next checked it
			entry.size = (long)state.st_size;
			entry.thumb = picture_moved;
			if (out) *out = entry;
			log_printf("backups: kept %s as %s\n", file, to);
			return true;
		}
	}
	/* A metadata or retention failure cannot authorize the caller to delete
	 * its other copies. Restore the old names if possible. */
	session_group_valid = session_bound_valid = false;
	bool restored = move_into_free_name(to, file);
	if (restored && picture_moved)
		restored = move_into_free_name(to_thm, thm);
	log_printf("backups: archive failed for %s (%s, destination %s)\n", file,
		restored ? "original restored" : "check both names", to);
	return false;
}

static BB_MENU_CODE safe_name_t archive_stat(const char *path, int64_t *bytes)
{
	struct stat st;
	if (stat(path, &st)) return errno == ENOENT ? SAFE_NAME_ABSENT : SAFE_NAME_UNREADABLE;
	if (!S_ISREG(st.st_mode) || st.st_size < 0) return SAFE_NAME_UNREADABLE;
	*bytes = st.st_size;
	return SAFE_NAME_PRESENT;
}

static BB_MENU_CODE bool archive_slot(const char *dir, const char *name, char *out, size_t cap)
{
	if (name[0] < '0' || name[0] > '9' || !fs_path_join(out, cap, dir, name)) return false;
	out[strlen(dir) + 1] += 'A' - '0';
	return true;
}

static BB_MENU_CODE safe_name_t archive_destination(const char *dir, const char *name)
{
	char slot[600];
	if (!archive_slot(dir, name, slot, sizeof(slot))) return SAFE_NAME_UNREADABLE;
	safe_name_t state = safe_name(slot, NULL);
	if (state != SAFE_NAME_ABSENT) return state;
	state = archive_published(slot);
	if (state != SAFE_NAME_ABSENT) return state;
	strcat(slot, ".thm");
	return safe_name(slot, NULL);
}

static BB_MENU_CODE HIST_COLD bool archive_plan(const char *group, const char *ext, const char *marker, const char *dir,
	const hist_copy copies[ARCHIVE_COPIES], archive_record *plan)
{
	memset(plan, 0, sizeof(*plan));
	if (strlen(copies[ARCHIVE_COPIES - 1].path) >= sizeof(plan->source)) return false;
	strcpy(plan->source, copies[ARCHIVE_COPIES - 1].path);
	unsigned seq = 0;
	for (unsigned i = 0; i < ARCHIVE_COPIES; i++) {
		archive_item *item = &plan->item[i];
		const hist_copy *copy = &copies[i];
		int64_t bytes = -1, picture = -1;
		safe_name_t state = archive_stat(copy->path, &bytes);
		if (state == SAFE_NAME_UNREADABLE) return false;
		item->bytes = state == SAFE_NAME_PRESENT ? bytes : -1;
		item->picture = -1;
		if (state == SAFE_NAME_ABSENT) continue;
		if (copy->thumbnail && archive_stat(copy->thumbnail, &picture) == SAFE_NAME_UNREADABLE) return false;
		item->picture = picture;
		char to[sizeof(((hist_entry_t *)0)->path)];
		time_t saved = copy->saved ? copy->saved : now();
		if (!seq) {
			hist_entry_t first;
			if (!history_next(group, copy->kind, ext, saved, to, sizeof(to)) ||
			    !parse(strrchr(to, '/') + 1, &first)) return false;
			seq = first.seq;
		} else if (!next_path(dir, seq, copy->kind, ext, saved, to, sizeof(to))) return false;
		const char *name = strrchr(to, '/') + 1;
		/* A cut during the thumbnail move can leave a reserved name with
		 * no matching state. Keep that picture without using its name. */
		safe_name_t destination;
		while ((destination = archive_destination(dir, name)) == SAFE_NAME_PRESENT) {
			if (!next_path(dir, ++seq, copy->kind, ext, saved, to, sizeof(to))) return false;
			name = strrchr(to, '/') + 1;
		}
		if (destination != SAFE_NAME_ABSENT) return false;
		if (strlen(name) >= sizeof(item->name)) return false;
		strcpy(item->name, name);
		seq++;
	}
	if (!seq && !archive_pending_at(dir)) return true;
	plan->magic = ARCHIVE_MAGIC;
	plan->checksum = archive_checksum(plan);
	FILE *f = safe_begin(marker);
	return f && safe_finish(f, marker, fwrite(plan, sizeof(*plan), 1, f) == 1 &&
	                       !fflush(f) && !fsync(fileno(f)));
}

/* Both components keep their reserved backup names. The completion stamp
 * releases their retention hold without renaming either component again. */
typedef enum { ARCHIVE_DONE, ARCHIVE_RETRY, ARCHIVE_STALE, ARCHIVE_CHANGED } archive_result;

static BB_MENU_CODE archive_result archive_move(const char *from, const char *staged, int64_t bytes)
{
	int64_t size = 0, old_size = 0;
	safe_name_t source = archive_stat(from, &old_size);
	safe_name_t target = archive_stat(staged, &size);
	if (source == SAFE_NAME_UNREADABLE || target == SAFE_NAME_UNREADABLE) return ARCHIVE_RETRY;
	if (source == SAFE_NAME_PRESENT) {
		if (old_size != bytes || target != SAFE_NAME_ABSENT) return ARCHIVE_CHANGED;
		if (!move_into_free_name(from, staged)) return ARCHIVE_RETRY;
	}
	target = archive_stat(staged, &size);
	if (target == SAFE_NAME_UNREADABLE) return ARCHIVE_RETRY;
	if (target == SAFE_NAME_ABSENT) return ARCHIVE_STALE;
	return size == bytes ? ARCHIVE_DONE : ARCHIVE_CHANGED;
}

static BB_MENU_CODE HIST_COLD archive_result archive_finish(const char *dir, const char *ext, const hist_copy *copies,
	const archive_record *plan, hist_entry_t *newest)
{
	if (!memchr(plan->source, 0, sizeof(plan->source)) ||
	    strcmp(plan->source, copies[ARCHIVE_COPIES - 1].path)) return ARCHIVE_STALE;
	for (unsigned i = 0; i < ARCHIVE_COPIES; i++) {
		const archive_item *item = &plan->item[i];
		const hist_copy *copy = &copies[i];
		if (item->bytes == -1) {
			safe_name_t state = safe_name(copy->path, NULL);
			if (state != SAFE_NAME_ABSENT) return state == SAFE_NAME_PRESENT ? ARCHIVE_STALE : ARCHIVE_RETRY;
			continue;
		}
		hist_entry_t e = {0};
		if (item->bytes < 0 || item->picture < -1 ||
		    !memchr(item->name, 0, sizeof(item->name)) || strchr(item->name, '/') ||
		    !parse(item->name, &e) || strcmp(e.ext, ext)) return ARCHIVE_STALE;
		if (!archive_slot(dir, item->name, e.path, sizeof(e.path))) return ARCHIVE_RETRY;
		e.size = (long)item->bytes;
		if (item->picture >= 0) {
			char thm[sizeof(e.path) + sizeof(".thm")];
			snprintf(thm, sizeof(thm), "%s.thm", e.path);
			if (!copy->thumbnail) return ARCHIVE_STALE;
			archive_result result = archive_move(copy->thumbnail, thm, item->picture);
			if (result != ARCHIVE_DONE) return result;
			e.thumb = true;
		}
		archive_result result = archive_move(copy->path, e.path, item->bytes);
		if (result != ARCHIVE_DONE) return result;
		if (newest) *newest = e;
	}
	return ARCHIVE_DONE;
}

/* Release the per-copy retention holds only after every recorded file has
 * verified. State and thumbnail stay together under the same backup name. */
static BB_MENU_CODE HIST_COLD bool archive_publish(const char *dir, hist_entry_t *newest)
{
	char name[64], normal[64], from[600], stamp[600];
	safe_name_t state;
	while ((state = archive_staged(dir, name, sizeof(name))) == SAFE_NAME_PRESENT) {
		int64_t bytes = 0;
		if (!fs_path_join(from, sizeof(from), dir, name) || !archive_stamp(from, stamp, sizeof(stamp)) ||
		    archive_stat(from, &bytes) != SAFE_NAME_PRESENT) return false;
		FILE *file = safe_begin(stamp);
		if (!file || !safe_finish(file, stamp, !fflush(file) && !fsync(fileno(file))) ||
		    safe_name(stamp, NULL) != SAFE_NAME_PRESENT) return false;
		hist_entry_t entry = {0};
		if (newest && staged_name(name, normal) && parse(normal, &entry) &&
		    (!newest->path[0] || entry.seq > newest->seq)) {
			if (strlen(from) >= sizeof(entry.path)) return false;
			strcpy(entry.path, from);
			entry.size = (long)bytes;
			strcat(from, ".thm");
			entry.thumb = safe_name(from, NULL) == SAFE_NAME_PRESENT;
			*newest = entry;
		}
	}
	return state == SAFE_NAME_ABSENT;
}

bool history_adopt(const char *group, hist_kind_t kind, const char *ext, const char *file, const char *thm,
	time_t when, hist_entry_t *out)
{ return adopt(group, kind, ext, file, thm, when, out, NULL); }
bool history_adopt_sparing(const char *group, hist_kind_t kind, const char *ext, const char *file, const char *thm,
	time_t when, hist_entry_t *out, const char *spare)
{ return adopt(group, kind, ext, file, thm, when, out, spare); }
BB_MENU_CODE HIST_COLD bool history_adopt_copies(const char *group,const char *ext,const hist_copy *copies,unsigned count,hist_entry_t *newest)
{
	/* Start over and all archive writers are serialized. Invalidate cached
	 * sequences before recording any new destinations. */
	session_group_valid = session_bound_valid = false;
	if (newest) newest->path[0] = 0;
	char dir[600], marker[SAFE_PATH_CAP];
	const char *leaf = group ? history_leaf(group) : NULL;
	if (count != ARCHIVE_COPIES || !leaf || !*leaf || !strcmp(leaf, ".") || !strcmp(leaf, "..") ||
	    strchr(leaf, '/') || !history_dir(dir, sizeof dir, group) ||
	    !archive_path(dir, marker)) return false;
	safe_outcome_t outcome;
	archive_record *plan = archive_read(marker, &outcome);
	if (!plan && outcome != SAFE_ABSENT && outcome != SAFE_DAMAGED) return false;
	archive_result result = plan ? archive_finish(dir, ext, copies, plan, newest) : ARCHIVE_STALE;
	safe_release(plan);
	if (result == ARCHIVE_RETRY) return false;
	if (result != ARCHIVE_DONE) {
		/* Inconsistency is not permission to remove a file. Reserve new
		 * names for the live copies and leave the staged copies in place. */
		archive_record replacement;
		if (!archive_plan(group, ext, marker, dir, copies, &replacement)) return false;
		/* The previous bytes could not be verified. Keep the replacement
		 * intact and require another explicit Start over before proceeding. */
		if (result == ARCHIVE_CHANGED) {
			log_printf("backups: a Start over copy could not be verified for %s\n", group);
			return false;
		}
		if (replacement.magic) {
			plan = archive_read(marker, NULL);
			if (!plan) return false;
			result = archive_finish(dir, ext, copies, plan, newest);
			safe_release(plan);
			if (result != ARCHIVE_DONE) return false;
		}
	}
	return archive_publish(dir, newest) && (!checked_remove(marker) || errno == ENOENT);
}

bool history_add(const char *group, hist_kind_t kind, const char *ext, const void *data, size_t size)
{
	char to[600];
	safe_format_t fmt = { .size = size };
	if (!history_next(group, kind, ext, 0, to, sizeof(((hist_entry_t *)0)->path)) || !safe_write(to, &fmt, data, false))
		return false;
	history_added(group, to);
	return true;
}

/* The launch owns the group until both publications finish. Verify the
 * published name and size before letting it displace an older copy. */
static BB_MENU_CODE bool publish_card(hist_entry_t *all, int n, const char *parent, const char *dir, hist_kind_t kind,
	const char *ext, const void *data, size_t size, bool sidecars)
{
	unsigned seq = n ? all[0].seq + 1 : 1;
	hist_entry_t e = {0};
	safe_format_t fmt = { .size = size };
	if (!seq || !next_path(dir, seq, kind, ext, now(), e.path, sizeof(e.path)) ||
	    !safe_write(e.path, &fmt, data, false)) return false;
	if (bound_valid_for(parent)) { session_bound += size; if (session_bound > HIST_BUDGET) session_bound_valid = false; }
	session_group_valid = false;
	if (!archived_file(e.path, size) || !parse(strrchr(e.path, '/') + 1, &e)) return false;
	memmove(all + 1, all, n * sizeof(*all));
	all[0] = e;
	return trim_entries(all, n + 1, e.path, NULL, sidecars);
}

enum { CARD_LIST_MAX = 2 * (1 + HIST_CARD_DAYS + HIST_CARD_PINS) };

static BB_MENU_CODE bool copied_today(const hist_entry_t *all, int n, const char *ext, long today)
{
	int cards = 0;
	for (int i = 0; i < n; i++) {
		if (!hist_is_card(all[i].kind)) continue;
		bool match = !strcmp(all[i].ext, ext);
		if (BB_PS1_FOLDERS && !match) continue;
		if (++cards > CARD_LIST_MAX) break;
		if (match && all[i].kind == HIST_CARD_DAY) return day_of(all[i].when) == today;
	}
	return false;
}

BB_MENU_CODE HIST_COLD void history_card_start(const char *group, const char *ext, const void *data, size_t size)
{
	char dir[600];
	if (!next_dir(group, HIST_CARD_SESSION, ext, dir)) return;
	const char *parent = history_root(group);
	mkdir(parent, 0777);
	mkdir(dir, 0777);
	struct stat st;
	hist_entry_t *all = NULL;
	if (stat(dir, &st) || !S_ISDIR(st.st_mode)) goto daily;
	if (archive_marker_at(dir)) goto ordinary;
	int n;
	bool complete, held = false, sidecars = false;
	all = scan_dir(dir, &n, &complete, &held, &sidecars);
	if (!complete) goto daily;
	for (int i = 1; i < n; i++)
		if (all[i].seq == all[i-1].seq) held = true;
	hist_entry_t *room = held ? NULL : realloc(all, (n + 2) * sizeof(*all));
	if (!room) goto ordinary;
	all = room;
	if (!publish_card(all, n, parent, dir, HIST_CARD_SESSION, ext, data, size, sidecars)) goto daily;
	int kept = 0;
	for (int i = 0; i <= n; i++)
		if (all[i].path[0]) all[kept++] = all[i];
	if (!copied_today(all, kept, ext, day_of(now())))
		publish_card(all, kept, parent, dir, HIST_CARD_DAY, ext, data, size, sidecars);
	free(all);
	return;

ordinary:
	free(all);
	all = NULL;
	history_add(group, HIST_CARD_SESSION, ext, data, size);
daily:
	/* A failed publication, deletion or inventory leaves no trustworthy
	 * snapshot. Check the day independently, without retrying the session. */
	free(all);
	all = malloc(CARD_LIST_MAX * sizeof(*all));
	if (!all) return;
	long today = day_of(now());
	n = HISTORY_LIST_CARD(group, ext, all, CARD_LIST_MAX);
	bool copied = copied_today(all, n, ext, today);
	free(all);
	if (!copied) history_add(group, HIST_CARD_DAY, ext, data, size);
}

static BB_MENU_CODE bool allow_history_take(const hist_entry_t *entry, const char *file)
{
	char dir[sizeof(entry->path)];
	const char *end = strrchr(entry->path, '/');
	if (end && continue_entry(entry)) {
		size_t n = end - entry->path;
		memcpy(dir, entry->path, n);
		dir[n] = 0;
		if (archive_protects_at(dir, end + 1)) return false;
	}
	struct stat st;
	return stat(file, &st) && !rename(entry->path, file);
}

static BB_MENU_CODE void restore_archive_thumbnail(const char *path, const char *file)
{
	char from[620], to[620];
	snprintf(from, sizeof(from), "%s.thm", path);
	snprintf(to, sizeof(to), "%s.thm", file);
	remove(to);
	if (!rename(from, to) || errno == ENOENT) remove_archive_stamp(path, from, sizeof(from));
}

bool history_take(const hist_entry_t *e, const char *file)
{
	session_bound_valid = session_group_valid = false;
	if (!allow_history_take(e, file)) return false;
	restore_archive_thumbnail(e->path, file);
	return true;
}

/* A caller exclusively owns history until it is drained. Avoid its trim
 * diagnostics touching the main thread's log stream across APT close. */
bool history_add_quiet(const char *group,hist_kind_t kind,const char *ext,const void *data,size_t size)
{
    quiet_writer=true;
    bool ok=history_add(group,kind,ext,data,size);
    quiet_writer=false;
    return ok;
}
