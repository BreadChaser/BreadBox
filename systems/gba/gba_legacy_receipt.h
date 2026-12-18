#ifndef GBA_LEGACY_RECEIPT_H
#define GBA_LEGACY_RECEIPT_H
/* The on-card records of the 0.9.5 import (gba_legacy.c writes them; gba_folder_proof.c reads them to see whether the
 * old name families of a game are settled). One definition, so the two can never disagree. */
#include "gba_cart.h"
#include "gba_saveid.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <zlib.h>

typedef struct {
    char source[256];
    unsigned char folder, family, suffix, state;
    bool known, copied;
    bool unhashed;   /* in memory only: crc not read yet (the copy reads it); a receipt stores such a file as not known */
    uint64_t stamp;
    uint32_t bytes, crc;
} legacy_file;
/* The receipt layout on the SD card: unhashed sits in what was padding. */
_Static_assert(sizeof(legacy_file) == 280 && offsetof(legacy_file, stamp) == 264, "legacy receipt layout");
typedef struct {
    unsigned char digest[GBA_DIGEST_BYTES];
    char source[256];
    uint32_t crc;
} legacy_claim;

/* Each receipt names the exact originals copied from 0.9.4. The file list
 * is sorted by folder/name; the CRC covers the entire serialized receipt. */
#define LEGACY_MAX_FILES 4096u
typedef struct {
    char magic[8], preferred[GBA_ID_LEN];
    char names[GBA_LEGACY_NEW][256];
    uint32_t selected, count, generation, checksum;
    legacy_file files[];
} legacy_receipt;

static inline uint32_t receipt_checksum(const legacy_receipt *receipt, size_t bytes)
{
    uint32_t crc = crc32(0, (const void *)receipt, offsetof(legacy_receipt, checksum));
    return crc32(crc, (const void *)receipt->files, bytes - sizeof(*receipt));
}

static inline bool receipt_valid(const void *data, size_t bytes)
{
    const legacy_receipt *r = data;
    if (bytes < sizeof(*r) || memcmp(r->magic, "BBGBAIM4", 8) ||
        r->count > LEGACY_MAX_FILES || bytes != sizeof(*r) + r->count * sizeof(*r->files) ||
        r->selected >= (1u << GBA_LEGACY_NEW) ||
        !memchr(r->preferred, 0, sizeof(r->preferred)) ||
        r->checksum != receipt_checksum(r, bytes)) return false;
    for (unsigned i = 0; i < GBA_LEGACY_NEW; i++)
        if (!memchr(r->names[i], 0, sizeof(r->names[i]))) return false;
    /* the serialized fields, read as raw bytes: a flag is 0 or 1 (a checksummed record can still hold any byte) */
    for (uint32_t i = 0; i < r->count; i++) {
        const legacy_file *f = &r->files[i];
        const unsigned char *flags[] = {(const unsigned char *)&f->known, (const unsigned char *)&f->copied,
            (const unsigned char *)&f->unhashed};
        for (unsigned k = 0; k < sizeof flags / sizeof *flags; k++)
            if (*flags[k] > 1) return false;
        if (!memchr(f->source, 0, sizeof f->source)) return false;
    }
    return true;
}

#endif
