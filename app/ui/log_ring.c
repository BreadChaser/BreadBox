#include "app_policy.h"
#include "log_ring.h"
#ifdef __3DS__
#include <3ds.h>
#include "cold_code.h"
#define BB_LOG_LATE BB_LATE_BSS
#else
#include <pthread.h>
#define BB_LOG_LATE
#endif
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// No lock anywhere (log_ring.h): a line takes its place in one atomic step and is marked
// written after its bytes; the log's thread takes lines in order up to the first unmarked one.
// A record: a 4-byte header, then the line, rounded up to 4 bytes. The header is 0 until the
// line is in: what the reader has taken is zeroed again before its place is given back.
#define DONE 0x10000u   // header: the line is in
#define PAD  0x20000u   // header: the rest of the ring up to its end is skipped
static uint32_t words[LOG_RING_BYTES / 4];
static char *const ring = (char *)words;
static unsigned head, tail, dropped;   // bytes given out / taken (unsigned, wrap around)
static bool closed;
// The kept lines: three slots behind a small lock of their own, held only while bytes are copied
// (never for the file), so the menu never waits on the card and the writer never reads a slot
// the menu is changing. The slots are made once, by log_ring_init (static, they took 396 B of the few late zeroed
// bytes the image has left); if that fails, kept lines are counted as lost.
typedef struct { bool used; uint32_t seq, n; char line[LOG_RING_KEPT_LINE]; } kept_line;
static kept_line *kept BB_LOG_LATE;
static uint32_t kept_seq;
#ifdef __3DS__
static LightLock kept_lock;
#define KEPT_LOCK() LightLock_Lock(&kept_lock)
#define KEPT_UNLOCK() LightLock_Unlock(&kept_lock)
#else
static pthread_mutex_t kept_lock = PTHREAD_MUTEX_INITIALIZER;
#define KEPT_LOCK() pthread_mutex_lock(&kept_lock)
#define KEPT_UNLOCK() pthread_mutex_unlock(&kept_lock)
#endif

static unsigned size_of(unsigned n) { return (4 + n + 3) & ~3u; }
static void mark(unsigned at, uint32_t h) { __atomic_store_n(&words[at / 4], h, __ATOMIC_RELEASE); }

void log_ring_init(void)
{
	memset(words, 0, sizeof(words));
	if (!kept)
		kept = malloc(LOG_RING_KEPT * sizeof(*kept));
	if (kept)
		memset(kept, 0, LOG_RING_KEPT * sizeof(*kept));
	head = tail = dropped = kept_seq = 0;
#ifdef __3DS__
	LightLock_Init(&kept_lock);
#endif
	closed = false;
}

bool log_ring_put(const char *line, unsigned n)
{
	if (n > LOG_RING_LINE) n = LOG_RING_LINE;
	unsigned need = size_of(n), h, pad;
	for (;;) {
		h = __atomic_load_n(&head, __ATOMIC_RELAXED);
		unsigned t = __atomic_load_n(&tail, __ATOMIC_ACQUIRE), at = h % LOG_RING_BYTES;
		pad = LOG_RING_BYTES - at < need ? LOG_RING_BYTES - at : 0;   // a line never wraps
		if (h + pad + need - t > LOG_RING_BYTES) {
			__atomic_add_fetch(&dropped, 1, __ATOMIC_RELAXED);
			return false;
		}
		if (__atomic_compare_exchange_n(&head, &h, h + pad + need, true, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
			break;
	}
	if (pad) mark(h % LOG_RING_BYTES, DONE | PAD | pad);
	unsigned at = (h + pad) % LOG_RING_BYTES;
	memcpy(ring + at + 4, line, n);
	mark(at, DONE | n);
	return true;
}

// Under kept_lock: the line goes into a free slot, else over the oldest one (counted as lost).
static void put_kept_locked(const char *line, unsigned n, uint32_t seq)
{
	if (!kept) {
		__atomic_add_fetch(&dropped, 1, __ATOMIC_RELAXED);
		return;
	}
	int pick = 0;
	for (int i = 0; i < LOG_RING_KEPT; ++i)
		if (!kept[i].used || (kept[pick].used && kept[i].seq < kept[pick].seq))
			pick = i;
	if (kept[pick].used)
		__atomic_add_fetch(&dropped, 1, __ATOMIC_RELAXED);
	memcpy(kept[pick].line, line, n);
	kept[pick].n = n;
	kept[pick].seq = seq;
	kept[pick].used = true;
}

void log_ring_put_kept(const char *line, unsigned n)
{
	if (n > LOG_RING_KEPT_LINE) n = LOG_RING_KEPT_LINE;
	KEPT_LOCK();
	put_kept_locked(line, n, ++kept_seq);
	KEPT_UNLOCK();
}

// The kept lines first, oldest first: copied out under the lock, written after it. One the file
// refuses goes back (a newer kept line may make it give way: counted).
static unsigned drain_kept(bool (*write)(const char *p, unsigned n, void *ctx), void *ctx)
{
	kept_line out[LOG_RING_KEPT];
	unsigned count = 0, total = 0;
	KEPT_LOCK();
	for (int i = 0; kept && i < LOG_RING_KEPT; ++i)
		if (kept[i].used) {
			out[count++] = kept[i];
			kept[i].used = false;
		}
	KEPT_UNLOCK();
	for (unsigned i = 1; i < count; ++i)   // three at most: insertion sort by age
		for (unsigned k = i; k && out[k].seq < out[k - 1].seq; --k) {
			kept_line t = out[k];
			out[k] = out[k - 1];
			out[k - 1] = t;
		}
	unsigned done = 0;
	while (done < count && write(out[done].line, out[done].n, ctx))
		total += out[done++].n;
	if (done < count) {
		KEPT_LOCK();
		for (unsigned i = done; i < count; ++i)
			put_kept_locked(out[i].line, out[i].n, out[i].seq);
		KEPT_UNLOCK();
	}
	return total;
}

void log_ring_close(bool c) { __atomic_store_n(&closed, c, __ATOMIC_RELEASE); }
bool log_ring_closed(void) { return __atomic_load_n(&closed, __ATOMIC_ACQUIRE); }

unsigned log_ring_drain(bool (*write)(const char *p, unsigned n, void *ctx), void *ctx)
{
	unsigned total = log_ring_closed() ? 0 : drain_kept(write, ctx), t = __atomic_load_n(&tail, __ATOMIC_RELAXED);
	while (!log_ring_closed() && t != __atomic_load_n(&head, __ATOMIC_ACQUIRE)) {
		unsigned at = t % LOG_RING_BYTES;
		uint32_t h = __atomic_load_n(&words[at / 4], __ATOMIC_ACQUIRE);
		if (!(h & DONE)) break;   // given out, not written yet: the lines after it wait
		unsigned n = h & 0xffffu, size = h & PAD ? n : size_of(n);
		if (!(h & PAD)) {
			if (!write(ring + at + 4, n, ctx)) break;   // only what write() took leaves the ring
			total += n;
		}
		memset(ring + at, 0, size);
		__atomic_store_n(&tail, t += size, __ATOMIC_RELEASE);
	}
	return total;
}

unsigned log_ring_take_dropped(void) { return __atomic_exchange_n(&dropped, 0, __ATOMIC_RELAXED); }
