#include "../../../include/breadbox/covers.h"
void video_gpu_idle(void);
#include "../../../app/ui/covers.c"
static bool test_storage_migration_pending;
static bb_storage_result test_storage_migration_result = BB_STORAGE_DONE;
static unsigned test_storage_stop_checks;
bool bbp_storage_migration_pending(void) { return test_storage_migration_pending; }
bb_storage_result bbp_storage_finish_background(bool (*should_stop)(void))
{
	if (should_stop) {
		test_storage_stop_checks++;
		if (should_stop()) return BB_STORAGE_PAUSED;
	}
	if (test_storage_migration_result == BB_STORAGE_DONE)
		test_storage_migration_pending = false;
	return test_storage_migration_result;
}
#include "../../../app/ui/covers_wait.c"
#include "../../../app/ui/covers_match.c"
#include "../../../app/services/covers_record.c"
#include "../../../app/services/covers_fetch.c"
#include "../../../modules/resident/covers_storage_migrate.c"
#include "../../../app/services/covers_activity.c"
#include "../../../app/services/covers_fill.c"
#ifndef COVERS_REAL_INDEX
#define bb_index_count(system) (0)
#define bb_index_busy() (false)
#endif
#include "../../../app/services/covers_collection.c"
#ifndef COVERS_REAL_INDEX
#undef bb_index_count
#undef bb_index_busy
#endif
#include "../../../app/ui/cover_wait.c"
#include "../../../app/services/covers_disk.c"
#include "../../../app/services/covers_jobs.c"
#include "../../../app/ui/covers_generated_front.c"
#include "../../../app/ui/box_fallback.c"
#include "../../../modules/resident/box_fallback_strap.c"
#include "../../../app/ui/shelf_frame.c"
/* libpng's and zlib's allocations during a logo decode: those of this size and up refused (0: none), as on a
   console short of heap */
static size_t logo_refuse_from;
static void *test_logo_malloc(size_t n) { return logo_refuse_from && n >= logo_refuse_from ? NULL : malloc(n); }
#define LOGO_MALLOC test_logo_malloc
#include "../../../app/services/spine_logo.c"
/* the GPU drain before a spine logo trim (platform/3ds/video.c), counted; weak: a check linking the real one wins */
static int test_gpu_idles;
__attribute__((weak)) void video_gpu_idle(void) { test_gpu_idles++; }
#include "../../../app/ui/covers_spine.c"
/* The shelf's side of the kept shelf: a check may set what the open row's boxes know. */
static int (*test_keep_colors)(spine_kept_color *out, int cap, const struct bb_system **sys);
bool shelf_scene_launch_settled = true;
int shelf_scene_keep_colors(spine_kept_color *out, int cap, const struct bb_system **sys)
{
	*sys = NULL;
	return test_keep_colors ? test_keep_colors(out, cap, sys) : 0;
}
/* The kept shelf's memory: the heap as on every host check, or (test_pool_on) a small model of the console's linear
 * allocator: one address-ordered pool, the first free run that fits, taken from its start. */
enum { TEST_POOL_BYTES = 1 << 20, TEST_POOL_BLOCKS = 16 };
static _Alignas(16) unsigned char test_pool[TEST_POOL_BYTES];
static struct { size_t at, size; } test_pool_block[TEST_POOL_BLOCKS];
static int test_pool_blocks;
static bool test_pool_on;
static void *test_pool_alloc(size_t n)
{
	n = (n + 127) & ~(size_t)127;
	size_t at = 0;
	int i = 0;
	for (; i < test_pool_blocks && test_pool_block[i].at - at < n; i++) at = test_pool_block[i].at + test_pool_block[i].size;
	if (TEST_POOL_BYTES - at < n || test_pool_blocks == TEST_POOL_BLOCKS) return NULL;
	memmove(&test_pool_block[i + 1], &test_pool_block[i], (size_t)(test_pool_blocks - i) * sizeof(*test_pool_block));
	test_pool_block[i].at = at;
	test_pool_block[i].size = n;
	test_pool_blocks++;
	return test_pool + at;
}
static void test_pool_free(void *p)
{
	for (int i = 0; i < test_pool_blocks; i++)
		if (test_pool + test_pool_block[i].at == (unsigned char *)p) {
			memmove(&test_pool_block[i], &test_pool_block[i + 1], (size_t)(--test_pool_blocks - i) * sizeof(*test_pool_block));
			return;
		}
	abort();   // not a live block of the pool
}
static size_t test_pool_largest(void)
{
	size_t at = 0, best = 0;
	for (int i = 0; i < test_pool_blocks; i++) {
		if (test_pool_block[i].at - at > best) best = test_pool_block[i].at - at;
		at = test_pool_block[i].at + test_pool_block[i].size;
	}
	return TEST_POOL_BYTES - at > best ? TEST_POOL_BYTES - at : best;
}
static bool test_pool_owns(const void *p) { return (const unsigned char *)p >= test_pool && (const unsigned char *)p < test_pool + TEST_POOL_BYTES; }
#define KEPT_ALLOC(n) (test_pool_on ? test_pool_alloc(n) : malloc(n))
#define KEPT_FREE(p) (test_pool_owns(p) ? test_pool_free(p) : free(p))
#include "../../../app/ui/spine_kept.c"
