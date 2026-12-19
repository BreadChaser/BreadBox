typedef struct {
 void (*bind)(const bb_boxart_io *);
 bool (*serial_norm)(const char *in, char out[10]);
 bool (*serial_from_cnf)(const char *cnf, char out[10]);
 bool (*disc_serial)(const char *path, char out[10]);
 void (*title_key)(const char *name, char *out, size_t len);
 void (*sanitize)(const char *name, char *out, size_t len);
 bool (*name_known)(const char *names_path, const char *key);
 int (*candidates)(const char *names_path, const char *idx_path, const char *key, const char *serial,
                      char out[][BOXART_NAME], int max);
 void (*misses_load)(const char *path, const char *stamp);
 bool (*miss_known)(const char *key, uint64_t now_ms);
 void (*miss_add)(const char *key, uint64_t now_ms);
 void (*miss_remove)(const char *key);
 void (*misses_clear)(void);
 bool (*misses_save)(const char *path, const char *stamp);
 void (*misses_free)(void);
 bool (*lists_boot)(void);
 bool (*stat_get)(const char *name, uint32_t *a, uint32_t *b);
 void (*stat_set)(const char *name, uint32_t a, uint32_t b);
 bool (*user_get)(const char *key, long *size, long *mtime);
 void (*user_set)(const char *key, long size, long mtime);
 void (*user_clear)(const char *key);
} bb_boxart_api;
