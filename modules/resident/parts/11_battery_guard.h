typedef struct {
 uint32_t (*crc)(uint32_t seed, const void *data, size_t n);
 void *(*state_file)(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info);
 void *(*image_adopt)(void *dst, const void *card_save, size_t n);
 void *(*image_copy)(void *dst, const void *src, size_t n);
 bool (*history_add)(const char *key, hist_kind_t kind, const char *ext, const void *data, size_t n);
 bool (*rewind_arm)(void);
} bb_battery_pin_api;
