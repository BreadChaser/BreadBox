// Run the real devnet worker against loopback with host substitutes for libctru.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <assert.h>
#include <errno.h>
#include <unistd.h>
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t s32;
typedef unsigned long long u64;
typedef pthread_mutex_t LightLock;
typedef struct {
	pthread_t id;
	void (*entry)(void *);
	void *arg;
} *Thread;
#define PATH_LEN 512
#include "bb_paths.h"
#define CUR_THREAD_HANDLE 0
#define U64_MAX UINT64_MAX
#define R_FAILED(x) ((x) < 0)
#define R_SUCCEEDED(x) ((x) >= 0)
#define SOL_CONFIG 1
#define NETOPT_IP_INFO 1
#define GFX_TOP 0
#define GFX_BOTTOM 1
#define GFX_LEFT 0
#define GFX_RIGHT 1
typedef int gfx3dSide_t;
typedef int gfxScreen_t;
typedef struct {
	struct in_addr ip, netmask, broadcast;
} SOCU_IPInfo;
void LightLock_Init(LightLock *l)
{
	pthread_mutex_init(l, NULL);
}
void LightLock_Lock(LightLock *l)
{
	pthread_mutex_lock(l);
}
void LightLock_Unlock(LightLock *l)
{
	pthread_mutex_unlock(l);
}
u64 osGetTime(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000ULL + t.tv_nsec / 1000000;
}
static bool hold_accept;
static bool accept_returns_on_poll;
static pthread_mutex_t accept_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t accept_event = PTHREAD_COND_INITIALIZER;
static _Atomic bool in_accept;
static bool release_accept, listener_returned;
static pthread_t test_thread;
static unsigned retirement_polls;
void svcSleepThread(u64 ns)
{
	if (hold_accept && pthread_equal(test_thread, pthread_self())) {
		assert(ns == 10000000);
		retirement_polls++;
		if (accept_returns_on_poll) {
			/* Let the listener take its turn during the watchdog's first sleep. */
			pthread_mutex_lock(&accept_lock);
			release_accept = true;
			pthread_cond_broadcast(&accept_event);
			while (!listener_returned) pthread_cond_wait(&accept_event, &accept_lock);
			pthread_mutex_unlock(&accept_lock);
		}
		return;
	}
	if (accept_returns_on_poll) return;
	struct timespec t = {ns / 1000000000, ns % 1000000000};
	nanosleep(&t, NULL);
}
void svcGetThreadPriority(s32 *p, int handle)
{
	(void)handle;
	*p = 32;
}
void *trampoline(void *arg)
{
	Thread t = arg;
	t->entry(t->arg);
	if (accept_returns_on_poll) {
		pthread_mutex_lock(&accept_lock);
		listener_returned = true;
		pthread_cond_signal(&accept_event);
		pthread_mutex_unlock(&accept_lock);
	}
	return NULL;
}
Thread threadCreate(void (*entry)(void *), void *arg, size_t stack, int priority, int core, bool detach)
{
	(void)stack;
	(void)priority;
	(void)core;
	(void)detach;
	Thread t = calloc(1, sizeof(*t));
	t->entry = entry;
	t->arg = arg;
	if (pthread_create(&t->id, NULL, trampoline, t)) {
		free(t);
		return NULL;
	}
	return t;
}
int threadJoin(Thread t, u64 ns)
{
	if (!ns) return pthread_tryjoin_np(t->id, NULL);
	if (ns == UINT64_MAX) return pthread_join(t->id, NULL);
	struct timespec deadline;
	clock_gettime(CLOCK_REALTIME, &deadline);
	deadline.tv_nsec += ns;
	deadline.tv_sec += deadline.tv_nsec / 1000000000;
	deadline.tv_nsec %= 1000000000;
	return pthread_timedjoin_np(t->id, NULL, &deadline);
}
void threadFree(Thread t)
{
	free(t);
}
void log_printf(const char *fmt, ...)
{
	(void)fmt;
}
int socInit(void *buf, size_t size)
{
	(void)buf;
	(void)size;
	return 0;
}
static _Atomic unsigned sockets_closed, soc_exits;
void socExit(void)
{
	assert(!in_accept);
	if (hold_accept) assert(sockets_closed == 1);
	soc_exits++;
}
static int test_accept(int fd, struct sockaddr *addr, socklen_t *len)
{
	if (!hold_accept) return accept(fd, addr, len);
	pthread_mutex_lock(&accept_lock);
	in_accept = true;
	pthread_cond_broadcast(&accept_event);
	while (!release_accept) pthread_cond_wait(&accept_event, &accept_lock);
	in_accept = false;
	pthread_mutex_unlock(&accept_lock);
	errno = EAGAIN;
	return -1;
}
static int test_close(int fd)
{
	if (hold_accept) {
		assert(!in_accept);
		sockets_closed++;
	}
	return close(fd);
}
int SOCU_GetNetworkOpt(int level, int opt, void *value, socklen_t *len)
{
	(void)level;
	(void)opt;
	(void)len;
	SOCU_IPInfo *ip = value;
	ip->ip.s_addr = inet_addr("127.0.0.1");
	ip->netmask.s_addr = inet_addr("255.0.0.0");
	return 0;
}
int test_bind(int fd, const struct sockaddr *addr, socklen_t len)
{
	struct sockaddr_in ip = *(const struct sockaddr_in *)addr;
	ip.sin_addr.s_addr = inet_addr("127.0.0.1");
	ip.sin_port = 0;
	return bind(fd, (struct sockaddr *)&ip, len);
}
#define accept test_accept
#define bind test_bind
#define closesocket test_close
static bool eye_queue_waited;
void video_gpu_wait_previous(void) { eye_queue_waited = true; }
void C3D_FrameSync(void) {}
void gfxSetDoubleBuffering(int screen, bool enabled)
{
	(void)screen;
	(void)enabled;
}
u8 *gfxGetFramebuffer(int screen, int eye, u16 *rows, u16 *cols)
{
	if (eye == GFX_RIGHT) {   /* the queue swapping both eyes was waited for */
		assert(eye_queue_waited);
		eye_queue_waited = false;
	}
	static u8 fb[400 * 240 * 3];
	*rows = 240;
	*cols = screen ? 320 : 400;
	for (size_t i = 0; i < sizeof(fb); i += 3) {
		fb[i] = 0;
		fb[i + 1] = eye == GFX_RIGHT ? 64 : 128;
		fb[i + 2] = 255;
	}
	return fb;
}
void GSPGPU_InvalidateDataCache(void *buf, size_t n)
{
	(void)buf;
	(void)n;
}
int g_syscore_pct = 0;
bool g_new3ds = false;
bool dev_remote = true, dev_bench = false;
char dev_token[96] = "test-token", dev_update_url[256];
bool dev_update(const char *args, char *out, size_t n)
{
	(void)args;
	snprintf(out, n, "{\"ok\":false,\"error\":\"mock update rejected\"}");
	return false;
}
int archive_getmtime(const char *name, u64 *mtime)
{
	if (!strncmp(name, "sdmc:/large/", sizeof("sdmc:/large/") - 1)
	    && access("listing-release", F_OK)) {
		FILE *started = fopen("listing-started", "w");
		if (started) fclose(started);
		u64 deadline = osGetTime() + 10000;
		while (access("listing-release", F_OK) && osGetTime() < deadline)
			svcSleepThread(1000000);
	}
	struct stat st;
	if (stat(name, &st))
		return -1;
	*mtime = st.st_mtime;
	return 0;
}
// put-game uploads into the configured games folder
static struct { char games_dir[PATH_LEN]; } g_cfg __attribute__((unused));
#include "../../../include/breadbox/clip.h"
#include <malloc.h>
static bool fail_allocation;
static void *test_alloc(size_t size) { return fail_allocation ? NULL : malloc(size); }
#define malloc test_alloc
#include "../../../platform/3ds/dev_png.c"
#undef malloc
#include "../../../platform/3ds/devnet.c"
#include "shot.inc"

static void retire_while_accepting(bool accept_ready)
{
	hold_accept = true;
	accept_returns_on_poll = accept_ready;
	test_thread = pthread_self();
	devnet_init();
	assert(worker && server >= 0);
	pthread_mutex_lock(&accept_lock);
	while (!in_accept) pthread_cond_wait(&accept_event, &accept_lock);
	pthread_mutex_unlock(&accept_lock);

	if (accept_ready) {
		devnet_retire_listener();
		assert(retirement_polls == 1 && !soc_exits && sockets_closed == 1);
		assert(!__atomic_load_n(&listener_open, __ATOMIC_ACQUIRE) && server == -1);
		assert(devnet_exit_timeout(UINT64_MAX) && soc_exits == 1);
		puts("Ready accept: terminal retirement closes the socket before releasing SOC on clean exit");
		return;
	}

	/* A stalled UI can own this lock when the watchdog asks the listener to stop. */
	LightLock_Lock(&lock);
	devnet_retire_listener();
	LightLock_Unlock(&lock);
	assert(retirement_polls == 15 && !soc_exits && !sockets_closed);
	assert(!devnet_exit_timeout(0) && !soc_exits && !sockets_closed);

	pthread_mutex_lock(&accept_lock);
	release_accept = true;
	pthread_cond_broadcast(&accept_event);
	pthread_mutex_unlock(&accept_lock);
	assert(devnet_exit_timeout(UINT64_MAX));
	assert(sockets_closed == 1 && soc_exits == 1 && server == -1 && !worker);
	unsigned polls = retirement_polls;
	devnet_retire_listener();
	assert(retirement_polls == polls);
	puts("Held accept: terminal retirement leaves SOC alone, clean join closes the socket before SOC");
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--shots")) {
		check_shots();
		return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "--retire-listener")) {
		retire_while_accepting(false);
		return 0;
	}
	if (argc == 2 && !strcmp(argv[1], "--retire-listener-ready")) {
		retire_while_accepting(true);
		return 0;
	}
	if (getenv("DEV_TEST_NO_TOKEN")) dev_token[0] = 0;   // the tokenless-server case (client_test.py: NoToken)
	/* The worker must never share a core with the main thread at a lower priority (a game that
	   cannot sleep would starve every `shot`): system core when granted, core 2 on a New 3DS
	   without it (emulator), above main only on an Old 3DS without it. */
	int core = -1;
	assert(devnet_place(30, false, 0x30, &core) == 0x38 && core == 1);
	assert(devnet_place(35, true, 0x30, &core) == 0x38 && core == 1);
	assert(devnet_place(0, true, 0x30, &core) == 0x38 && core == 2);
	assert(devnet_place(0, false, 0x30, &core) == 0x2F && core == 0);
    mkdir("sdmc:",0777); mkdir("sdmc:/3ds",0777); mkdir(BBP_ROOT,0777);
    mkdir(BBP_DEV_DIR,0777);
    mkdir(BBP_RECORDINGS_DIR,0777); mkdir(BBP_RECORDINGS_DIR "/Crash",0777);
    FILE *clip=fopen(BBP_RECORDINGS_DIR "/Crash/1.inp","wb");
    if (!clip) return 1;
    fputs("input fixture",clip); fclose(clip);
    clip=fopen(BBP_RECORDINGS_DIR "/Crash/1.state","wb");
    if (!clip) return 1;
    char chunk[8192]; memset(chunk,42,sizeof(chunk));
    for (int k=0;k<544;k++) fwrite(chunk,1,sizeof(chunk),clip);
    fclose(clip);
	/* File API fixtures: states, Luma dumps, rotated logs, a large file. */
	mkdir(BBP_STATES_DIR, 0777);
	FILE *f = fopen(BBP_STATES_DIR "/Silent Hill (USA).st2", "wb");
	for (int k = 0; f && k < 544; k++) fwrite(chunk, 1, sizeof(chunk), f);
	if (f) fclose(f);
	f = fopen(BBP_STATES_DIR "/Silent Hill (USA).st2.thm", "wb");
	u32 thm[3] = {0x48543350, 256 | 192 << 16, 1792400000};
	if (f) { fwrite(thm, 1, sizeof(thm), f); fclose(f); }
	f = fopen(BBP_STATES_DIR "/Silent Hill (USA).sta", "wb");
	if (f) { fputs("auto", f); fclose(f); }
	mkdir("sdmc:/luma", 0777); mkdir("sdmc:/luma/dumps", 0777); mkdir("sdmc:/luma/dumps/arm11", 0777);
	f = fopen("sdmc:/luma/dumps/arm11/crash_dump_00000004.dmp", "wb");
	if (f) { fputs("DUMP", f); fclose(f); }
	mkdir(BBP_LOGS_DIR, 0777);
	f = fopen(BBP_LOG_FILE, "w"); if (f) { fputs("now\n", f); fclose(f); }
	f = fopen(BBP_LOG_ROTATED(1), "w"); if (f) { fputs("crashed\n", f); fclose(f); }
	f = fopen(BBP_CONFIG_FILE, "w"); if (f) { fputs("old=1\n", f); fclose(f); }
	mkdir("sdmc:/roms", 0777);
	f = fopen("sdmc:/roms/big.bin", "wb");
	for (int k = 0; f && k < 2048; k++) fwrite(chunk, 1, sizeof(chunk), f);
	if (f) fclose(f);
	devnet_init();
	if (server < 0 || !worker)
		return 1;
	struct sockaddr_in addr;
	socklen_t n = sizeof(addr);
	getsockname(server, (struct sockaddr *)&addr, &n);
	printf("%u\n", ntohs(addr.sin_port));
	fflush(stdout);
	devnet_status("{\"ok\":true,\"game\":\"Crash\"}");
	for (int i = 0; i < 65; i++) {
		dev_measurement m = {.seq = i + 1, .ms = i * 1000};
		m.v[0] = 59.5;
		m.v[6] = -1;
		strcpy(m.audio, "audio \"quoted\"\nline");
		devnet_sample(&m, false);
	}
	while (true) {
		char command[DEV_COMMAND_MAX];
		if (devnet_take(command)) {
			if (!strcmp(command, "shot eyes")) {
				devnet_shot_eyes(NULL);
				devnet_reply("{\"ok\":true}");
			} else if (!strcmp(command, "shot both")) {
				devnet_shot(NULL, true);
				devnet_reply("{\"ok\":true}");
			} else if (!strcmp(command, "busy on")) {
				devnet_busy(true);
				devnet_reply("{\"ok\":true}");
			} else if (!strcmp(command, "busy off")) {
				devnet_busy(false);
				devnet_reply("{\"ok\":true}");
			} else if (!strcmp(command, "update mock"))
				devnet_update_reply("mock");
			else if (!strcmp(command, "_update_failed"))
				devnet_notification_done();
			else if (!strcmp(command, "exit")) {
				devnet_reply("{\"ok\":true}");
				break;
			} else
				devnet_reply("{\"ok\":true,\"applied_on_main\":true}");
		}
		svcSleepThread(1000000);
	}
	devnet_exit();
	return 0;
}
