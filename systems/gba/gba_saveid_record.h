/* GBA owner records shared by the app's launch state and folder transactions. */
#pragma once
#include "gba_cart.h"
#include "gba_saveid.h"

typedef struct { unsigned char digest[GBA_DIGEST_BYTES]; uint32_t crc; } owner_record;
typedef struct {
    char path[512];
    gba_cart_id cart;
    uint32_t crc;
} played_cart;

typedef enum { GBA_REV_NONE, GBA_REV_ADOPTED, GBA_REV_ERROR } gba_rev_status;

bool gba_played_record_valid(const void *data, size_t size);
bool gba_first_write_cut(const char *path);
bool gba_record_rom_owner(const char *path, const gba_cart_id *cart);
bool gba_finish_adoption_record(const char *path, const gba_cart_id *cart);
gba_rev_status gba_adopt_folder_revision(const char *path, const gba_cart_id *cart,
    char *folder_out, size_t cap);
