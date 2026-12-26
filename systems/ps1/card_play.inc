/* One batch at a time. Only the game thread owns dirty flags and shadows.
 * A successful snapshot becomes the shadow, so collection needs no copy. */
#if defined(__3DS__) || defined(BB_CARD_PLAY_TEST)
#include "bb_save.h"
typedef struct {
	u8 *copy, **shadow;
	bool *dirty, ok, pinned;
	u64 *retry, failed_at;
	const char *path, *label;
	card_hist_t *hist;
	size_t bytes;
	unsigned worker_us;
} card_job;
static BB_LATE_BSS card_job jobs[3];
static BB_LATE_BSS bool capturing, active_batch, batch_done;
static BB_LATE_BSS unsigned capture_us;

#ifdef __3DS__
static u64 card_ticks(void) { return svcGetSystemTick(); }
static unsigned elapsed_us(u64 start)
{
	return (unsigned)((card_ticks() - start) * 1000000 / SYSCLOCK_ARM11);
}
#else
static u64 card_ticks(void) { return 0; }
static unsigned elapsed_us(u64 start) { return start; }
#endif

static BB_MENU_CODE void run_cards(void *unused)
{
	(void)unused;
	for (unsigned i = 0; i < 3; i++) {
		card_job *j = &jobs[i];
		if (!j->dirty) continue;
		u64 start = card_ticks();
		j->ok = card_write(j->path, j->copy, *j->shadow, j->bytes, j->label, j->hist, &j->pinned);
		if (!j->ok) j->failed_at = osGetTime();
		j->worker_us = elapsed_us(start);
	}
	__atomic_store_n(&batch_done, true, __ATOMIC_RELEASE);
}

static BB_MENU_CODE bool collect_cards(void)
{
	bool saved = false;
	for (unsigned i = 0; i < 3; i++) {
		card_job *j = &jobs[i];
		if (!j->dirty) continue;
		log_printf("card write %u game_us=%u worker_us=%u ok=%u\n", i, capture_us, j->worker_us, j->ok);
		card_alerts(j->pinned, j->ok);
		if (j->ok) {
			u8 *old = *j->shadow;
			*j->shadow = j->copy;
			j->copy = old;
			*j->dirty = false;
			saved = true;
		} else *j->retry = j->failed_at + CARD_RETRY_MS;
		j->dirty = NULL;
	}
	active_batch = false;
	return saved;
}

BB_MENU_CODE bool cards_play_pending(void)
{
	return active_batch && !__atomic_load_n(&batch_done, __ATOMIC_ACQUIRE);
}

static BB_MENU_CODE void cards_join_play(void)
{
	if (!active_batch) return;
	if (cards_play_pending()) bb_save_settle();
	collect_cards();
}

static BB_MENU_CODE void reserve_card(unsigned i, size_t bytes)
{
	free(jobs[i].copy);
	jobs[i].copy = bytes ? malloc(bytes) : NULL;
	jobs[i].bytes = bytes;
}

static BB_MENU_CODE bool capture_card(unsigned i, const void *data, size_t prefix, size_t bytes,
	u8 **shadow, bool *dirty, u64 *retry, const char *path, const char *label, card_hist_t *hist)
{
	card_job *j = &jobs[i];
	if (!capturing || !j->copy || j->bytes != bytes) return false;
	if (prefix) memcpy(j->copy, *shadow, prefix);
	memcpy(j->copy + prefix, data, bytes - prefix);
	j->dirty = dirty;
	j->shadow = shadow;
	j->retry = retry;
	j->path = path;
	j->label = label;
	j->hist = hist;
	*dirty = true;
	active_batch = true;
	return true;
}
#else
#define cards_join_play() ((void)0)
#define reserve_card(i, bytes) ((void)0)
#define capture_card(...) false
#endif
