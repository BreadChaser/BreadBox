/* The real log.c on the host: libctru's locks, events, thread and sockets as recording stand-ins, and the
 * file calls counted (opens, writes, flushes, closes). Included by close.c and kept_drain.c. */
typedef bool LightLock;
typedef bool LightEvent;
enum { RESET_ONESHOT };
static void (*worker_entry)(void *);
static bool closing, scheduling_worker, allow_locks = true;
static unsigned locks, opens, writes, flushes, closes;
static unsigned waits, space_queries;
typedef struct { u32 clusterSize, freeClusters, totalClusters; } FS_ArchiveResource;
static int FSUSER_GetSdmcArchiveResource(FS_ArchiveResource *sd)
{
 space_queries++;
 *sd = (FS_ArchiveResource){32768, 163840, 1048576};
 return 0;
}
static void stop_worker(void);
typedef void *Thread;

static void LightLock_Init(LightLock *lock) { *lock = false; }
static void LightLock_Lock(LightLock *lock)
{
 assert(allow_locks && !*lock);
 *lock = true;
 locks++;
}
static void LightLock_Unlock(LightLock *lock) { assert(*lock); *lock = false; }
static void LightEvent_Init(LightEvent *event, int mode) { assert(mode == RESET_ONESHOT); *event = false; }
static void LightEvent_Signal(LightEvent *event) { *event = true; }
static void LightEvent_Wait(LightEvent *event)
{
 assert(scheduling_worker);
 if (waits++ == 0) assert(*event);
 else stop_worker();
 *event = false;
}
static Thread threadCreate(void (*entry)(void *), void *arg, size_t stack, int priority, int core, bool detached)
{
 assert(!arg && stack && priority && core == 0 && !detached);
 worker_entry = entry;
 return &worker_entry;
}
static int threadJoin(Thread thread, uint64_t timeout)
{
 assert(thread == &worker_entry && timeout == UINT64_MAX);
 return 0;
}
static void threadFree(Thread thread) { assert(thread == &worker_entry); worker_entry = NULL; }

static bool aptShouldClose(void) { return closing; }
static uint64_t osGetTime(void) { return 1000; }
static int socInit(u32 *buffer, size_t size) { (void)buffer; (void)size; return -1; }
static void socExit(void) { assert(false); }
static int closesocket(int fd) { (void)fd; assert(false); return -1; }
#define R_SUCCEEDED(value) ((value) >= 0)

static FILE *record_open(const char *path, const char *mode)
{
 assert(path && (mode[0] == 'a' || mode[0] == 'w'));
 opens++;
 return tmpfile();
}
static const char *expect_on_close;   /* when set: the file must hold this text when it closes */
static bool seen_on_close;
static int record_close(FILE *file)
{
 closes++;
 if (expect_on_close) {
  char line[512];
  fflush(file);
  rewind(file);
  while (fgets(line, sizeof(line), file))
   seen_on_close |= strstr(line, expect_on_close) != NULL;
 }
 return fclose(file);
}
static int record_flush(FILE *file) { flushes++; return fflush(file); }
static int record_print(FILE *file, const char *format, ...)
{
 va_list args;
 va_start(args, format);
 writes++;
 int result = vfprintf(file, format, args);
 va_end(args);
 return result;
}
static int record_vprint(FILE *file, const char *format, va_list args)
{
 writes++;
 return vfprintf(file, format, args);
}
#define fopen record_open
#define fclose record_close
#define fflush record_flush
#define fprintf record_print
#define vfprintf record_vprint
#include "../../app/ui/log.c"
#undef fopen
#undef fclose
#undef fflush
#undef fprintf
#undef vfprintf
#include "../../systems/gba/gba_speed_log.c"

struct in_addr __3dslink_host;
int link3dsConnectToHost(bool in, bool out) { (void)in; (void)out; assert(false); return -1; }
bool bb_writers_exclusive(void) { return false; }
static void stop_worker(void) { writer_stop = true; }
