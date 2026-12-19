extern const bb_postcard_inventory *mod_postcard_inventory_update(bb_postcard_inventory **,const bb_postcard_inventory_io *,
 const bb_system_t *,const char *,unsigned,const void *);
extern const bb_postcard_inventory *mod_postcard_inventory_result(const bb_postcard_inventory *,const bb_system_t *,const char *,unsigned);
extern bool mod_postcard_inventory_leave(bb_postcard_inventory **);
static const bb_postcard_inventory_api postcard_inventory_api = {
 .update = mod_postcard_inventory_update,
 .result = mod_postcard_inventory_result,
 .leave = mod_postcard_inventory_leave,
};
