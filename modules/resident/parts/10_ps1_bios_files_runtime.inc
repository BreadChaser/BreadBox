extern bool mod_bb_bios_classify_ps1(const uint8_t *head, size_t head_len, const uint8_t *tail, size_t tail_len, uint32_t crc, bb_bios_entry *out);
extern unsigned mod_bb_ps1_bios_image_size(const char *name, uint32_t size);
extern int mod_bb_ps1_bios_preference(const char *name);

static const bb_ps1_bios_files_api ps1_bios_files_api = {
 .classify = mod_bb_bios_classify_ps1,
 .image_size = mod_bb_ps1_bios_image_size,
 .preference = mod_bb_ps1_bios_preference,
};
