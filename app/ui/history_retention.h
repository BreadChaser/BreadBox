#ifndef HISTORY_RETENTION_H
#define HISTORY_RETENTION_H

#include "history.h"

enum { HIST_BATTERY_BYTES = 24u << 20, HIST_STATE_BYTES = 48u << 20 };
enum { SAFETY_RING, AUTO_RING };

typedef struct {
	hist_entry_t *oldest[2];
	unsigned count[2];
	uint64_t bytes;
} state_ring;

static inline void state_ring_note(state_ring *ring, hist_entry_t *entry, bool reserved)
{
	int cls = hist_auto(entry->kind);
	ring->bytes += (uint64_t)entry->size;
	if (ring->count[cls]++) ring->oldest[cls] = reserved ? NULL : entry;
}

/* A count-only overrun belongs to the class that grew. Under byte pressure,
 * safety additions can take space from automatic points until two remain.
 * An automatic addition can rotate its own class even at that floor. */
static inline hist_entry_t *state_ring_victim(const state_ring *ring, hist_kind_t added)
{
	if (added == HIST_KINDS) return NULL;
	int cls = hist_auto(added);
	if (ring->bytes > HIST_STATE_BYTES) {
		if (cls == AUTO_RING || ring->count[AUTO_RING] > 2) return ring->oldest[AUTO_RING];
		return ring->oldest[SAFETY_RING];
	}
	return ring->count[cls] > HIST_RING ? ring->oldest[cls] : NULL;
}

/* The cache knows only one state class and never has a spared entry. */
static inline bool state_ring_cached_full(const hist_entry_t *entries, int n, long new_size)
{
	uint64_t bytes = (uint64_t)new_size;
	for (int i = 0; i < n; i++) bytes += (uint64_t)entries[i].size;
	return n && (n >= HIST_RING || bytes > HIST_STATE_BYTES);
}

/* Battery backups retain their independent limit and existing trim behavior. */
static inline bool battery_ring_full(int *count, long *remaining, long bytes)
{
	if (*remaining >= 0) *remaining -= bytes;
	return ++*count > 1 && (*count > HIST_RING || *remaining < 0);
}

/* Automatic points go first. Within each priority, prune idle games down
 * to HIST_IDLE_KEEP before other entries. */
typedef struct {
	hist_entry_t e;
	int group, priority;
	bool pending;
} budget_t;

static inline int budget_priority(hist_kind_t kind, int rank, time_t idle)
{
	return 2 * !hist_auto(kind) + (rank < HIST_IDLE_KEEP || idle < HIST_IDLE_DAYS * 86400L);
}

static inline bool budget_older(const budget_t *a, const budget_t *b)
{
	return a->e.when < b->e.when ||
	       (a->e.when == b->e.when && a->group == b->group && a->e.seq < b->e.seq);
}

// the calendar day (the 3DS clock and file times are local time already;
// no time zone library code is linked for this)
static inline long day_of(time_t t)
{
	return (long)(t / 86400);
}

#endif
