typedef struct {
 void (*bind)(const bb_doodle_store_io *io);
 void (*set_memory)(void *(*alloc)(size_t), void (*release)(void *));
 void *(*alloc)(size_t size);
 void (*release_block)(void *p);
 void (*index_free)(void);
 bool (*path)(char *out, size_t size, const char *page);
 bool (*load)(doodle_t *d, const char *page);
 bool (*save)(doodle_t *d);
 void (*index_scan)(void);
 bool (*index_maybe)(const char *page);
 int (*index_count)(void);
 void (*index_note)(const char *page, bool present);
 int (*clear_all)(void);
} bb_doodle_store_api;
