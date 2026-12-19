extern uint32_t mod_battery_pin_crc(uint32_t seed, const void *data, size_t n);
extern void *mod_battery_pin_state_file(const char *path, const safe_format_t *fmt, unsigned skip, safe_info_t *info);
extern void *mod_battery_pin_image_adopt(void *dst, const void *card_save, size_t n);
extern void *mod_battery_pin_image_copy(void *dst, const void *src, size_t n);
extern bool mod_battery_pin_history_add(const char *key, hist_kind_t kind, const char *ext, const void *data, size_t n);
extern bool mod_battery_pin_rewind_arm(void);

static const bb_battery_pin_api battery_guard_api = {
 .crc = mod_battery_pin_crc,
 .state_file = mod_battery_pin_state_file,
 .image_adopt = mod_battery_pin_image_adopt,
 .image_copy = mod_battery_pin_image_copy,
 .history_add = mod_battery_pin_history_add,
 .rewind_arm = mod_battery_pin_rewind_arm,
};
