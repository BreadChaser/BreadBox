/* Shared formats and directory walking for the save reader and owner lookup. */
#ifndef BB_PROGRESS_FILES_H
#define BB_PROGRESS_FILES_H
#include "bb_paths.h"

#if BB_PROGRESS_PATHS
#define BBP_POSTCARD_PREFIX "Postcard "
#define BBP_BATTERY_SEAL_NAME ".battery.seal"
#define BBP_BATTERY_SEAL_MAGIC "BBSEAL01"
typedef struct {
	char magic[8];
	uint64_t prev_size, prev_fnv;
	uint32_t prev_crc, pad0;
	uint64_t next_size, next_fnv;
	uint32_t next_crc, crc;
} bbp_battery_seal;
extern const char bbp_special_state_names[][9];
bool bbp_generated_key(const char *key);
int bbp_progress_slot_dir(char *out, size_t cap, const char *game, unsigned slot);
int bbp_progress_owner_path(char *out, size_t cap, const char *game, const char *suffix);

typedef enum { BBP_SCAN_COMPLETE, BBP_SCAN_STOPPED, BBP_SCAN_UNREADABLE } bbp_scan_result;
typedef enum { BBP_SCAN_DIRECTORY, BBP_SCAN_FILE, BBP_SCAN_UNKNOWN } bbp_scan_type;
typedef bbp_scan_result (*bbp_scan_visit)(const char *name, bbp_scan_type type, uint64_t size, void *context);
/* A complete inventory can prove absence. A stopped one can only prove an
 * observed match. The host SDK has no native sizes, so its size is zero. */
bbp_scan_result bbp_scan_directory(const char *path, bbp_scan_visit visit, void *context,
	unsigned batch, bool *opened);
#endif
#endif
