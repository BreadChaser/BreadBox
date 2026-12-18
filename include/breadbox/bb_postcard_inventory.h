#ifndef BB_POSTCARD_INVENTORY_H
#define BB_POSTCARD_INVENTORY_H

#include "bb_gen.h"
#include "bb_paths.h"
#include "bb_postcard_launch.h"
#include "bb_slot_store.h"
#include "r15_screens.h"
#include "safefile.h"

#define BB_POSTCARD_BUSY_RETRIES 3

typedef struct {
 void *(*allocate)(size_t,size_t);
 void (*release)(void *);
 bool (*defer)(void (*)(void *),void *);
 void (*read_cancel)(bool (*)(void *),void *);
 int (*resolve)(const void *,bb_catalog_item *);
 int (*format)(char *,size_t,const char *,...);
 safe_name_t (*candidates)(const char *,unsigned *);
 int (*state_path)(char *,size_t,const char *,unsigned,const char *);
 uint64_t (*clock)(void);
 uint64_t retry_delay;
 bool (*list)(const char *,uint32_t *,uint32_t *);
 __typeof__(bbp_path) *path;
#if R15_SAVE_SLOTS
 int (*peek)(int (*)(const char *),const char *,int (*)(const bbg_game *,const bbp_game *,void *),void *,bool);
 bool (*slots)(const char *,bb_slot_manifest *);
 bool (*absent)(const char *);
 __typeof__(bbp_playthrough_path) *playthrough_path;
#endif
} bb_postcard_inventory_io;

typedef struct {
 char base[512];
 char key[sizeof(((bb_catalog_item *)0)->key)];
 const bb_system_t *system;
 const bb_postcard_inventory_io *io;
 unsigned slot, present, retries;
 uint64_t retry_after;
 bb_postcard_launch pick;
 int state;
 bool known;
} bb_postcard_inventory;

#endif
