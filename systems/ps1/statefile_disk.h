/* Read the checksums and trailers of PlayStation states without a core. */
#ifndef PS1_STATEFILE_DISK_H
#define PS1_STATEFILE_DISK_H
#include <stdint.h>
#include <stdio.h>
#include "safefile.h"
#include "statefile.h"

bool ps1_state_raw_crc_stream(FILE *, uint32_t *crc, uint32_t *bytes);
bool ps1_state_raw_crc(const char *path, uint32_t *crc, uint32_t *bytes);
bool ps1_state_read_sealed(FILE *, size_t bytes, const safe_format_t *, bool verify_crc, state_trailer_t *);
#endif
