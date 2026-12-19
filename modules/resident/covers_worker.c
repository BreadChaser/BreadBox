/* The device links the cover worker into the always-mapped resident module.
 * Host cover tests compile the same worker directly with SDK fakes. */
#ifdef __arm__
#include "../../app/services/covers_fetch.c"
#include "covers_storage_migrate.c"
#ifndef BB_NES_STUDIO
uint32_t *mod_cover_recipe_download(cover_lane *lane, const cover_record *item, int *w, int *h)
{
 (void)lane;
 (void)item;
 (void)w;
 (void)h;
 return NULL;
}
#endif
#endif
