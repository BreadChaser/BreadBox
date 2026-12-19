#include "bb_system.h"
struct bb_nes_cart_io;
struct bb_nes_owner;
typedef struct {
 bb_probe_result (*probe)(const struct bb_nes_cart_io *,const bb_probe_input *,bb_entry *);
 bool (*read)(const struct bb_nes_cart_io *,const char *,bb_content_id *,bb_content_id *,bb_entry *,void **,size_t *,
#if BB_NEW_GAME_FOLDERS
              struct bb_nes_owner *,
#endif
              bool (*)(void *),void *);
} bb_nes_cart_api;
