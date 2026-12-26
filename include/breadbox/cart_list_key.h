/* The collection identifies a shelf entry without reading the cartridge again. GPL-2.0-or-later. */
#ifndef BB_CART_LIST_KEY_H
#define BB_CART_LIST_KEY_H
#include "bb_system.h"
#include <stdio.h>

/* Distinct source paths may deliberately share cartridge progress. The list
 * still needs a distinct key for each box, including duplicate file names. */
static inline void bb_cart_list_key(bb_entry *entry, const char *source, const char *format)
{
 uint64_t hash=UINT64_C(14695981039346656037);
 for(const unsigned char *p=(const unsigned char *)source;*p;p++)
  hash=(hash ^ *p)*UINT64_C(1099511628211);
 snprintf(entry->key,sizeof(entry->key),format,(unsigned long long)hash);
}
#endif
