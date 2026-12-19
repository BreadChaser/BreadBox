extern void mod_boxart_bind(const bb_boxart_io *);
extern bool mod_boxart_serial_norm(const char *in, char out[10]);
extern bool mod_boxart_serial_from_cnf(const char *cnf, char out[10]);
extern bool mod_boxart_disc_serial(const char *path, char out[10]);
extern void mod_boxart_title_key(const char *name, char *out, size_t len);
extern void mod_boxart_sanitize(const char *name, char *out, size_t len);
extern bool mod_boxart_name_known(const char *names_path, const char *key);
extern int mod_boxart_candidates(const char *names_path, const char *idx_path, const char *key, const char *serial,
                      char out[][BOXART_NAME], int max);
extern void mod_boxart_misses_load(const char *path, const char *stamp);
extern bool mod_boxart_miss_known(const char *key, uint64_t now_ms);
extern void mod_boxart_miss_add(const char *key, uint64_t now_ms);
extern void mod_boxart_miss_remove(const char *key);
extern void mod_boxart_misses_clear(void);
extern bool mod_boxart_misses_save(const char *path, const char *stamp);
extern void mod_boxart_misses_free(void);
extern bool mod_boxart_lists_boot(void);
extern bool mod_boxart_stat_get(const char *name, uint32_t *a, uint32_t *b);
extern void mod_boxart_stat_set(const char *name, uint32_t a, uint32_t b);
extern bool mod_boxart_user_get(const char *key, long *size, long *mtime);
extern void mod_boxart_user_set(const char *key, long size, long mtime);
extern void mod_boxart_user_clear(const char *key);
static const bb_boxart_api boxart_api = {
 .bind = mod_boxart_bind,
 .serial_norm = mod_boxart_serial_norm,
 .serial_from_cnf = mod_boxart_serial_from_cnf,
 .disc_serial = mod_boxart_disc_serial,
 .title_key = mod_boxart_title_key,
 .sanitize = mod_boxart_sanitize,
 .name_known = mod_boxart_name_known,
 .candidates = mod_boxart_candidates,
 .misses_load = mod_boxart_misses_load,
 .miss_known = mod_boxart_miss_known,
 .miss_add = mod_boxart_miss_add,
 .miss_remove = mod_boxart_miss_remove,
 .misses_clear = mod_boxart_misses_clear,
 .misses_save = mod_boxart_misses_save,
 .misses_free = mod_boxart_misses_free,
 .lists_boot = mod_boxart_lists_boot,
 .stat_get = mod_boxart_stat_get,
 .stat_set = mod_boxart_stat_set,
 .user_get = mod_boxart_user_get,
 .user_set = mod_boxart_user_set,
 .user_clear = mod_boxart_user_clear,
};
