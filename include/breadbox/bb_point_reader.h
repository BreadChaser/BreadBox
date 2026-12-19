/* Cold state readers. Borrow the running session's identity for one call. */
#pragma once
#include "bb_save.h"
#include "bb_state_disk.h"
#include "history.h"
#include "safefile.h"

typedef struct {
 const char *magic;
 const unsigned char *owner;
 bool (*valid)(const void *);
 bb_stamp_reader stamp;
 bool resume;
} bb_point_reader;
typedef struct {char magic[8];uint32_t crc,saved,played;uint16_t w,h;} bb_thumb_header;
int history_stream(FILE *f,size_t n,const char *magic,const unsigned char *owner,bool check_owner);
bool history_slot(const char *path,const bb_point_reader *reader,bb_slot_info *info,uint16_t *px,bool verify);
bool history_probe_cart(hist_entry_t *entry,bool previous,const bb_point_reader *reader);
bool history_matches(const char *path,const void *data,size_t size,safe_source_t selected,
 unsigned present,const void *expected,bool (*valid)(const void *));
safe_name_t history_sidecar(const void *state,const char *suffix,FILE *f,time_t *saved);
static inline hist_kind_t point_cause(bb_point_stamp s)
{
 return s.timer==1?HIST_TIMER:s.timer>=2 && s.timer<=4?HIST_PAUSE+s.timer-2:HIST_EXIT;
}
bool history_protect_erase(const char *key,const void *old,const unsigned char *next,size_t bytes);
void history_publish_stamp(const char *path,bb_point_stamp point,bb_stamp_reader read_stamp);
bool history_retire_cart(const char *key,const char *bak,bb_stamp_reader stamp_read);
void history_saved_over(const char *group,const char *path,unsigned slot,const safe_format_t *fmt);
