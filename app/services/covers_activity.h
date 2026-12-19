#ifndef BB_COVERS_ACTIVITY_H
#define BB_COVERS_ACTIVITY_H
#include "covers_internal.h"

typedef struct {
 FILE *file;
 size_t len, limit;
 bool full;
 CURL *easy;
 cover_lane *lane;
 unsigned size;
} cover_file_t;
typedef struct {
	int pick, game, filled, logo, color;
	bool upgrade, refresh, cache_only, cached_logo, flush, more;
	u64 key;
	const game_t *item;
	cover_record record;
} lane_work;

/* Transfer metadata is borrowed from a live claim under covers_list_lock. */
void covers_lane_transfer(cover_lane *lane,cover_job job,const lane_work *work);
void covers_lane_clear_transfer(cover_lane *lane);
size_t write_transfer_chunk(void *p,size_t sz,size_t n,void *ud);
size_t write_transfer_progress(void *p,size_t sz,size_t n,void *ud);
u32 *covers_publish_downloaded_logo(u32 *px, const char *path, const char *tmp);
u32 *covers_load_cached_logo(const bb_system_t *system, char *path, size_t cap, int *w, int *h);
#endif
