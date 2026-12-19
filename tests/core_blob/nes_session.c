/* Native test of the generated QuickNES entry table and the shared session allocator. */
#include <assert.h>
#include <stdint.h>
#include "bb_arena.h"
#include "core_blob.h"
#include "gb_mem.h"
#include "retro_host.h"

const bb_system_t bb_system_nes = {0};
const bb_core_blob_header *bb_nes_blob;
extern const bb_retro_core bb_retro_nes;

static bool held;
static unsigned calls;
static bool run_returned;

const bb_system_t *bb_session_system(void) { return held ? &bb_system_nes : NULL; }
bool bb_exec_held(void) { return held; }

static void core_frame(void)
{
 calls++;
 void *block = bb_gb_mem_malloc(1024);
 bb_gb_mem_free(block);
 run_returned = true;
}

int main(void)
{
 static _Alignas(16) unsigned char small[512], large[2048];
 enum { RETRO_RUN = 10 };
 bb_core_blob_header table = {0};
 table.entry[RETRO_RUN] = (uintptr_t)core_frame;   /* native test linked below 4 GiB */

 bb_retro_nes.run();
 assert(calls == 0);
 held = true;
 bb_nes_blob = &table;
 bb_gb_mem_open(small, sizeof(small));
 bb_retro_nes.run();
 assert(calls == 1 && !run_returned && bb_gb_mem_failed());
 bb_retro_nes.run();
 assert(calls == 1);
 bb_gb_mem_stats stats;
 bb_gb_mem_close(&stats);
 assert(stats.failed && stats.failed_request == 1024 && stats.blocks_left == 0);

 bb_gb_mem_open(large, sizeof(large));
 bb_retro_nes.run();
 assert(calls == 2 && run_returned && !bb_gb_mem_failed());
 bb_gb_mem_close(&stats);
 assert(!stats.failed && stats.blocks_left == 0);
}
