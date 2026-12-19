/* The layout the process received, plus the menu's allocation allowance. */
#include <3ds.h>
#include "cold_code.h"
#include "app_log.h"
#include "bb_registry.h"
#include "bb_memprobe.h"
#include "bb_memory_mode.h"
#include "heap_split.h"

BB_MENU_OBJECT_TEXT_CONST;

extern u32 __ctru_heap_size, __ctru_linear_heap_size;

static uint32_t app_commit_limit;
static bb_mem_limits limits;

void bb_memory_setup_heaps(uint32_t remaining, uint32_t commit_limit)
{
	bb_heap_split_t split = bb_heap_split(remaining & ~0xFFFu, commit_limit);
	__ctru_heap_size = split.heap;
	__ctru_linear_heap_size = split.linear;
	app_commit_limit = commit_limit;
}

static unsigned kib(u32 bytes) { return (unsigned)(bytes / 1024); }

/* The largest launch need of any system that runs on this console model (the bb_budget of each). */
static void launch_need(unsigned model, uint32_t *heap_kib, uint32_t *linear_kib)
{
	unsigned mask = model == BB_NEW ? BB_MODEL_NEW : BB_MODEL_OLD;
	*heap_kib = *linear_kib = 0;
	for (unsigned i = 0; i < bb_system_count; i++) {
		const bb_system_t *s = bb_systems[i];
		if (!(s->models & mask)) continue;
		if (s->budget[model].heap_kib > *heap_kib) *heap_kib = s->budget[model].heap_kib;
		if (s->budget[model].linear_kib > *linear_kib) *linear_kib = s->budget[model].linear_kib;
	}
}

const bb_mem_limits *bb_memory_limits(void)
{
	return &limits;
}

uint32_t bb_memory_menu_spare_linear_kib(uint32_t allocatable_kib)
{
	const bb_mem_limits *l = bb_memory_limits();
	return bb_mem_spare_kib(allocatable_kib, l->launch_linear_kib, l->margin_linear_kib);
}

uint32_t bb_memory_menu_spare_heap_kib(void)
{
	const bb_mem_limits *l = bb_memory_limits();
	return bb_mem_spare_kib(kib(bb_mem_heap_largest()), bb_mem_menu_heap_need_kib(l), l->margin_heap_kib);
}

static const char mode_log[] =
	"memory mode: appmemtype %u, tier %d, process limit %uK, application region %uK (free %uK), system %uK, base %uK, heap pool %uK, linear pool %uK; "
	"launch need heap %uK linear %uK\n";

void bb_memory_mode_init(void)
{
	u32 type = osGetApplicationMemType(), heap_need, linear_need;
	launch_need(bb_platform_model(), &heap_need, &linear_need);
	limits = bb_mem_limits_make(type, app_commit_limit, __ctru_heap_size,
		__ctru_linear_heap_size, heap_need, linear_need);
	const bb_mem_limits *l = &limits;
	log_printf(mode_log,
		(unsigned)l->appmemtype, (int)l->tier, (unsigned)l->region_kib, kib(osGetMemRegionSize(MEMREGION_APPLICATION)),
		kib(osGetMemRegionFree(MEMREGION_APPLICATION)), kib(osGetMemRegionSize(MEMREGION_SYSTEM)),
		kib(osGetMemRegionSize(MEMREGION_BASE)), (unsigned)l->heap_pool_kib, (unsigned)l->linear_pool_kib,
		(unsigned)l->launch_heap_kib, (unsigned)l->launch_linear_kib);
}
