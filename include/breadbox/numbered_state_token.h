#ifndef BB_NUMBERED_STATE_TOKEN_H
#define BB_NUMBERED_STATE_TOKEN_H

#include <stdint.h>

// Exact identity of the PS1 state copy shown on a slot, carried from preview and
// confirmation into Load, Replace and Delete.
enum {
	STATES_TOKEN_NONE = 0,   // unreadable or unverifiable
	STATES_TOKEN_EMPTY = 1,  // verified absent (SAFE_NAME_ABSENT)
	STATES_TOKEN_SEALED = 2, // sealed PSX3Dsv1 trailer (source, present, id, crc, data_len, saved)
	STATES_TOKEN_RAW = 3,    // legacy/unsealed or raw readable file (source, present, size, content crc)
};
typedef struct bb_numbered_state_token {
	uint8_t kind, source, present;
	uint32_t id, crc, data_len, saved;
} states_token_t;

#endif
