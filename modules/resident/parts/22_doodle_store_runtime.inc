extern void mod_doodle_store_bind(const bb_doodle_store_io *io);
extern void mod_doodle_set_memory(void *(*alloc)(size_t), void (*release)(void *));
extern void *mod_doodle_alloc(size_t size);
extern void mod_doodle_release_block(void *p);
extern void mod_doodle_index_free(void);
extern bool mod_doodle_path(char *out, size_t size, const char *page);
extern bool mod_doodle_load(doodle_t *d, const char *page);
extern bool mod_doodle_save(doodle_t *d);
extern void mod_doodle_index_scan(void);
extern bool mod_doodle_index_maybe(const char *page);
extern int mod_doodle_index_count(void);
extern void mod_doodle_index_note(const char *page, bool present);
extern int mod_doodle_clear_all(void);

static const bb_doodle_store_api doodle_store_api = {
 .bind = mod_doodle_store_bind,
 .set_memory = mod_doodle_set_memory,
 .alloc = mod_doodle_alloc,
 .release_block = mod_doodle_release_block,
 .index_free = mod_doodle_index_free,
 .path = mod_doodle_path,
 .load = mod_doodle_load,
 .save = mod_doodle_save,
 .index_scan = mod_doodle_index_scan,
 .index_maybe = mod_doodle_index_maybe,
 .index_count = mod_doodle_index_count,
 .index_note = mod_doodle_index_note,
 .clear_all = mod_doodle_clear_all,
};
