#include "bb_system.h"
#ifdef __3DS__
#include "cold_code.h"
#else
#define BB_MENU_CODE
#define BB_MENU_CONST
#define BB_MENU_TEXT_CONST
#endif
#include "covers.h"
#include "bb_memprobe.h"
#include "bb_arena.h"
#ifdef BB_REMOTE_RUN_FAILED_REPLY
#include "devtools.h"
#include <stdio.h>

static const char load_failed_default[] BB_MENU_CONST = "game failed to load";
static const char load_failed_format[] BB_MENU_CONST = "%s";

BB_MENU_CODE bool dev_reply_load_failure(const char *reason)
{
 size_t cap;
 char *reply=dev_load_failed_reply(&cap);
 if(!reply)return false;
 snprintf(reply,cap,load_failed_format,reason && reason[0] ? reason : load_failed_default);
 dev_game_ended(false);
 return true;
}
#endif

BB_MENU_TEXT_CONST static const char launch_room_label[] = "menu released, system starting";
BB_MENU_TEXT_CONST static const char no_shelf_label[] = "menu released, system starting (without kept shelf)";

BB_MENU_CODE bool bb_platform_budget(const bb_system_t *system)
{
 const bb_budget *budget=&system->budget[bb_platform_model()];
 size_t exec_bytes=bb_exec_capacity();
 bb_mem room;
 bb_mem_probe(launch_room_label,&room);
 if(bb_budget_fits(budget,room.heap_largest,room.linear_largest,exec_bytes))return true;
 /* A shelf consumes linear memory only. Keep it through other refusals. */
 if(!bb_budget_fits(budget,room.heap_largest,SIZE_MAX,exec_bytes) ||
    !covers_kept_shelf_release())return false;
 bb_mem_probe(no_shelf_label,&room);
 return bb_budget_fits(budget,room.heap_largest,room.linear_largest,exec_bytes);
}
