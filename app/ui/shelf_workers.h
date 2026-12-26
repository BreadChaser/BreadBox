/* App-side worker & hook interface for the Home-only Shelf UI (home.bbh).
 * Keeps aptHook, bb_index_defer_*, and shelf_scene_launch_settled in BreadBox.elf
 * so home.bbh never queues or registers code pointers that could outlive unmap.
 * GPL-2.0-or-later. */
#ifndef BB_SHELF_WORKERS_H
#define BB_SHELF_WORKERS_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* App-owned APT suspend/sleep hook for shelf.c follow_off(). */
void bb_shelf_apt_hook_ensure(void);
bool bb_shelf_apt_suspended_take(void);

/* App-owned launch-settled flag read by spine_kept.c in BreadBox.elf. */
void bb_shelf_set_launch_settled(bool settled);

/* App-owned shelf color restore worker (bb_index_defer_visible). */
bool bb_shelf_colors_defer_restore(void);
int bb_shelf_colors_restore_poll(void **out_data, int *out_n);
void bb_shelf_colors_restore_cancel(void);
void bb_shelf_colors_kept_save(bool saved, int nboxes, int nrows, unsigned generation, uint64_t games);
bool bb_shelf_colors_kept_load(bool *saved, int *nboxes, int *nrows, unsigned *generation, uint64_t *games);

/* At most one back in flight. Passing NULL discards a pending result. */
bool bb_shelf_back_poll(const char *game, uint8_t **packed, int *width, int *height);

/* App-owned wood grain generator worker (bb_index_defer_low). */
void bb_shelf_grain_init(size_t size);
int bb_shelf_grain_state(void);
const uint8_t *bb_shelf_grain_buffer(void);
void bb_shelf_grain_done_upload(void);
void bb_shelf_grain_step_worker(void);
void bb_shelf_grain_release(void);

#endif
