// Crash-safe file replacement for player data (see safefile.h).
//
// Replace steps; a power cut between any two leaves a good copy:
//   1. write <name>.tmp completely and close it (the 3DS FS flushes on close)
//   2. remove <name>.bak                    (<name> still the old good file)
//      (or hand it to fmt->retire, which renames it into the history)
//   3. rename <name> -> <name>.bak          (old good file now the backup)
//      or, if <name> is damaged, or weak while the backup is good: rename it
//      -> <name>.bad, .bad2 ... (the backup stays; safe_park)
//   4. rename <name>.tmp -> <name>          (new file in place)
//   5. text files only: remove <name>.bak
// rename() never meets an existing <name>: on the 3DS it would delete it first (libctru's archive_rename deletes the
// target when the SD card answers "already exists"), hence 2 and 3; rename_new() is the rename that refuses instead.
#include "safefile.h"
#include "bb_paths.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
#include "bb_platform.h"
#endif
#ifdef __3DS__
#include "cold_code.h"
#include <malloc.h>
#include <minizip/unzip.h>
#define SAFE_COLD __attribute__((optimize("Oz")))
extern uint32_t bb_heap_available(void);
#else
#define SAFE_COLD
#include <time.h>
#include <unistd.h>
#define BB_MENU_CODE __attribute__((noinline))
#ifndef PSX3D_COLD
#define PSX3D_COLD
#endif
#ifndef BB_LATE_COLD
#define BB_LATE_COLD __attribute__((noinline))
#endif
#ifndef BB_LATE_BSS
#define BB_LATE_BSS
#define BB_LATE_CONST
#endif
#endif
/* A writer on another OS thread must never enter the importer's private
 * stack. libctru exposes a stable TLS address even for the main thread. */
#ifdef __3DS__
#include <3ds.h>
static void (*io_observer)(const char *,const char *,bool);
static void *checkpoint_thread;
static bool (*writer_checkpoint)(void *);
static void *writer_context;
void safe_set_checkpoint(bool (*fn)(void *),void *ctx)
{
 __atomic_store_n(&checkpoint_thread,NULL,__ATOMIC_RELEASE);
 writer_checkpoint=fn;writer_context=ctx;
 if(fn)__atomic_store_n(&checkpoint_thread,getThreadLocalStorage(),__ATOMIC_RELEASE);
}
bool safe_checkpoint(void)
{return !safe_read_cancelled(NULL) && (__atomic_load_n(&checkpoint_thread,__ATOMIC_ACQUIRE)!=getThreadLocalStorage() || !writer_checkpoint || writer_checkpoint(writer_context));}
#else
static _Thread_local void (*io_observer)(const char *,const char *,bool);
static _Thread_local bool (*writer_checkpoint)(void *);
static _Thread_local void *writer_context;
void safe_set_checkpoint(bool (*fn)(void *),void *ctx){writer_checkpoint=fn;writer_context=ctx;}
bool safe_checkpoint(void){return !safe_read_cancelled(NULL) && (!writer_checkpoint || writer_checkpoint(writer_context));}
#endif

#ifdef __3DS__
static void *read_thread;
static bool (*read_cancel)(void *);
static void *read_context;
#else
static _Thread_local bool (*read_cancel)(void *);
static _Thread_local void *read_context;
#endif

void safe_set_read_cancel(bool (*fn)(void *),void *ctx)
{
#ifdef __3DS__
 __atomic_store_n(&read_thread,NULL,__ATOMIC_RELEASE);
#endif
 read_cancel=fn;
 read_context=ctx;
#ifdef __3DS__
 if(fn)__atomic_store_n(&read_thread,getThreadLocalStorage(),__ATOMIC_RELEASE);
#endif
}

bool safe_read_cancelled(void *unused)
{
 (void)unused;
#ifdef __3DS__
 if(__atomic_load_n(&read_thread,__ATOMIC_ACQUIRE)!=getThreadLocalStorage())return false;
#endif
 return read_cancel && read_cancel(read_context);
}

bool safe_read_bound(void)
{
#ifdef __3DS__
 if(__atomic_load_n(&read_thread,__ATOMIC_ACQUIRE)!=getThreadLocalStorage())return false;
#endif
 return read_cancel!=NULL;
}

#ifdef __3DS__
/* Minizip can walk an archive directory or refill its inflater many times
 * within one call. Check before its actual reads and seeks. */
static uLong zip_read(voidpf ctx,voidpf stream,void *data,uLong size)
{
 zlib_filefunc64_def io;
 fill_fopen64_filefunc(&io);
 return safe_read_cancelled(NULL) ? 0 : io.zread_file(ctx,stream,data,size);
}

static long zip_seek(voidpf ctx,voidpf stream,ZPOS64_T offset,int origin)
{
 zlib_filefunc64_def io;
 fill_fopen64_filefunc(&io);
 return safe_read_cancelled(NULL) ? -1 : io.zseek64_file(ctx,stream,offset,origin);
}

void *safe_zip_open(const void *path)
{
 if(safe_read_cancelled(NULL))return NULL;
 if(__atomic_load_n(&read_thread,__ATOMIC_ACQUIRE)!=getThreadLocalStorage())return unzOpen64(path);
 zlib_filefunc64_def io;
 fill_fopen64_filefunc(&io);
 io.zread_file=zip_read;
 io.zseek64_file=zip_seek;
 return unzOpen2_64(path,&io);
}
#endif

void safe_set_io_observer(void (*fn)(const char *,const char *,bool)){io_observer=fn;}
#ifdef BB_SD_LAG   /* dev build (switch sdlag=MS): every SD operation takes that long more, to see on Azahar what a busy card does on the console */
extern unsigned sw_sdlag_ms;
#endif
#ifdef BB_SD_LAG
void safe_sd_lag(void)
{
 if(sw_sdlag_ms)svcSleepThread((s64)sw_sdlag_ms*1000000LL);
}
#endif
void safe_observe_io(const char *op,const char *path,bool metadata)
{
#ifdef BB_SD_LAG
 if(sw_sdlag_ms)svcSleepThread((s64)sw_sdlag_ms*1000000LL);
#endif
#ifdef __3DS__
 if(__atomic_load_n(&checkpoint_thread,__ATOMIC_ACQUIRE)!=getThreadLocalStorage())return;
#endif
 if(writer_checkpoint && io_observer)io_observer(op,path,metadata);
}

static unsigned worker_progress BB_LATE_BSS;
static void *tracked_writer[SAFE_WRITERS] BB_LATE_BSS;

static inline void *writer_identity(void)
{
#ifdef __3DS__
 return getThreadLocalStorage();
#else
 static _Thread_local char identity;
 return &identity;
#endif
}

BB_MENU_CODE void safe_track_job(safe_writer_role role, bool running)
{
 __atomic_store_n(&tracked_writer[role],running?writer_identity():NULL,__ATOMIC_RELAXED);
 if(!running)__atomic_fetch_add(&worker_progress,1,__ATOMIC_RELAXED);
}

BB_MENU_CODE unsigned safe_worker_progress(void)
{
 return __atomic_load_n(&worker_progress,__ATOMIC_RELAXED);
}

BB_MENU_CODE void safe_worker_note(size_t amount)
{
 if(!amount)return;
 void *current=writer_identity();
 for(unsigned role=0;role<SAFE_WRITERS;role++){
  if(current!=__atomic_load_n(&tracked_writer[role],__ATOMIC_RELAXED))continue;
  __atomic_fetch_add(&worker_progress,(unsigned)amount,__ATOMIC_RELAXED);
  return;
 }
}

#define CHUNK (64 * 1024)       // bounded write chunks, so a writer thread yields often
#define READ_CHUNK (256 * 1024) // aligned 3DS SD read chunk (matches sd-bench sweet spot)
#define HEAD_MAX 256            // largest safe_format_t.head

#ifdef SAFEFILE_TEST
int safe_test_crash_after = -1;   // -2: the power went off, nothing more runs
static bool crash(void)
{
	if (safe_test_crash_after >= 0 && safe_test_crash_after-- == 0)
		safe_test_crash_after = -2;
	return safe_test_crash_after == -2;
}
#define STEP() do { if (crash()) return false; } while (0)
// host tests: renames that refuse an existing target (each step above checks first) and injected faults
int safe_test_rename(const char *from, const char *to);
size_t safe_test_fwrite(const void *p, size_t size, size_t n, FILE *f);
size_t safe_test_fread(void *p, size_t size, size_t n, FILE *f);
int safe_test_fclose(FILE *f);
#define rename safe_test_rename
#define fwrite safe_test_fwrite
#define fread safe_test_fread
#define fclose safe_test_fclose
#else
#define STEP() do { } while (0)
#endif

/* Rollback/cleanup must run even when cancelled. Take a yielding permit,
 * but ignore its cancellation result so the previous primary is restored. */
static int cleanup_remove(const char *p){(void)safe_checkpoint();safe_observe_io("cleanup:remove",p,true);return remove(p);}
static int rollback_rename(const char *a,const char *b){(void)safe_checkpoint();safe_observe_io("rollback:rename",a,true);return rename(a,b);}
static bool cleanup_present(const char *p){struct stat st;(void)safe_checkpoint();safe_observe_io("cleanup:stat",p,true);return stat(p,&st)==0;}

#ifdef __3DS__
#include <3ds.h>
extern void log_printf(const char *,...);
#define SCHEDULED_IO(call,p) ({safe_observe_io(#call,(p),true);u64 began=svcGetSystemTick();__auto_type rc=(call);u64 elapsed=svcGetSystemTick()-began;int error=errno;if(elapsed>SYSCLOCK_ARM11/20)log_printf("import: slow safefile op=%s path=%s us=%lu errno=%d\n",#call,(p),(unsigned long)(elapsed/(SYSCLOCK_ARM11/1000000)),error);errno=error;rc;})
#else
#define SCHEDULED_IO(call,p) (safe_observe_io(#call,(p),true),(call))
#endif
typedef struct { const char *op, *role; int error; size_t want, got; unsigned *pauses; } refusal_t;
static PSX3D_COLD void note_failure(refusal_t *why,const char *op,const char *path,int error,size_t want,size_t got)
{
	if(!why)return;
	const char *ext=strrchr(path,'.');
	why->op=op;why->error=error;why->want=want;why->got=got;
	why->role=ext && !strcmp(ext,".bak") ? "backup" :
		ext && (!strcmp(ext,".tmp") || !strcmp(ext,".rep")) ? "temporary" : "primary";
}
static PSX3D_COLD bool refused(const refusal_t *why)
{
	int error=errno;
#ifdef __3DS__
	log_printf("safefile: refused step=%s role=%s errno=%d expected=%lu read=%lu\n",
#else
	fprintf(stderr,"safefile: refused step=%s role=%s errno=%d expected=%lu read=%lu\n",
#endif
		why->op,why->role,why->error,(unsigned long)why->want,(unsigned long)why->got);
	errno=error;return false;
}
static PSX3D_COLD bool retried(const refusal_t *why)
{
	if (!why->pauses || *why->pauses == 2)
		return true;
	int error = errno;
#ifdef __3DS__
	log_printf("safefile: retry-succeeded step=%s role=%s errno=%d pauses=%u\n",
#else
	fprintf(stderr,"safefile: retry-succeeded step=%s role=%s errno=%d pauses=%u\n",
#endif
		why->op, why->role, why->error, 2 - *why->pauses);
	errno = error;
	return true;
}
/* Only contradictory ENOENT probes retry. Each operation shares two 10 ms pauses;
 * checkpoints on both sides of each pause keep cancellation bounded. */
static PSX3D_COLD bool retry_pause(refusal_t *why)
{
	if(!safe_checkpoint()){errno=ECANCELED;return false;}
	if(!why || !why->pauses || !*why->pauses)return false;
	--*why->pauses;
#ifdef __3DS__
	svcSleepThread(10000000LL);
#else
	struct timespec pause={.tv_nsec=10000000};nanosleep(&pause,NULL);
#endif
	if(!safe_checkpoint()){errno=ECANCELED;return false;}
	return true;
}
static PSX3D_COLD int scheduled_stat(const char *p,struct stat *st){if(!safe_checkpoint()){errno=ECANCELED;return -1;}return SCHEDULED_IO(stat(p,st),p);}
/* A write into a first Play's folder waits until the save worker has made it, or makes it again after a failure (bb_first_folder.c). */
void bbp_first_folder_gate(const char *path) __attribute__((weak));
#define FIRST_FOLDER_GATE(p) do{if(bbp_first_folder_gate)bbp_first_folder_gate(p);}while(0)
static PSX3D_COLD int scheduled_remove(const char *p){if(!safe_checkpoint()){errno=ECANCELED;return -1;}FIRST_FOLDER_GATE(p);return SCHEDULED_IO(remove(p),p);}
static PSX3D_COLD int scheduled_rename(const char *a,const char *b){if(!safe_checkpoint()){errno=ECANCELED;return -1;}FIRST_FOLDER_GATE(b);return SCHEDULED_IO(rename(a,b),a);}
static PSX3D_COLD int scheduled_close(FILE *f,const char *path){(void)safe_checkpoint();return SCHEDULED_IO(fclose(f),path);}
static PSX3D_COLD FILE *scheduled_open(const char *p,const char *mode){if(!safe_checkpoint()){errno=ECANCELED;return NULL;}if(mode[0]!='r')FIRST_FOLDER_GATE(p);return SCHEDULED_IO(fopen(p,mode),p);}
#undef rename
#undef fclose
#define stat(...) scheduled_stat(__VA_ARGS__)
#define remove scheduled_remove
#define rename scheduled_rename
#define fclose_at(f,p) scheduled_close(f,p)
#define fopen scheduled_open

static void name_with(char *out, size_t len, const char *path, const char *ext)
{
	snprintf(out, len, "%s%s", path, ext);
}

bool safe_candidate_path(char out[SAFE_PATH_CAP], const char *path, safe_source_t source)
{
	static const char *const ext[] = { [SAFE_CURRENT] = "", [SAFE_BACKUP] = ".bak", [SAFE_TEMP] = ".tmp" };
	return source >= SAFE_CURRENT && source <= SAFE_TEMP &&
		snprintf(out, SAFE_PATH_CAP, "%s%s", path, ext[source]) < SAFE_PATH_CAP;
}

safe_name_t safe_candidates(const char *path, unsigned *present)
{
	bool unsure = false;
	*present = 0;
	for (safe_source_t s = SAFE_CURRENT; s <= SAFE_TEMP; s++) {
		char name[SAFE_PATH_CAP];
		safe_name_t at = safe_candidate_path(name, path, s) ? safe_name(name, NULL) : SAFE_NAME_UNREADABLE;
		if (at == SAFE_NAME_PRESENT) *present |= 1u << s;
		unsure |= at == SAFE_NAME_UNREADABLE;
	}
	return unsure ? SAFE_NAME_UNREADABLE : *present ? SAFE_NAME_PRESENT : SAFE_NAME_ABSENT;
}

safe_name_t safe_name(const char *path, long *size)
{
	struct stat st;
	errno = 0;
	if (stat(path, &st) == 0) {
		if (size)
			*size = (long)st.st_size;
		return SAFE_NAME_PRESENT;
	}
	return errno == ENOENT ? SAFE_NAME_ABSENT : SAFE_NAME_UNREADABLE;
}

static PSX3D_COLD void *safe_io_buf(size_t want, size_t fallback, size_t *cap)
{
	size_t sizes[2] = { want, fallback };
	for (unsigned i = 0; i < 2; i++) {
		size_t n = sizes[i];
		if (!n) continue;
#ifdef __3DS__
		void *p = memalign(4096, n);
#else
		void *p = malloc(n);
#endif
		if (p) { *cap = n; return p; }
	}
	return NULL;
}

static PSX3D_COLD safe_name_t open_size(FILE *f, const char *path, long *size)
{
#if defined(__3DS__) || defined(SAFEFILE_FSTAT_TEST)
	int fd = fileno(f);
	if (fd >= 0) {
		if (!safe_checkpoint()) { errno = ECANCELED; return SAFE_NAME_UNREADABLE; }
		struct stat st;
		errno = 0;
		if (SCHEDULED_IO(fstat(fd, &st), path) == 0) {
			if (size) *size = (long)st.st_size;
			return SAFE_NAME_PRESENT;
		}
		return errno == ENOENT ? SAFE_NAME_ABSENT : SAFE_NAME_UNREADABLE;
	}
#else
	(void)f;
#endif
	return safe_name(path, size);
}

BB_MENU_CODE safe_name_t safe_read_exact(const char *path, void *data, size_t size)
{
	FILE *f = fopen(path, "rb");
	if (!f) return errno == ENOENT ? SAFE_NAME_ABSENT : SAFE_NAME_UNREADABLE;
	if (size >= 4096) (void)setvbuf(f, NULL, _IONBF, 0);
	/* Legacy adoption reads its source once into the caller's buffer. */
	size_t got = safe_read_cancelled(NULL) ? 0 : fread(data, 1, size, f);
	safe_worker_note(got);
	bool ok = got == size && !safe_read_cancelled(NULL) && fgetc(f) == EOF && !ferror(f);
	return fclose(f) == 0 && ok ? SAFE_NAME_PRESENT : SAFE_NAME_UNREADABLE;
}

// One copy: GOOD (read into data if given), WEAK (passes the header check but
// not fmt->deep), UNCHECKED (passes the header check; no memory to run
// fmt->deep, so it may be good), ABSENT (the SD card said "no such file"),
// DAMAGED (read, and not a copy: wrong size or content) or UNREADABLE (an SD
// error on the way).
typedef enum { ABSENT, GOOD, WEAK, DAMAGED, UNREADABLE, UNCHECKED } copy_t;
static void *(*buffers_alloc)(size_t) BB_LATE_BSS;
static void (*buffers_release)(void *) BB_LATE_BSS;
BB_LATE_COLD void safe_set_buffers(void *(*alloc)(size_t size), void (*release)(void *data))
{
	__atomic_store_n(&buffers_alloc, alloc, __ATOMIC_RELEASE);
	__atomic_store_n(&buffers_release, release, __ATOMIC_RELEASE);
}
static BB_LATE_COLD void *buffer_alloc(size_t size)
{
	void *(*alloc)(size_t) = __atomic_load_n(&buffers_alloc, __ATOMIC_ACQUIRE);
	return alloc ? alloc(size) : malloc(size);
}

static bool usable(copy_t c) { return c == GOOD || c == WEAK || c == UNCHECKED; }

/* Deep checks that can stream the file instead of holding a whole copy (the
 * save service's state checks): used when no buffer of fmt->size can be had,
 * so a copy is still judged on any thread. check: 1 the bytes pass deep, 0 they
 * do not, -1 it could not read them (UNREADABLE: never a verdict). */
static const safe_stream_check *stream_checks BB_LATE_BSS;
BB_LATE_COLD void safe_set_stream_checks(const safe_stream_check *checks)
{
	__atomic_store_n(&stream_checks, checks, __ATOMIC_RELEASE);
}
static BB_LATE_COLD copy_t stream_verdict(FILE *f, const safe_format_t *fmt, size_t size)
{
	for (const safe_stream_check *c = __atomic_load_n(&stream_checks, __ATOMIC_ACQUIRE); c && c->deep; c++)
		if (c->deep == fmt->deep) {
			int verdict = c->check(f, size);
			return verdict > 0 ? GOOD : verdict == 0 ? WEAK : UNREADABLE;
		}
	return UNCHECKED;
}

PSX3D_COLD size_t safe_read_chunks(FILE *f, void *data, size_t size)
{
	unsigned char *buffer = data;
	size_t at = 0;
	while (at < size) {
		size_t chunk = size - at < READ_CHUNK ? size - at : READ_CHUNK;
		size_t got = fread(buffer + at, 1, chunk, f);
		safe_worker_note(got);
		at += got;
		if (got != chunk) break;
	}
	return at;
}

static PSX3D_COLD copy_t read_copy(const char *path, const safe_format_t *fmt, void *data, refusal_t *why, bool seen, size_t *bytes)
{
	unsigned retries=0;
	bool contradicted=false;
retry:
	;
	FILE *f=fopen(path,"rb");
	if(!f) {
		int error=errno;
		safe_name_t at=safe_name(path,NULL);
		if(error==ENOENT && at==SAFE_NAME_ABSENT && !seen)return ABSENT;
		if(error==ENOENT && (seen || at==SAFE_NAME_PRESENT)) {
			seen=true;
			contradicted=true;
			if(retries++<2 && retry_pause(why))goto retry;
			note_failure(why,"open",path,errno==ECANCELED ? ECANCELED : error,0,0);
			return UNREADABLE;
		}
		note_failure(why,"open",path,error,0,0);
		return UNREADABLE;
	}
	seen=true;
	if(fmt->size>=4096)(void)setvbuf(f,NULL,_IONBF,0);
	unsigned char head[HEAD_MAX];
	long size=-1;
	size_t legacy=fmt->retire ? 0 : fmt->legacy_size;
	copy_t r=open_size(f,path,&size)!=SAFE_NAME_PRESENT ? UNREADABLE :
		fmt->head>HEAD_MAX || (size!=(long)fmt->size &&
			(!legacy || legacy<fmt->head || legacy>=fmt->size || size!=(long)legacy)) ? DAMAGED : GOOD;
	int error=r==UNREADABLE ? errno : 0;
	void *whole=data;
	if(r==GOOD && !whole && fmt->deep)whole=buffer_alloc(size);
	size_t want=r!=GOOD ? 0 : whole || fmt->head>(size_t)size ? (size_t)size : fmt->head;
	if(r==UNREADABLE)note_failure(why,"stat",path,error,0,0);
	if(r==GOOD) {
		errno=0;
		size_t got=safe_read_chunks(f,whole ? whole : head,want);
		if(got!=want || (whole && fgetc(f)!=EOF) || ferror(f)) {
			error=errno;r=UNREADABLE;note_failure(why,got==want && whole ? "read-tail" : "read",path,error,want,got);
		}
	}
	copy_t streamed=r==GOOD && !whole && fmt->deep ? stream_verdict(f,fmt,size) : GOOD;
	bool closed=fclose_at(f,path)==0;
	if(!closed){note_failure(why,"close",path,errno,0,0);r=UNREADABLE;}
	if(r==GOOD && fmt->valid && fmt->head && !fmt->valid(whole ? whole : head))r=DAMAGED;
	if(r==GOOD && fmt->deep)r=!whole ? streamed : fmt->deep(whole,size) ? GOOD : WEAK;
	if(whole!=data)safe_release(whole);
	/* Reopen and revalidate from the start; never reuse partial bytes. A close
	 * failure is not retried, even if the earlier probe said not-found. */
	if(r==UNREADABLE && error==ENOENT && closed && retries++<2) {
		contradicted=true;
		if(retry_pause(why))goto retry;
		if(errno==ECANCELED)note_failure(why,"retry-cancel",path,ECANCELED,0,0);
	}
	if((contradicted || (why && why->pauses && *why->pauses<2)) && r==DAMAGED) {
		note_failure(why,"retry-damaged",path,ENOENT,fmt->size,size<0 ? 0 : (size_t)size);
		r=UNREADABLE;
	}
	if(bytes && (r==GOOD || r==WEAK))*bytes=size;
	return r;
}

BB_MENU_CODE safe_outcome_t safe_check_state_copy(const char *path, const safe_format_t *fmt)
{
	unsigned pauses = 2;
	refusal_t why = {.pauses = &pauses};
	switch (read_copy(path, fmt, NULL, &why, false, NULL)) {
	case GOOD: return SAFE_LOADED;
	case WEAK: case DAMAGED: return SAFE_DAMAGED;
	case UNCHECKED: return SAFE_NO_MEMORY;
	default: return SAFE_UNREADABLE;
	}
}

// The whole file reads back without an SD error (its content is not judged):
// GOOD, ABSENT or UNREADABLE. Asked before a file whose bytes nobody else keeps
// is deleted or moved aside (retire, repair, rescue); never in the frame code.
static PSX3D_COLD copy_t read_through(const char *path, refusal_t *why, bool seen)
{
	unsigned retries=0;
retry:
	;
	FILE *f=fopen(path,"rb");
	if(!f) {
		int error=errno;
		safe_name_t at=safe_name(path,NULL);
		if(error==ENOENT && at==SAFE_NAME_ABSENT && !seen)return ABSENT;
		note_failure(why,"open",path,error,0,0);
		if(error==ENOENT && (seen || at==SAFE_NAME_PRESENT)) {
			seen=true;
			if(retries++<2 && retry_pause(why))goto retry;
			if(errno==ECANCELED)note_failure(why,"retry-cancel",path,ECANCELED,0,0);
			return UNREADABLE;
		}
		return UNREADABLE;
	}
	seen=true;
	unsigned char stack_buf[4096];
	long size=-1,got=0;
	bool ok=open_size(f,path,&size)==SAFE_NAME_PRESENT;
	int error=ok ? 0 : errno;
	if(!ok)note_failure(why,"stat",path,error,0,0);
	if(ok) {
		size_t cap=sizeof(stack_buf);
		unsigned char *heap_buf=(size>(long)sizeof(stack_buf)) ? safe_io_buf(READ_CHUNK,CHUNK,&cap) : NULL;
		unsigned char *buf=heap_buf ? heap_buf : stack_buf;
		if(size>=(long)sizeof(stack_buf))(void)setvbuf(f,NULL,_IONBF,0);
		errno=0;
		for(size_t n, want; (want = got < size ? (size_t)(size - got) : 1),
			(n = fread(buf, 1, want < cap ? want : cap, f)) > 0; ){
			got += (long)n;
			safe_worker_note(n);
		}
		free(heap_buf);
		ok=!ferror(f) && got==size;
		if(!ok){error=errno;note_failure(why,"read",path,error,(size_t)size,(size_t)got);}
	}
	bool closed=fclose_at(f,path)==0;
	if(!closed){note_failure(why,"close",path,errno,0,0);ok=false;}
	if(!ok && error==ENOENT && closed && retries++<2) {
		if(retry_pause(why))goto retry;
		if(errno==ECANCELED)note_failure(why,"retry-cancel",path,ECANCELED,0,0);
	}
	return ok ? GOOD : UNREADABLE;
}

safe_name_t safe_read_candidate(const char *path)
{
	unsigned pauses = 2;
	refusal_t why = {.pauses = &pauses};
	copy_t copy = read_through(path, &why, true);
	return copy == GOOD ? SAFE_NAME_PRESENT : copy == ABSENT ? SAFE_NAME_ABSENT : SAFE_NAME_UNREADABLE;
}

/* Coalesce the small application chunks without changing checkpoints or
 * ownership. Match the SD benchmark's aligned buffers on the 3DS. */
BB_MENU_CODE void *safe_output_buffer(FILE *file, unsigned long long bytes)
{
	if (bytes < 128 * 1024) return NULL;
#ifdef __3DS__
	unsigned heap = bb_heap_available();
#endif
	char *buffer = NULL;
	size_t cap = 256 * 1024;
	for (; cap >= 64 * 1024; cap /= 4) {
#ifdef __3DS__
		buffer = memalign(4096, cap);
#else
		buffer = malloc(cap);
#endif
		if (buffer) {
			if (setvbuf(file, buffer, _IOFBF, cap)) { free(buffer); buffer = NULL; }
			break;
		}
	}
#ifdef __3DS__
	if (bytes >= 4 * 1024 * 1024)
		log_printf("save: heap free %u KiB, write buffer %u KiB\n", heap / 1024, buffer ? (unsigned)cap / 1024 : 0);
#endif
	return buffer;
}

static BB_MENU_CODE bool write_close(FILE *f, const char *tmp, const void *data, size_t size, refusal_t *why)
{
	void *buffer = safe_output_buffer(f, size);
	bool ok = true;
	for (size_t at = 0; ok && at < size; at += CHUNK) {
		size_t n = size - at < CHUNK ? size - at : CHUNK;
		errno=0;
		size_t got=fwrite((const char *)data + at, 1, n, f);
		safe_worker_note(got);
		ok=got==n;
		if(!ok)note_failure(why,"write",tmp,errno,n,got);
	}
	if (fclose_at(f,tmp)){note_failure(why,"close",tmp,errno,0,0);ok=false;}
	free(buffer);
	return ok;
}

static BB_MENU_CODE bool write_tmp(const char *tmp, const void *data, size_t size, refusal_t *why)
{
	FILE *f = fopen(tmp, "wb");
	if (!f){note_failure(why,"open",tmp,errno,0,0);return false;}
	bool ok = write_close(f, tmp, data, size, why);
	long written = -1;
	if(!ok)return false;
	if(safe_name(tmp,&written)!=SAFE_NAME_PRESENT){note_failure(why,"stat",tmp,errno,0,0);return false;}
	if(written!=(long)size){note_failure(why,"size",tmp,0,size,(size_t)written);return false;}
	return true;
}

// A damaged file makes room: renamed to the first free <file>.bad, .bad2 ...
// .bad99. An existing .bad is never removed or written over; a name the SD
// card cannot answer for stops it (the file stays where it is).
extern void bbg_owner_id_invalidate_path(const char *path) __attribute__((weak));
static void safe_invalidate_owner(const char *path) { if (bbg_owner_id_invalidate_path) bbg_owner_id_invalidate_path(path); }

bool safe_park(const char *path)
{
	safe_invalidate_owner(path);
	char bad[544];
	safe_name_t at = safe_name(path, NULL);
	if (at != SAFE_NAME_PRESENT)   // there must be no doubt that it is there
		return at == SAFE_NAME_ABSENT;
	for (unsigned n = 1; n < 100; n++) {
		if (n == 1)
			name_with(bad, sizeof(bad), path, ".bad");
		else
			snprintf(bad, sizeof(bad), "%s.bad%u", path, n);
		safe_name_t taken = safe_name(bad, NULL);
		if (taken == SAFE_NAME_UNREADABLE)
			return false;
		if (taken == SAFE_NAME_PRESENT)
			continue;
		STEP();   // the name is free: a cut here leaves the file in place
		return rename(path, bad) == 0;
	}
	errno = EEXIST;
	return false;
}

BB_MENU_CODE safe_text_result_t safe_text_prepare(const char *path, size_t max_size)
{
	struct stat st;
	if (lstat(path, &st)) return errno == ENOENT ? SAFE_TEXT_MISSING : SAFE_TEXT_UNREADABLE;
	if (S_ISREG(st.st_mode) && st.st_size >= 0 && (unsigned long)st.st_size <= max_size)
		return SAFE_TEXT_READY;
	return safe_park(path) ? SAFE_TEXT_PARKED : SAFE_TEXT_UNREADABLE;
}

BB_MENU_CODE int safe_reserve_streams(void)
{
	char byte = 0;   // fmemopen only reads it, and every stream is closed below
	FILE *f[SAFE_STREAMS_RESERVED];
	int n = 0;
	while (n < SAFE_STREAMS_RESERVED && (f[n] = fmemopen(&byte, 1, "r"))) n++;
	for (int i = 0; i < n; i++) fclose(f[i]);
	return n;
}

BB_MENU_CODE FILE *safe_text_open(const char *path, size_t max_size)
{
	FILE *f = fopen(path, "r");
	struct stat st;
	if (f && safe_read_cancelled(NULL)) { fclose(f); errno = ECANCELED; return NULL; }
	if (f && !fstat(fileno(f), &st) && S_ISREG(st.st_mode) && (unsigned long long)st.st_size > max_size) { fclose(f); errno = EFBIG; return NULL; }
	return f;   /* absent, a folder or an SD error: exactly fopen's */
}

BB_MENU_CODE safe_text_result_t safe_text_recover_prepare(const char *path, size_t max_size)
{
	safe_text_result_t result = safe_text_prepare(path, max_size);
	if (result == SAFE_TEXT_PARKED) {
		safe_recover(path);
		result = safe_text_prepare(path, max_size);
	}
	return result;
}

// <name> is set aside for a good copy only when it reads back whole: a copy the
// SD card cannot read may be the newest one and stays at its name.
static PSX3D_COLD bool park_readable(const char *path, refusal_t *why)
{
	if(read_through(path, why, false)==UNREADABLE)return false;
	if(safe_park(path))return true;
	note_failure(why,"park",path,errno,0,0);return false;
}

// Continue alone can skip rotation. After a cut in the publication gap,
// its verified stage is newer than the retained backup.
static bool continue_name(const char *path)
{
 const char *ext=strrchr(path,'.'),*base=strrchr(path,'/');
 return (ext && (!strcmp(ext,".sta") || !strcmp(ext,".state10"))) ||
  !strcmp(base?base+1:path,"Continue.state");
}
static PSX3D_COLD bool retire(const char *bak, const safe_format_t *fmt, refusal_t *why, bool *blocked)
{
	safe_name_t at = safe_name(bak, NULL);
	if (at == SAFE_NAME_UNREADABLE){note_failure(why,"stat",bak,errno,0,0);return false;}
	if (at == SAFE_NAME_PRESENT && fmt && fmt->retire) {
		fmt->retire(bak, fmt->ctx);
		at = safe_name(bak, NULL);
		if (at == SAFE_NAME_PRESENT) {*blocked=true;return false;}
		if (at == SAFE_NAME_UNREADABLE){note_failure(why,"stat",bak,errno,0,0);return false;}
	}
	if (at == SAFE_NAME_ABSENT)
		return true;
	if (read_through(bak, why, true) != GOOD)
		return false;
	if (fmt && fmt->deep)
		for (const safe_stream_check *c = __atomic_load_n(&stream_checks, __ATOMIC_ACQUIRE); c && c->deep; c++)
			if (c->deep == fmt->deep && c->archive)
				{
				bool ok=c->archive(bak);
				at=safe_name(bak,NULL);
				*blocked=!ok && at==SAFE_NAME_PRESENT;
				return ok && at==SAFE_NAME_ABSENT;
			}
	if(remove(bak)){note_failure(why,"remove",bak,errno,0,0);return false;}
	return true;
}

// steps 2-5: <name>.tmp is complete. fmt NULL: a text file (no backup kept).
// A <name> or .bak the SD card cannot answer for stops it: nothing is moved.
static PSX3D_COLD bool put_in_place(const char *path, const char *tmp, const char *bak, const safe_format_t *fmt, refusal_t *why, bool drop_stale, const void *data)
{
	bool moved = false;
	safe_name_t at = safe_name(path, NULL);
	if (at == SAFE_NAME_UNREADABLE){note_failure(why,"stat",path,errno,0,0);return false;}
	if (at == SAFE_NAME_PRESENT) {
		copy_t cur = fmt ? read_copy(path, fmt, NULL, why, true, NULL) : GOOD;
		copy_t old = cur == WEAK || cur == UNCHECKED ? read_copy(bak, fmt, NULL, why, false, NULL) : ABSENT;
		// an unchecked <name> (no memory, no streaming check) is never set aside
		// and never pushes out a good backup: that write waits for memory
		if (cur == UNREADABLE || old == UNREADABLE || (cur == UNCHECKED && old == GOOD))
			return false;
		// a weak <name> (read, and damaged) never pushes out a backup that is
		// good or could not be checked: it is set aside (.bad) instead, bytes kept
		if (cur == GOOD || cur == UNCHECKED || (cur == WEAK && old != GOOD && old != UNCHECKED)) {
			bool blocked=false;
			if (retire(bak, fmt, why, &blocked)) {
				STEP();
				if (rename(path, bak)){note_failure(why,"rename",path,errno,0,0);return false;}
				moved = true;
			} else {
				// libctru cannot replace atomically. Commit the verified .tmp
				// by vacating current. Neither this nor recovery touches .bak.
				if (!blocked || !continue_name(path) || !safe_verify(tmp,data,fmt->size)) return false;
				if (remove(path)){note_failure(why,"remove",path,errno,0,0);return false;}
			}
		} else if (!safe_park(path)){note_failure(why,"park",path,errno,0,0);return false;}
		STEP();
	}
	if (rename(tmp, path)) {
		note_failure(why,"rename",tmp,errno,0,0);
		if (moved)
			rollback_rename(bak, path);
		return false;
	}
	if (!fmt && (moved || drop_stale)) {
		STEP();
		remove(bak);
	}
	return true;
}

// <name>.tmp is the only good copy left (a cut-off first save, a failed
// repair): put it in place before anything writes a new .tmp over it
// A damaged leftover .tmp beside a damaged <name> is kept (.tmp.bad), not
// written over.
// A .tmp the SD card cannot read may be that copy: it stops the write
// (writing the new .tmp would truncate it).
// A <name> the SD card cannot read is never set aside for it either.
static PSX3D_COLD bool rescue_tmp(const char *path, const char *tmp, const char *bak, const safe_format_t *fmt, refusal_t *why)
{
	refusal_t current={.pauses=why ? why->pauses : NULL};
	copy_t cur = read_copy(path, fmt, NULL, &current, false, NULL);
	if(why && current.op)*why=current;
	if (usable(cur) || (!(cur==ABSENT && continue_name(path)) && usable(read_copy(bak, fmt, NULL, why, false, NULL))))
		return true;
	copy_t t = read_copy(tmp, fmt, NULL, why, false, NULL);
	if (t == ABSENT || t == UNREADABLE)
		return t == ABSENT;
	if (t == DAMAGED){if(safe_park(tmp))return true;note_failure(why,"park",tmp,errno,0,0);return false;}
	if(cur==UNREADABLE){if(why)*why=current;return false;}
	if(!park_readable(path,why))return false;
	if(rename(tmp,path)){note_failure(why,"rename",tmp,errno,0,0);return false;}
	return true;
}

// After a failed put_in_place: the complete .tmp goes only while <name> is
// still there. With <name> already set aside, the .tmp is the newest good
// copy and the next load takes it.
static void drop_tmp(const char *path, const char *tmp)
{
	if (cleanup_present(path))   // also after a cancel (a rollback put <name> back)
		cleanup_remove(tmp);
}

static PSX3D_COLD bool safe_write_direct(const char *path, const safe_format_t *fmt, const void *data, bool keep_backup)
{
	safe_invalidate_owner(path);
	unsigned pauses=2;
	refusal_t why={.op="write",.role="temporary",.pauses=&pauses};
	char tmp[528], bak[528];
	name_with(tmp, sizeof(tmp), path, ".tmp");
	name_with(bak, sizeof(bak), path, ".bak");
	if (keep_backup && !rescue_tmp(path, tmp, bak, fmt, &why))
		return refused(&why);
	if (!write_tmp(tmp, data, fmt->size, &why)) {
		refused(&why);
		cleanup_remove(tmp);
		return false;
	}
	STEP();
	if (!put_in_place(path, tmp, bak, keep_backup ? fmt : NULL, &why, false, data)) {
#ifdef SAFEFILE_TEST
		if (safe_test_crash_after != -2)
#endif
			drop_tmp(path, tmp);
		safe_invalidate_owner(path);
		return refused(&why);
	}
	safe_invalidate_owner(path);
	return retried(&why);
}

#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
typedef struct {
 const char *path;
 const safe_format_t *format;
 const void *data;
 bool ok;
} close_safe_write;

static BB_MENU_CODE void write_on_close(void *arg)
{
 close_safe_write *write=arg;
 write->ok=safe_write_direct(write->path,write->format,write->data,true);
}
#endif

/* Leave callers and the atomic replacement protocol in place. Put a direct
 * progress write under the Close watchdog if it can run on the save worker. */
BB_MENU_CODE bool safe_write(const char *path,const safe_format_t *fmt,const void *data,bool keep_backup)
{
#if defined(__3DS__) || defined(BB_SAVE_CLOSE_TEST)
 if(keep_backup){
  close_safe_write write={.path=path,.format=fmt,.data=data};
  if(bb_platform_try_close_save(write_on_close,&write))return write.ok;
 }
#endif
 return safe_write_direct(path,fmt,data,keep_backup);
}

BB_MENU_CODE bool safe_write_sidecar(const char *path, const void *data, size_t size)
{
	safe_invalidate_owner(path);
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	if (size >= 4096) (void)setvbuf(f, NULL, _IONBF, 0);
	size_t got = size ? fwrite(data, 1, size, f) : 0;
	safe_worker_note(got);
	bool ok = got == size;
	if (fclose_at(f, path)) ok = false;
	safe_invalidate_owner(path);
	return ok;
}

// the .tmp holds exactly data (read back from the SD card), compared in
// chunks of the caller's scratch buffer
static PSX3D_COLD bool reads_back_in(const char *tmp, const void *data, size_t size, refusal_t *why,
	unsigned char *buf, size_t cap)
{
	FILE *f = fopen(tmp, "rb");
	bool ok = f != NULL;
	if (f && size >= 4096) (void)setvbuf(f, NULL, _IONBF, 0);
	if (cap > READ_CHUNK) cap = READ_CHUNK;
	if(!ok)note_failure(why,"open",tmp,errno,0,0);
	for (size_t at = 0; ok && at < size; at += cap) {
		size_t n = size - at < cap ? size - at : cap;
		errno=0;size_t got=fread(buf,1,n,f);
		safe_worker_note(got);
		ok=got==n && !memcmp(buf,(const char *)data+at,n);
		if(!ok)note_failure(why,got==n ? "compare" : "read",tmp,errno,n,got);
	}
	if (f) {
		if(ok){errno=0;ok=fgetc(f)==EOF && !ferror(f);
			if(!ok)note_failure(why,"read-tail",tmp,errno,size,size);}
		if (fclose_at(f, tmp)){note_failure(why,"close",tmp,errno,0,0);ok=false;}
	}
	return ok;
}

// Callers on small thread stacks and in-game saves: aligned heap buffer with 4 KB stack fallback.
static PSX3D_COLD bool reads_back(const char *tmp, const void *data, size_t size, refusal_t *why)
{
	unsigned char stack_buf[4096];
	size_t cap = sizeof(stack_buf);
	unsigned char *heap_buf = size > sizeof(stack_buf) ? safe_io_buf(READ_CHUNK, CHUNK, &cap) : NULL;
	bool ok = reads_back_in(tmp, data, size, why, heap_buf ? heap_buf : stack_buf, cap);
	free(heap_buf);
	return ok;
}

static BB_MENU_CODE bool reads_back_with(const char *tmp, const void *data, size_t size, refusal_t *why,
	void *scratch, size_t cap)
{
	return scratch && cap >= 4096 ? reads_back_in(tmp, data, size, why, scratch, cap) : reads_back(tmp, data, size, why);
}

bool safe_verify(const char *path, const void *data, size_t size)
{
	return safe_verify_in(path, data, size, NULL, 0);
}

BB_MENU_CODE bool safe_verify_in(const char *path, const void *data, size_t size, void *scratch, size_t cap)
{
	refusal_t why = {0};
	return reads_back_with(path, data, size, &why, scratch, cap);
}

static PSX3D_COLD bool transfer(FILE *source, FILE *target, size_t size, bool verify)
{
	unsigned char stack_data[4096], stack_actual[4096];
	size_t cap = sizeof(stack_data);
	unsigned char *heap_buf = size > sizeof(stack_data) ? safe_io_buf(READ_CHUNK, CHUNK, &cap) : NULL;
	unsigned char *data = stack_data, *actual = stack_actual;
	if (heap_buf) {
		if (verify) { cap /= 2; data = heap_buf; actual = heap_buf + cap; }
		else data = heap_buf;
	}
	bool ok = true;
	while (size) {
		if (!safe_checkpoint()) { ok = false; break; }
		size_t chunk = size < cap ? size : cap;
		size_t got = fread(data, 1, chunk, source);
		safe_worker_note(got);
		if (got != chunk) { ok = false; break; }
		got = verify ? fread(actual, 1, chunk, target) : fwrite(data, 1, chunk, target);
		safe_worker_note(got);
		if (got != chunk || (verify && memcmp(data, actual, chunk))) { ok = false; break; }
		size -= chunk;
	}
	free(heap_buf);
	return ok && fgetc(source) == EOF && !ferror(source) &&
		(!verify || (fgetc(target) == EOF && !ferror(target)));
}

static __attribute__((noinline, section(".bb_menu.text.stream_file"))) SAFE_COLD
bool stream_file(const char *source, const char *target, size_t size, bool verify)
{
	FILE *in = fopen(source, "rb");
	if (!in) return false;
	if (size >= 4096) (void)setvbuf(in, NULL, _IONBF, 0);
	FILE *out = fopen(target, verify ? "rb" : "wb");
	if (out && verify && size >= 4096) (void)setvbuf(out, NULL, _IONBF, 0);
	void *buffer = out && !verify ? safe_output_buffer(out, size) : NULL;
	bool ok = out && transfer(in, out, size, verify);
	if (out && fclose(out)) ok = false;
	free(buffer);
	if (fclose(in)) ok = false;
	return ok;
}

BB_MENU_CODE bool safe_compare_files(const char *a, const char *b, size_t size)
{
	return stream_file(a, b, size, true);
}

BB_MENU_CODE bool safe_copy_stage(const char *source, const char *stage, size_t size)
{
	if (!strcmp(source, stage)) return false;
	return stream_file(source, stage, size, false) && safe_compare_files(source, stage, size);
}

bool safe_publish_new(const char *path, const char *stage, const void *data, size_t size, void *scratch, size_t cap)
{
	refusal_t why = {.op = "write", .role = "temporary"};
	if (!strcmp(path, stage)) return false;
	if (!write_tmp(stage, data, size, &why) || !reads_back_with(stage, data, size, &why, scratch, cap))
		return refused(&why);
	STEP();
	if (safe_name(path, NULL) != SAFE_NAME_ABSENT) return false;
	if (rename(stage, path)) {
		note_failure(&why, "rename", stage, errno, 0, 0);
		return refused(&why);
	}
	return true;
}

/* A rename that never replaces a file. rename() does on the 3DS: libctru's archive_rename (archive_dev.o) answers
 * "already exists" from FSUSER_RenameFile by FSUSER_DeleteFile on the target and a second FSUSER_RenameFile. Here
 * the SD card's own rename refuses (EEXIST); on a host, link() does. */
static BB_MENU_CODE int rename_new(const char *from, const char *to)
{
#ifdef __3DS__
	if (strncmp(from, "sdmc:/", 6) || strncmp(to, "sdmc:/", 6)) {errno = EXDEV; return -1;}
	uint16_t source[SAFE_PATH_CAP + 1], target[SAFE_PATH_CAP + 1];
	ssize_t a = utf8_to_utf16(source, (const uint8_t *)from + 5, SAFE_PATH_CAP);
	ssize_t b = utf8_to_utf16(target, (const uint8_t *)to + 5, SAFE_PATH_CAP);
	if (a <= 0 || a >= SAFE_PATH_CAP || b <= 0 || b >= SAFE_PATH_CAP) {errno = ENAMETOOLONG; return -1;}
	source[a] = target[b] = 0;
	FS_Archive sdmc;
	if (R_FAILED(FSUSER_OpenArchive(&sdmc, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")))) {errno = EIO; return -1;}
	Result rc = FSUSER_RenameFile(sdmc, fsMakePath(PATH_UTF16, source), sdmc, fsMakePath(PATH_UTF16, target));
	FSUSER_CloseArchive(sdmc);
	if (R_SUCCEEDED(rc)) return 0;
	errno = R_DESCRIPTION(rc) == RD_ALREADY_EXISTS ? EEXIST : R_DESCRIPTION(rc) == RD_NOT_FOUND ? ENOENT : EIO;
	return -1;
#else
	if (link(from, to)) return -1;
	(void)unlink(from);   /* to is in place; a stage name left over is the caller's own, never read */
	return 0;
#endif
}
static BB_MENU_CODE int scheduled_rename_new(const char *a, const char *b)
{
	if (!safe_checkpoint()) {errno = ECANCELED; return -1;}
	return SCHEDULED_IO(rename_new(a, b), a);
}

/* safe_publish_new for a path a complete folder listing showed absent (with its .bak and .tmp). Three card lookups
 * fewer, each a walk of the folder: no size check before the read-back (the read-back proves every byte and the end),
 * no stage check (the caller's stage name is private), and no check that path is still absent: the rename itself
 * refuses an existing path (rename_new), so a file that appeared after the listing is never replaced. */
BB_MENU_CODE SAFE_COLD bool safe_publish_fresh(const char *path, const char *stage, const void *data, size_t size, void *scratch, size_t cap)
{
	refusal_t why = {.op = "write", .role = "temporary"};
	if (!strcmp(path, stage)) return false;
	FILE *f = fopen(stage, "wb");
	if (!f) {note_failure(&why, "open", stage, errno, 0, 0); return refused(&why);}
	bool ok = write_close(f, stage, data, size, &why);
	if (!ok || !reads_back_with(stage, data, size, &why, scratch, cap)) {
		/* only this call's bytes are there: a cut-off stage left as path's .tmp would read as a damaged copy and
		 * stop every later launch (an owner record's .tmp did) */
		refused(&why);
		cleanup_remove(stage);
		return false;
	}
	STEP();
	if (scheduled_rename_new(stage, path)) {
		note_failure(&why, "rename", stage, errno, 0, 0);
		return refused(&why);
	}
	return true;
}

PSX3D_COLD bool safe_restore(const char *path, const safe_format_t *fmt, const void *data,
	bool (*aside)(const char *path, void *ctx), void *ctx)
{
	unsigned pauses=2;
	refusal_t why={.op="write",.role="temporary",.pauses=&pauses};
	char tmp[528], bak[528];
	name_with(tmp, sizeof(tmp), path, ".tmp");
	name_with(bak, sizeof(bak), path, ".bak");
	// no good copy is left beside <name> (else the load had taken it): set
	// the leftovers aside before the copy is written where they are
	if (!safe_park(tmp)){note_failure(&why,"park",tmp,errno,0,0);return refused(&why);}
	STEP();
	if (read_copy(bak, fmt, NULL, &why, false, NULL) != GOOD && !safe_park(bak)){note_failure(&why,"park",bak,errno,0,0);return refused(&why);}
	STEP();
	if (!write_tmp(tmp, data, fmt->size, &why) || !reads_back(tmp, data, fmt->size, &why)) {
		refused(&why);
		cleanup_remove(tmp);   // only the copy; <name> is untouched
		return false;
	}
	STEP();
	safe_name_t at = safe_name(path, NULL);
	if (at == SAFE_NAME_UNREADABLE) {
		note_failure(&why,"stat",path,errno,0,0);
		drop_tmp(path, tmp);
		return refused(&why);
	}
	if (aside && at == SAFE_NAME_PRESENT) {   // the caller keeps <name> somewhere else
		if (!aside(path, ctx)) {
			note_failure(&why,"aside",path,errno,0,0);
			drop_tmp(path, tmp);
			return refused(&why);
		}
		STEP();
	}
	if (!put_in_place(path, tmp, bak, fmt, &why, false, data)) {
#ifdef SAFEFILE_TEST
		if (safe_test_crash_after != -2)
#endif
			drop_tmp(path, tmp);
		return refused(&why);
	}
	return retried(&why);
}

bool safe_set_aside(const char *path)
{
	static const char *const ext[] = { ".tmp", ".bak", "" };   // <name> last: until then it is asked again
	char name[528];
	for (unsigned i = 0; i < 3; i++) {
		if (i)
			STEP();
		name_with(name, sizeof(name), path, ext[i]);
		if (!safe_park(name))
			return false;
	}
	return true;
}

FILE *safe_begin(const char *path)
{
	char tmp[528];
	name_with(tmp, sizeof(tmp), path, ".tmp");
	return fopen(tmp, "w");
}

PSX3D_COLD bool safe_finish(FILE *f, const char *path, bool ok)
{
	unsigned pauses=2;
	refusal_t why={.op="write",.role="temporary",.pauses=&pauses};
	char tmp[528], bak[528];
	name_with(tmp, sizeof(tmp), path, ".tmp");
	name_with(bak, sizeof(bak), path, ".bak");
	if (ferror(f)){note_failure(&why,"write",tmp,errno,0,0);ok=false;}
	if (fclose_at(f,path)){note_failure(&why,"close",tmp,errno,0,0);ok=false;}
	STEP();
	if (!ok) {
		refused(&why);
		cleanup_remove(tmp);
		return false;
	}
	if (!put_in_place(path, tmp, bak, NULL, &why, true, NULL)) {
		drop_tmp(path, tmp);
		return refused(&why);
	}
	return retried(&why);
}

void safe_recover(const char *path)
{
	char tmp[528], bak[528];
	name_with(tmp, sizeof(tmp), path, ".tmp");
	name_with(bak, sizeof(bak), path, ".bak");
	// A text .tmp is never recovery input. With a primary present, leave any
	// abandoned tmp for safe_begin to truncate: probing/removing an absent tmp
	// can take >150 ms on SD, and cover readers call recovery repeatedly.
	safe_name_t at = safe_name(path, NULL);
	if (at == SAFE_NAME_PRESENT)
		return;
	if (at == SAFE_NAME_UNREADABLE && errno != ENOTDIR) {
		int error = errno;
#ifdef __3DS__
		log_printf("safe_recover: stopped path=%s errno=%d\n", path, error);
#else
		fprintf(stderr, "safe_recover: stopped path=%s errno=%d\n", path, error);
#endif
		errno = error;
		return;
	}
	if (safe_name(bak, NULL) != SAFE_NAME_PRESENT || rename(bak, path))
		return;
	remove(tmp);
}

#ifdef BB_IMPORT_RECOVERY_TEST
/* Explicit diagnostic fixture, excluded from release builds. Never uses an
 * owner filename or the legacy application tree. Refuse preexisting files. */
#ifndef SAFE_RECOVERY_PROBE_PATH
#include "app_policy.h"
#define SAFE_RECOVERY_PROBE_PATH BBP_RC5_PROBE_FILE
#endif
bool safe_recovery_probe(void)
{
 const char *path=SAFE_RECOVERY_PROBE_PATH;
 char bak[528],tmp[528];struct stat st;
 name_with(bak,sizeof(bak),path,".bak");name_with(tmp,sizeof(tmp),path,".tmp");
 const char *names[]={path,bak,tmp};
 for(unsigned i=0;i<3;i++){errno=0;if(stat(names[i],&st)!=-1 || errno!=ENOENT)return false;}
 FILE *f=fopen(bak,"w");if(!f)return false;
 if(fputs("rc5-recovery",f)<0){fclose_at(f,bak);return false;}
 if(fclose_at(f,bak))return false;
 f=fopen(tmp,"w");if(!f)return false;
 if(fputs("partial",f)<0){fclose_at(f,tmp);return false;}
 if(fclose_at(f,tmp))return false;
 errno=0;int rc=stat(path,&st),missing=errno;
 safe_recover(path);
 f=fopen(path,"r");char data[32]={0};bool ok=f && fgets(data,sizeof(data),f) && !strcmp(data,"rc5-recovery");
 if(f && fclose_at(f,path))ok=false;
 ok=ok && rc==-1 && missing==ENOENT && stat(bak,&st)==-1 && errno==ENOENT && stat(tmp,&st)==-1 && errno==ENOENT;
#ifdef __3DS__
 log_printf("safe_recover: probe missing_rc=%d errno=%d restored=%d path=%s\n",rc,missing,ok,path);
#endif
 if(ok)ok=remove(path)==0;
 return ok;
}
#endif

BB_LATE_COLD void safe_release(void *data)
{
	void (*release)(void *) = __atomic_load_n(&buffers_release, __ATOMIC_ACQUIRE);
	if (release)
		release(data);
	else
		free(data);
}

static bool (*startup_absent)(const char *) BB_LATE_BSS;

BB_MENU_CODE void safe_startup_probe(bool (*absent)(const char *))
{
    startup_absent = absent;
}

BB_MENU_CODE void *safe_startup_load(const char *path, const safe_format_t *fmt, safe_info_t *info)
{
    if (startup_absent && startup_absent(path)) {
        *info = (safe_info_t){.outcome = SAFE_ABSENT};
        return NULL;
    }
    return safe_load(path, fmt, 0, info);
}

void *safe_load(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info)
{
	unsigned pauses=2;
	refusal_t why={.pauses=&pauses};
	safe_info_t dummy;
	if (!info)
		info = &dummy;
	*info = (safe_info_t){ .outcome = SAFE_NO_MEMORY, .from = SAFE_NONE, .failed = true };
	void *buf = fmt->size ? buffer_alloc(fmt->size) : NULL;
	if (!buf)
		return NULL;
	int weak = SAFE_NONE;   // the first weak copy: used if none is good
	bool damaged = false, unreadable = false;
	size_t bytes = 0;
	bool staged=false;
	for (int i = SAFE_CURRENT; i <= SAFE_TEMP; i++) {
		int s=safe_order(i,staged);
		char name[SAFE_PATH_CAP];
		if (skip & (1u << s))
			continue;
		copy_t r = safe_candidate_path(name, path, s) ? read_copy(name, fmt, buf, &why, false, &bytes) : UNREADABLE;
		if (r == GOOD) {
			*info = (safe_info_t){ .outcome = SAFE_LOADED, .from = (safe_source_t)s,
				.rejected = damaged || unreadable || weak != SAFE_NONE, .bytes = bytes };
			return buf;
		}
		if (s==SAFE_CURRENT && r==ABSENT) staged=continue_name(path);
		if (r == WEAK && weak == SAFE_NONE)
			weak = s;
		else if (r != ABSENT) {
			damaged |= r != UNREADABLE;
			unreadable |= r == UNREADABLE;
		}
	}
	// a copy that could not be read may be the good one: no weak copy over it
	if (weak != SAFE_NONE && !unreadable) {
		char name[SAFE_PATH_CAP];
		copy_t r = safe_candidate_path(name, path, weak) ? read_copy(name, fmt, buf, &why, false, &bytes) : UNREADABLE;
		if (r == WEAK) {
			*info = (safe_info_t){ .outcome = SAFE_LOADED, .from = (safe_source_t)weak, .rejected = damaged, .weak = true, .bytes = bytes };
			return buf;
		}
		unreadable |= r == UNREADABLE;
	}
	damaged |= weak != SAFE_NONE;
	*info = (safe_info_t){ .outcome = unreadable ? SAFE_UNREADABLE : damaged ? SAFE_DAMAGED : SAFE_ABSENT,
		.from = SAFE_NONE, .rejected = damaged || unreadable, .failed = unreadable };
	safe_release(buf);
	return NULL;
}

bool safe_repair(const char *path, const safe_format_t *fmt, const void *data, safe_source_t from)
{
	unsigned pauses=2;
	refusal_t why={.pauses=&pauses};
	char src[528];
	if (from == SAFE_TEMP) {
		name_with(src, sizeof(src), path, ".tmp");
		if (!park_readable(path,&why))
			return false;
		STEP();
		return rename(src, path) == 0;
	}
	if (from != SAFE_BACKUP)
		return false;
	// the .bak stays as it is; the copy is staged under its own name
	name_with(src, sizeof(src), path, ".rep");
	if (!write_tmp(src, data, fmt->size, &why) || !park_readable(path,&why)) {
		remove(src);
		return false;
	}
	STEP();
	if (rename(src, path)) {
		remove(src);
		return false;
	}
	return true;
}

bool safe_stat(const char *path, const safe_format_t *fmt, time_t *mtime)
{
	unsigned pauses = 2;
	refusal_t why = {.pauses = &pauses};
	bool unsure = false;
	if (mtime) *mtime = 0;
	for (safe_source_t s = SAFE_CURRENT; s <= SAFE_TEMP; s++) {
		char name[SAFE_PATH_CAP];
		struct stat st;
		if (!safe_candidate_path(name, path, s)) return true;
		if (stat(name, &st)) {
			unsure |= errno != ENOENT;
			continue;
		}
		if (s == SAFE_TEMP) {
			copy_t copy = read_copy(name, fmt, NULL, &why, true, NULL);
			unsure |= copy == UNREADABLE;
			if (!usable(copy)) continue;
		}
		if (mtime) *mtime = st.st_mtime;
		return true;
	}
	return unsure;
}

void safe_remove(const char *path)
{
	safe_invalidate_owner(path);
	static const char *const ext[] = { "", ".bak", ".tmp", ".rep" };   // a .bad stays
	char other[528];
	for (size_t i = 0; i < sizeof(ext) / sizeof(ext[0]); i++) {
		name_with(other, sizeof(other), path, ext[i]);
		remove(other);
	}
}

/* Shared writer reservations, including callers which do not use safefile. */
#include "../../include/breadbox/bb_writers.h"

/* High bit is the exclusive installer; low bits count reserved writers. */
static unsigned writers;
static unsigned writer_faults;
#define EXCLUSIVE (1u<<31)
bool bb_writer_begin(void)
{
 unsigned old=__atomic_load_n(&writers,__ATOMIC_ACQUIRE);
 do {if(old&EXCLUSIVE)return false;if(old>=EXCLUSIVE-1){__atomic_fetch_add(&writer_faults,1,__ATOMIC_RELAXED);return false;}}
 while(!__atomic_compare_exchange_n(&writers,&old,old+1,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE));
 return true;
}
void bb_writer_end(void)
{unsigned old=__atomic_load_n(&writers,__ATOMIC_ACQUIRE);do {if(!old || (old&EXCLUSIVE)){__atomic_fetch_add(&writer_faults,1,__ATOMIC_RELAXED);return;}}while(!__atomic_compare_exchange_n(&writers,&old,old-1,false,__ATOMIC_RELEASE,__ATOMIC_ACQUIRE));}
bool bb_writers_busy(void){return __atomic_load_n(&writers,__ATOMIC_ACQUIRE)!=0 || __atomic_load_n(&writer_faults,__ATOMIC_RELAXED)!=0;}
bool bb_writers_try_exclusive(void)
{if(__atomic_load_n(&writer_faults,__ATOMIC_RELAXED))return false;unsigned old=0;return __atomic_compare_exchange_n(&writers,&old,EXCLUSIVE,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);}
void bb_writers_release_exclusive(void)
{unsigned old=EXCLUSIVE;if(!__atomic_compare_exchange_n(&writers,&old,0,false,__ATOMIC_RELEASE,__ATOMIC_ACQUIRE))__atomic_fetch_add(&writer_faults,1,__ATOMIC_RELAXED);}
bool bb_writers_exclusive(void){return (__atomic_load_n(&writers,__ATOMIC_ACQUIRE)&EXCLUSIVE)!=0;}
