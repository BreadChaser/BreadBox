/* Host test for the 3DS camera reopen, per-frame capture, teardown, retry,
 * and APT suspend logic in platform/3ds/bb_forwarder_cam.inc. */
#include <assert.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bb_wait.h"

typedef uint32_t u32;
typedef int16_t s16;

typedef enum {
	APTHOOK_ONSUSPEND = 0,
	APTHOOK_ONRESTORE,
	APTHOOK_ONSLEEP,
	APTHOOK_ONWAKEUP,
	APTHOOK_ONEXIT,
} APT_HookType;

enum {
	SELECT_NONE = 0,
	SELECT_OUT1 = 1,
	PORT_CAM1 = 1,
	SIZE_QVGA = 1,
	CONTEXT_A = 1,
	OUTPUT_RGB_565 = 1,
	FRAME_RATE_15 = 1,
};

typedef struct {
	bool cam_active;
	bool cam_suspended;
	u32 cam_transfer_bytes;
} fw_media_rt;

static fw_media_rt rt_storage;
static fw_media_rt *rt = &rt_storage;

/* --- Call trace and failure injection --- */
static char log_buf[4096];
static size_t log_len;
static void log_printf(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(log_buf + log_len, sizeof(log_buf) - log_len, fmt, ap);
	va_end(ap);
	if (n > 0) {
		size_t add = (size_t)n;
		if (add >= sizeof(log_buf) - log_len)
			add = sizeof(log_buf) - log_len - 1;
		log_len += add;
	}
}

static char trace[256];
static size_t trace_len;
static void trace_add(char c)
{
	if (trace_len + 1 < sizeof(trace)) {
		trace[trace_len++] = c;
		trace[trace_len] = '\0';
	}
}

static int fail_init_left;
static int fail_activate_left;
static int fail_start_left;
static int fail_wait_left;
static Result fail_rc = (Result)0xD8E007F7;
static Result recv_rc;
static Result wait_rc;
static bool apt_running = true;
static int apt_stop_after_sleeps = -1;
static int sleep_calls;
static s64 last_sleep_ns;
static int close_handle_calls;

static bool aptMainLoop(void) { return apt_running; }
static void svcSleepThread(s64 ns)
{
	++sleep_calls;
	last_sleep_ns = ns;
	if (apt_stop_after_sleeps >= 0 && sleep_calls >= apt_stop_after_sleeps)
		apt_running = false;
}

Result svcWaitSynchronization(Handle h, s64 timeout)
{
	assert(h == 42 && timeout == 1000000000LL);
	trace_add('W');
	if (fail_wait_left > 0) { --fail_wait_left; return (Result)0x09401BFE; }
	return wait_rc;
}
Result svcCloseHandle(Handle h)
{
	assert(h == 42);
	++close_handle_calls;
	return 0;
}

static Result camInit(void)
{
	trace_add('I');
	if (fail_init_left > 0) { --fail_init_left; return fail_rc; }
	return 0;
}
static void camExit(void) { trace_add('E'); }
static Result CAMU_SetSize(u32 s, u32 sz, u32 ctx) { (void)s; (void)sz; (void)ctx; return 0; }
static Result CAMU_SetOutputFormat(u32 s, u32 f, u32 ctx) { (void)s; (void)f; (void)ctx; return 0; }
static Result CAMU_SetFrameRate(u32 s, u32 r) { (void)s; (void)r; return 0; }
static Result CAMU_SetNoiseFilter(u32 s, bool e) { (void)s; (void)e; return 0; }
static Result CAMU_SetAutoExposure(u32 s, bool e) { (void)s; (void)e; return 0; }
static Result CAMU_SetAutoWhiteBalance(u32 s, bool e) { (void)s; (void)e; return 0; }
static Result CAMU_SetTrimming(u32 p, bool e) { (void)p; (void)e; return 0; }
static Result CAMU_GetMaxBytes(u32 *out, s16 w, s16 h) { (void)w; (void)h; *out = 1024; return 0; }
static Result CAMU_SetTransferBytes(u32 p, u32 b, s16 w, s16 h) { (void)p; (void)b; (void)w; (void)h; return 0; }
static Result CAMU_Activate(u32 s)
{
	if (s == SELECT_NONE) { trace_add('0'); return 0; }
	trace_add('A');
	if (fail_activate_left > 0) { --fail_activate_left; return fail_rc; }
	return 0;
}
static Result CAMU_ClearBuffer(u32 p) { (void)p; trace_add('C'); return 0; }
static Result CAMU_StartCapture(u32 p)
{
	(void)p;
	trace_add('S');
	if (fail_start_left > 0) { --fail_start_left; return fail_rc; }
	return 0;
}
static Result CAMU_StopCapture(u32 p) { (void)p; trace_add('T'); return 0; }
static Result CAMU_SetReceiving(Handle *ev, void *buf, u32 p, u32 bytes, s16 xfer)
{
	(void)buf; (void)p;
	trace_add('R');
	assert(bytes == 320u * 240u * 2u && xfer == 1024);
	if (R_FAILED(recv_rc))
		return recv_rc;
	*ev = 42;
	return 0;
}

#include "bb_forwarder_cam.inc"

static void reset_mocks(void)
{
	memset(&rt_storage, 0, sizeof(rt_storage));
	rt = &rt_storage;
	log_buf[0] = '\0';
	log_len = 0;
	trace[0] = '\0';
	trace_len = 0;
	fail_init_left = fail_activate_left = fail_start_left = fail_wait_left = 0;
	recv_rc = 0;
	wait_rc = 0;
	apt_running = true;
	apt_stop_after_sleeps = -1;
	sleep_calls = 0;
	last_sleep_ns = 0;
	close_handle_calls = 0;
}

int main(void)
{
	static uint16_t frame[320 * 240];
	unsigned w = 0, h = 0;

	/* 1. Clean open leaves PORT_CAM1 stopped (IAC); each cam_capture runs canonical per-frame
	 * ClearBuffer ('C') -> SetReceiving ('R') -> StartCapture ('S') -> wait ('W') -> StopCapture ('T').
	 * cam_close runs StopCapture ('T') -> ClearBuffer ('C') -> Activate(NONE) ('0') -> camExit ('E'). */
	reset_mocks();
	assert(cam_open(&w, &h) && w == 320 && h == 240 && rt->cam_active);
	assert(strcmp(trace, "IAC") == 0);
	trace_len = 0; trace[0] = '\0';
	assert(cam_capture(frame, 320, 240));
	assert(strcmp(trace, "CRSWT") == 0);
	trace_len = 0; trace[0] = '\0';
	cam_close();
	assert(!rt->cam_active && strcmp(trace, "TC0E") == 0);

	/* Immediate 2nd open + capture succeeds cleanly. */
	assert(cam_open(&w, &h) && rt->cam_active);
	assert(cam_capture(frame, 320, 240));
	cam_close();
	assert(!rt->cam_active && close_handle_calls == 2);

	/* 2. Transient camInit() failure (e.g. QTM holding camera) recovers on retry 3.
	 * camInit failures do NOT call cam_teardown; sleep is 150ms each retry. */
	reset_mocks();
	fail_init_left = 2;
	assert(cam_open(&w, &h) && rt->cam_active);
	assert(sleep_calls == 2 && last_sleep_ns == 150000000LL);
	assert(strcmp(trace, "IIIAC") == 0);
	assert(strstr(log_buf, "cam_open retry 1 step=0") != NULL);
	assert(strstr(log_buf, "cam_open retry 2 step=0") != NULL);
	cam_close();

	/* 3. Transient CAMU_Activate() failure cleans up with full TC0E teardown before sleeping and retrying. */
	reset_mocks();
	fail_activate_left = 2;
	assert(cam_open(&w, &h) && rt->cam_active);
	assert(sleep_calls == 2);
	assert(strcmp(trace, "IATC0EIATC0EIAC") == 0);
	assert(strstr(log_buf, "cam_open retry 1 step=10") != NULL);
	assert(strstr(log_buf, "cam_open retry 2 step=10") != NULL);
	cam_close();

	/* 4. Exhausted retries (initial + 4 retries = 5 attempts, 4 sleeps) logs final failure and leaves camera inactive. */
	reset_mocks();
	fail_activate_left = 10;
	assert(!cam_open(&w, &h) && !rt->cam_active);
	assert(sleep_calls == 4);
	assert(strstr(log_buf, "cam_open retry 4 step=10") != NULL);
	assert(strstr(log_buf, "cam_open failed step=10") != NULL);

	/* 5. aptMainLoop() becoming false aborts retries promptly without spinning. */
	reset_mocks();
	fail_init_left = 10;
	apt_stop_after_sleeps = 1;
	assert(!cam_open(&w, &h) && !rt->cam_active);
	assert(sleep_calls == 1);
	assert(strstr(log_buf, "cam_open failed step=0") != NULL);

	/* 6. APT suspend closes camera immediately, marks cam_suspended, and next cam_capture re-opens (even with retry). */
	reset_mocks();
	assert(cam_open(&w, &h) && rt->cam_active);
	trace_len = 0; trace[0] = '\0';
	fw_media_apt_cb(APTHOOK_ONSUSPEND, NULL);
	assert(!rt->cam_active && rt->cam_suspended && strcmp(trace, "TC0E") == 0);
	fail_activate_left = 1;
	assert(cam_capture(frame, 320, 240));
	assert(rt->cam_active && !rt->cam_suspended && sleep_calls == 1);

	/* Sleep and exit hooks also close active camera; calling when inactive is a no-op. */
	trace_len = 0; trace[0] = '\0';
	fw_media_apt_cb(APTHOOK_ONSLEEP, NULL);
	assert(!rt->cam_active && rt->cam_suspended && strcmp(trace, "TC0E") == 0);
	cam_close();
	assert(!rt->cam_active && !rt->cam_suspended);
	trace_len = 0; trace[0] = '\0';
	fw_media_apt_cb(APTHOOK_ONEXIT, NULL);
	assert(!rt->cam_active && !rt->cam_suspended && trace[0] == '\0');

	/* 7. Transient 1st-attempt capture timeout recovers cleanly via cam_open() + 2nd attempt! */
	reset_mocks();
	assert(cam_open(&w, &h));
	trace_len = 0; trace[0] = '\0';
	fail_wait_left = 1;
	assert(cam_capture(frame, 320, 240));
	/* Attempt 1: CRSWT (timeout) -> Attempt 2: reopen (TC0EIAC) -> CRSWT (ok). */
	assert(strcmp(trace, "CRSWTTC0EIACCRSWT") == 0);
	assert(close_handle_calls == 2);
	assert(strstr(log_buf, "cam_capture wait timeout attempt=1") != NULL);

	/* Transient StartCapture failure closes event handle, stops capture, reopens, and succeeds on attempt 2. */
	trace_len = 0; trace[0] = '\0';
	fail_start_left = 1;
	assert(cam_capture(frame, 320, 240));
	assert(strcmp(trace, "CRSTTC0EIACCRSWT") == 0);
	assert(close_handle_calls == 4);
	assert(strstr(log_buf, "cam_capture StartCapture failed attempt=1") != NULL);

	/* 8. Persistent cam_capture failures log diagnostics on both attempts and fail cleanly. */
	reset_mocks();
	assert(cam_open(&w, &h));
	recv_rc = (Result)0xC8A01801;
	assert(!cam_capture(frame, 320, 240));
	assert(strstr(log_buf, "cam_capture SetReceiving failed attempt=1 rc=c8a01801") != NULL);
	assert(strstr(log_buf, "cam_capture SetReceiving failed attempt=2 rc=c8a01801") != NULL);
	recv_rc = 0;
	wait_rc = (Result)0x09401BFE; /* persistent timeout */
	assert(!cam_capture(frame, 320, 240));
	assert(strstr(log_buf, "cam_capture wait timeout attempt=1") != NULL);
	assert(strstr(log_buf, "cam_capture wait timeout attempt=2") != NULL);
	cam_close();

	printf("forwarder camera lifecycle tests (per-frame capture, teardown, retry, APT suspend, timeout recovery) PASS\n");
	return 0;
}
