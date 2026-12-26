extern void mod_bb_bios_bind(const bb_bios_io *);
extern void mod_bb_bios_refresh(const int *stop);
extern void mod_bb_bios_settings_begin(void);
extern void mod_bb_bios_forget(void);
extern void mod_bb_bios_recheck_file(uint32_t crc);
extern const char *mod_bb_bios_label(bb_bios_system system, int value);
extern const bb_bios_entry *mod_bb_bios_next(bb_bios_system system, unsigned *cursor, bool *incomplete);
extern bool mod_bb_bios_from_text(const char *text, int *value);
extern const char *mod_bb_bios_to_text(int value, char out[9]);
extern const bb_bios_entry *mod_bb_bios_resolve_other(bb_bios_system system, int value, unsigned region,
                                                      const bb_bios_entry *exclude);
extern const bb_bios_entry *mod_bb_bios_resolve(bb_bios_system system, int value, unsigned region);
extern void mod_bb_bios_validate_gba(const char *name);
extern bool mod_bb_bios_prepare_launch(bb_bios_system system, int value);

static const bb_bios_catalog_api bios_catalog_api = {
 .bind = mod_bb_bios_bind,
 .refresh = mod_bb_bios_refresh,
 .settings_begin = mod_bb_bios_settings_begin,
 .forget = mod_bb_bios_forget,
 .recheck_file = mod_bb_bios_recheck_file,
 .label = mod_bb_bios_label,
 .next = mod_bb_bios_next,
 .from_text = mod_bb_bios_from_text,
 .to_text = mod_bb_bios_to_text,
 .resolve_other = mod_bb_bios_resolve_other,
 .resolve = mod_bb_bios_resolve,
 .validate_gba = mod_bb_bios_validate_gba,
 .prepare_launch = mod_bb_bios_prepare_launch,
};
