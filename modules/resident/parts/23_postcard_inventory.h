#include "bb_postcard_inventory.h"
typedef struct {
 const bb_postcard_inventory *(*update)(bb_postcard_inventory **,const bb_postcard_inventory_io *,
  const bb_system_t *,const char *,unsigned,const void *);
 const bb_postcard_inventory *(*result)(const bb_postcard_inventory *,const bb_system_t *,const char *,unsigned);
 bool (*leave)(bb_postcard_inventory **);
} bb_postcard_inventory_api;
