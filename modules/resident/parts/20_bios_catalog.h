typedef struct {
 void (*bind)(const bb_bios_io *);
 void (*refresh)(const int *stop);
 void (*settings_begin)(void);
 void (*forget)(void);
 void (*recheck_file)(uint32_t crc);
 const char *(*label)(bb_bios_system system, int value);
 const bb_bios_entry *(*next)(bb_bios_system system, unsigned *cursor, bool *incomplete);
 bool (*from_text)(const char *text, int *value);
 const char *(*to_text)(int value, char out[9]);
 const bb_bios_entry *(*resolve_other)(bb_bios_system system, int value, unsigned region,
                                       const bb_bios_entry *exclude);
 const bb_bios_entry *(*resolve)(bb_bios_system system, int value, unsigned region);
 void (*validate_gba)(const char *name);
 bool (*prepare_launch)(bb_bios_system system, int value);
} bb_bios_catalog_api;
