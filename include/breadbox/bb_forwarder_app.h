#pragma once
#include "bb_forwarder_tx.h"

struct bb_system;

typedef enum { BB_FW_BOOT_NORMAL, BB_FW_BOOT_READY, BB_FW_BOOT_BAD } bb_forwarder_boot;

typedef struct {
	const struct bb_system *system;
	uint8_t arg[BB_FORWARDER_ARG_SIZE];
} bb_forwarder_launch;

unsigned bb_forwarder_package_old_mib(void); // zero if missing or invalid
bb_forwarder_boot bb_forwarder_receive(bb_forwarder_launch *launch);
// The shortcut start's wait (NULL ends it): the launch-wait card with the
// game's name, at most every 100 ms; B or the card's Cancel (after a release)
// cancels, and the answer then stays true.
void bb_forwarder_wait_begin(const bb_forwarder_launch *launch);
bool bb_forwarder_waiting(void);
bool bb_forwarder_wait_canceled(void); // draws; true on B, Cancel or close
// UNLISTED: the library could not be listed in time. UNWRITTEN: the game was
// found but its launch file (a multi-disc playlist) could not be written.
typedef enum {
	BB_FW_RESOLVE_OK, BB_FW_RESOLVE_MISSING, BB_FW_RESOLVE_CANCELED,
	BB_FW_RESOLVE_UNLISTED, BB_FW_RESOLVE_UNWRITTEN,
} bb_forwarder_resolution;
bb_forwarder_resolution bb_forwarder_resolve(const bb_forwarder_launch *launch, char *path, size_t cap);

typedef enum { BB_FW_STATUS_NONE, BB_FW_STATUS_INSTALLED, BB_FW_STATUS_UNAVAILABLE } bb_forwarder_status;

// UI seam. Call from the menu thread with a current shelf row. Without a cover,
// use the supplied fallback or generate the neutral icon if it is NULL.
bb_forwarder_result bb_forwarder_add(const struct bb_system *, int row,
	const char *short_title, const char *long_title, const char *publisher,
	const uint16_t fallback[BB_FORWARDER_ICON_PIXELS], const bb_forwarder_banner *banner);
bb_forwarder_status bb_forwarder_status_query(const struct bb_system *, int row, bool *cancel);

// Platform adapters shared by the launch receiver and the Add action.
bool bb_forwarder_refresh_sd(bb_forwarder_inventory *, const bool *cancel);
bool bb_forwarder_installed_owner(uint64_t sender, const uint8_t identity[32]);
bb_forwarder_result bb_forwarder_install_sd(uint8_t *, size_t, const bb_forwarder_spec *);
