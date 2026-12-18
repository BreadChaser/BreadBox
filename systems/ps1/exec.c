/* BreadBox's private archive binds the legacy inline mprotect request here.
 * The unchanged PSX3D archive still binds the original SDK SVC. No core bytes
 * or data move: only this cold undefined symbol is rebound by objcopy. */
#include "app_policy.h"
#include <3ds.h>
#include <stddef.h>
#include "cold_code.h"
#include "app_log.h"
#include "bb_arena.h"
#include "devtools.h"
extern int __ctr_svchax;
extern unsigned char ndrc_bss[];
Result bb_ps1_exec_request(Handle process,uintptr_t begin,uintptr_t alias,size_t bytes,u32 op,u32 perm)
{
 (void)process;
 bool ok=alias==0 && op==MEMOP_PROT && perm==7 && bb_exec_ready(begin,bytes);
 log_printf("arena: adapter exec request begin=%08lx bytes=%lu op=%lu perm=%lu ready=%d\n",
  (unsigned long)begin,(unsigned long)bytes,(unsigned long)op,(unsigned long)perm,ok);
 log_hold(false);
 return ok?0:(Result)0xd900060c;
}

/* Before the core starts: sys_ps1 run() asks this in place of bb_exec_held(), so the call costs no code in run(). With svc access
 * the dynarec needs the whole claimed executable span ready (the core's own protect request above would be refused and it would
 * then run its self-test on non-executable memory): from the first page at or after ndrc_bss to the end of the pool, which is
 * exactly what bb_exec_claim() made ready. Menu-tail code, run at launch only. Without svc access the core runs its interpreter
 * and only the ownership is checked. On a normal launch bb_exec_claim() already fails inside bb_session_begin(), so this is
 * defence in depth. A refusal tells a remote load why, like the save-owner refusal. The card text is run()'s own refusal
 * string in sys_ps1.c, kept the same 38 bytes as before so no old read-only data moves; the two must stay equal (host test). */
static const char exec_refusal_text[] BB_MENU_CONST = "Could not start\nMemory isn't ready yet";
static const char exec_refusal_log[] BB_MENU_CONST = "arena: launch refused, executable range not ready\n";
BB_MENU_CODE bool bb_ps1_exec_held(void)
{
 uintptr_t begin=((uintptr_t)ndrc_bss+4095)&~(uintptr_t)4095,end=((uintptr_t)ndrc_bss+bb_exec_capacity())&~(uintptr_t)4095;
 if(bb_exec_held() && (!__ctr_svchax || (end>begin && bb_exec_ready(begin,end-begin))))return true;
 log_printf("%s",exec_refusal_log);
 dev_game_refused(exec_refusal_text);dev_game_ended(false);   /* a remote load answers with why */
 return false;
}
