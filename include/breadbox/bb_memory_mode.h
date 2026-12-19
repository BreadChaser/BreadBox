/* The memory layout the system started the app in (3DS): which APPMEMTYPE, how large the application,
 * system and base regions are, and what the menu may keep. Read at run time; nothing assumes 64 MB.
 * GPL-2.0-or-later. */
#ifndef BB_MEMORY_MODE_H
#define BB_MEMORY_MODE_H
#include <stdint.h>
#include "mem_limits.h"

/* Menu-only queries after initialization. Call from the menu when allocator users
 * are quiescent. Never call from gameplay, suspend or exit. The table is never NULL. */
const bb_mem_limits *bb_memory_limits(void);
/* Apply the launch floor and margin to available contiguous linear KiB.
 * Measure the block when allocator users are stopped and charge new
 * allocations against it. This query never allocates. */
uint32_t bb_memory_menu_spare_linear_kib(uint32_t allocatable_kib);
/* Allowance from the largest live malloc block, read under its lock. */
uint32_t bb_memory_menu_spare_heap_kib(void);

/* Read and log the limits once, after the app chooses its model paths. */
void bb_memory_mode_init(void);
/* Called once by crt0's heap initialization. No heap or services are available yet. */
void bb_memory_setup_heaps(uint32_t remaining, uint32_t commit_limit);
#endif
