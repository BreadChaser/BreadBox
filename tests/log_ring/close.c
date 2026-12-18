/* Run the real log and its registered APT hook with one explicitly scheduled wake. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "3ds.h"

#include "log_host.inc"

int main(void)
{
 log_init();
 assert(opens == 1 && log_fp && host_apt_hook);
 log_printf("before close\n");
 assert(writes == 2 && flushes == 1);

 /* ONEXIT must leave the log to its writer even if the lock is unavailable. */
 allow_locks = false;
 host_apt_hook(APTHOOK_ONEXIT, NULL);
 assert(!locks && !closes && flushes == 1);

 log_begin_exit();
 log_printf("dropped without a worker\n");
 log_soon();
 assert(writes == 2 && flushes == 1);

 allow_locks = true;
 host_apt_hook(APTHOOK_ONSUSPEND, NULL);
 assert(closes == 1 && log_ring_closed() && !log_fp);
 unsigned old_locks = locks, old_flushes = flushes;
 log_writer_start(0);
 log_writer_start(0);
 assert(space_queries == 1);
 allow_locks = false;
 closing = true;
 log_resume();
 /* The periodic PS1 report wakes the writer without touching its file
  * lock. The queued lines survive until the worker can run. */
 ring_wake = false;
 unsigned old_writes = writes;
 log_hold(true);
 log_printf("worker reopened the log\n");
 log_printf("second report line\n");
 assert(!ring_wake);
 log_hold(false);
 assert(ring_wake && writes == old_writes);
 assert(opens == 1 && flushes == old_flushes && locks == old_locks);

 allow_locks = scheduling_worker = true;
 worker_entry(NULL);
 scheduling_worker = false;
 assert(opens == 2 && log_fp && !log_ring_closed() && flushes > old_flushes);
 rewind(log_fp);
 char line[96];
 assert(fgets(line, sizeof(line), log_fp) && strstr(line, "SD: 5120 MiB free of 32768 MiB"));
 assert(fgets(line, sizeof(line), log_fp) && strstr(line, "worker reopened the log"));

 assert(fgets(line, sizeof(line), log_fp) && strstr(line, "second report line"));
 fseek(log_fp, 0, SEEK_END);
 old_flushes = flushes;
 log_hold(false);   /* explicit startup flush outside a held report */
 assert(flushes == old_flushes + 1);

 /* A flood fills the ring while the writer waits on the card. The reason line of a failed install still
  * reaches the file: once with the file open, once while it is shut (HOME) and then reopened. The flood lines
  * are as long as the reason line, so a full ring has no room left for it as an ordinary line. */
 const char *reason[2] = {"forwarder: add gba failed: result 5 at step 14\n", "forwarder: add ps1 failed: result 8 at step 16\n"};
 for (int round = 0; round < 2; ++round) {
  if (round)
   host_apt_hook(APTHOOK_ONSUSPEND, NULL);   /* the file is shut: lines wait in the ring */
  char flood[96];
  unsigned len = (unsigned)strlen(reason[round]);
  memset(flood, 'x', len - 1);
  flood[len - 1] = '\n';
  flood[len] = 0;
  for (unsigned i = 0; i < LOG_RING_BYTES / 4; ++i)
   log_printf("%s", flood);
  log_kept("%s", reason[round]);
  if (round)
   host_apt_hook(APTHOOK_ONRESTORE, NULL);   /* reopened: the kept line comes first */
  log_now();
  rewind(log_fp);
  bool kept = false;
  char big[512];
  while (fgets(big, sizeof(big), log_fp))
   kept |= strstr(big, reason[round] + 18) != NULL;
  assert(kept);
 }
 log_close();
 assert(closes == 3 && !worker_entry);   /* the two above and the shut-and-reopened kept-line case */
 puts("Log Close skips the APT lock and caller SD writes. The worker reopens and flushes pending lines.");
 return 0;
}
