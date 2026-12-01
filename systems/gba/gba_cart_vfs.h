#ifndef BREADBOX_GBA_CART_VFS_H
#define BREADBOX_GBA_CART_VFS_H
#include "gba_cart.h"

struct retro_vfs_interface_info;
void gba_cart_vfs_interface(struct retro_vfs_interface_info *);
bool gba_cart_vfs_prepare_warm(const char *path, uint32_t verified_bytes);
bool gba_cart_vfs_prepare(const char *path, unsigned char **buffers, unsigned count, unsigned block,
                          gba_cart_id *cart, void (*resident_done)(void),
                          bool (*progress)(unsigned, unsigned));
void gba_cart_vfs_finish(void);

#ifdef __3DS__
void gba_cart_launch_begin(const char *source, const char *path, const gba_cart_id *expected,
                           bool cache_hit, bool (*progress)(unsigned, unsigned));
const char *gba_cart_launch_source(void);
void gba_cart_launch_end(void);
bool gba_cart_launch_pending(const char *path);
bool gba_cart_launch_identify(const char *path, gba_cart_id *);
#endif
#endif
