/* The collection identifies a shelf entry without reading the cartridge again. GPL-2.0-or-later. */
#ifndef BB_NES_LIST_KEY_H
#define BB_NES_LIST_KEY_H
#include "bb_system.h"
#include <stdio.h>

/* Distinct source paths may deliberately share cartridge progress. The list
 * still needs a distinct key for each box, including duplicate file names. */
static inline void bb_nes_list_key(bb_entry *entry, const char *source)
{
 uint64_t hash=UINT64_C(14695981039346656037);
 for(const unsigned char *p=(const unsigned char *)source;*p;p++)
  hash=(hash ^ *p)*UINT64_C(1099511628211);
 snprintf(entry->key,sizeof(entry->key),"NES-LIST-%016llX",(unsigned long long)hash);
}
#endif
