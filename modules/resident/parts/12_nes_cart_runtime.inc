#if BB_NES_RESIDENT_CART
extern bb_probe_result mod_nes_cart_probe(const struct bb_nes_cart_io *,const bb_probe_input *,bb_entry *);
extern bool mod_nes_cart_read(const struct bb_nes_cart_io *,const char *,bb_content_id *,bb_content_id *,bb_entry *,void **,size_t *,
#if BB_NEW_GAME_FOLDERS
                              struct bb_nes_owner *,
#endif
                              bool (*)(void *),void *);
static const bb_nes_cart_api nes_cart_api={.probe=mod_nes_cart_probe,.read=mod_nes_cart_read};
#endif
