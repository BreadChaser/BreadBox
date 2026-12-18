#include "bb_bios.h"

typedef struct {
 bool (*classify)(const uint8_t *head, size_t head_len, const uint8_t *tail, size_t tail_len, uint32_t crc, bb_bios_entry *out);
 unsigned (*image_size)(const char *name, uint32_t size);
 int (*preference)(const char *name);
} bb_ps1_bios_files_api;
