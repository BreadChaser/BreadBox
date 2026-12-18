/* A kept reason line never costs HOME, sleep or the exit an SD write of its own: the APT restore only reopens
 * the file (no write on the callback thread), the line waits in memory and goes out at the next normal write,
 * here the normal (bounded) exit's close. Closed from HOME with no writer, nothing is opened again: the line is
 * lost (accepted). Runs the real log.c: its APT hook, log_resume and log_close_timeout. */
#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "3ds.h"

#include "log_host.inc"

static bool file_has(const char *text)
{
 char line[512];
 bool found = false;
 fflush(log_fp);
 rewind(log_fp);
 while (fgets(line, sizeof(line), log_fp))
  found |= strstr(line, text) != NULL;
 fseek(log_fp, 0, SEEK_END);
 return found;
}

/* Back from HOME without a writer thread: the line waits, then the normal exit writes it. */
static void back_from_home_then_exit(void)
{
 log_init();
 assert(opens == 1 && log_fp && !writer);
 host_apt_hook(APTHOOK_ONSUSPEND, NULL);
 assert(!log_fp && closes == 1);
 log_kept("forwarder: add gba failed: result 5 at step 14\n");
 unsigned w = writes, f = flushes;
 host_apt_hook(APTHOOK_ONRESTORE, NULL);
 assert(log_fp && opens == 2);
 assert(writes == w && flushes == f && !file_has("result 5 at step 14"));   /* nothing written on the callback */
 expect_on_close = "result 5 at step 14";
 assert(log_close_timeout(1000));
 assert(closes == 2 && seen_on_close);
}

/* Closed from HOME with no writer: the exit opens nothing and writes nothing; the line is lost. */
static void closed_from_home(void)
{
 log_init();
 host_apt_hook(APTHOOK_ONSUSPEND, NULL);
 log_kept("forwarder: add ps1 failed: result 8 at step 16\n");
 unsigned o = opens, w = writes, f = flushes;
 closing = true;
 log_resume();
 assert(log_close_timeout(1000));
 assert(opens == o && writes == w && flushes == f && !log_fp);
}

int main(void)
{
 void (*cases[])(void) = {back_from_home_then_exit, closed_from_home};
 for (unsigned i = 0; i < 2; ++i) {   /* each in a fresh process: the log's state is process-wide */
  pid_t pid = fork();
  assert(pid >= 0);
  if (!pid) {
   cases[i]();
   _exit(0);
  }
  int status = 0;
  assert(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
 }
 puts("Kept lines: no SD write on the APT callbacks; written at the normal exit; a HOME Close with no writer opens nothing.");
 return 0;
}
