/* Downloaded cheat lists and per-game settings (docs/data-pack.md). */
#ifndef BB_DATAPACK_H
#define BB_DATAPACK_H
#include "app_policy.h"
#include <stdbool.h>
#include <stddef.h>

/* Recover a cut-off install and load the game settings before config. */
void datapack_init(void);
/* The idle cover lane checks once a day and writes the result of a checked download. */
bool datapack_due(void);
typedef enum {
 DP_CHECK_WAITING, DP_CHECK_ACTIVE, DP_CHECK_DONE, DP_CHECK_FAILED, DP_CHECK_OFFLINE
} dp_check_state;
/* Status for the notebook. No card access and no waiting for the cover lane. */
dp_check_state datapack_check_status(void);
enum { DP_FETCH_OK, DP_FETCH_NET, DP_FETCH_ABORT, DP_FETCH_FAIL, DP_FETCH_LIMIT };
typedef int (*dp_fetch_fn)(const char *url, const char *path, size_t limit, long *http);

struct bb_datapack_io;
/* Always mapped: startup recovery and asynchronous cover jobs share this service. */
typedef struct {
	void (*init)(const struct bb_datapack_io *io, bool fixture);
	bool (*due)(void);
	void (*work)(dp_fetch_fn fetch, bool (*stop)(void));
	void (*poll)(void);
	void (*pause_validation)(void);
	dp_check_state (*check_status)(void);
} bb_datapack_api;
void datapack_work(dp_fetch_fn fetch, bool (*stop)(void));
/* Main thread, idle library. Checks a slice of staged data and installs it when complete. */
void datapack_poll(void);
/* Main thread: release pending validation resources when leaving the Library. */
void datapack_pause_validation(void);

#ifdef BB_DATAPACK_FIXTURE
bool datapack_fixture_enabled(void);
int datapack_fixture_fetch(const char *url, const char *path, size_t limit, long *http, bool (*stop)(void));
#endif
#ifdef DATAPACK_TEST
extern long long dp_test_now, dp_test_ms;
extern unsigned long long dp_test_free_bytes;
extern int dp_test_crash_after;
#endif
#endif
