#pragma once

#include <stdio.h>
#include <sys/stat.h>

#include "bb_forwarder_app.h"
#include "bb_forwarder_icon.h"
#include "bb_forwarder_identity.h"
#include "bb_index.h"
#include "safefile.h"

#ifdef __arm__
#include <3ds.h>
#endif

typedef struct {
 FILE *(*open)(const char *, const char *);
 int (*seek)(FILE *, long, int);
 long (*tell)(FILE *);
 size_t (*read)(void *, size_t, size_t, FILE *);
 int (*getc)(FILE *);
 int (*error)(FILE *);
 int (*close)(FILE *);
 bool (*session_active)(void);
 bool (*item)(const bb_system_t *, int, bb_catalog_item *);
 bool (*identity_adapter)(const bb_system_t *, int, const char *, uint8_t[32], bool *, bb_forwarder_system_identity,
  const bb_forwarder_poll *);
 bool (*cover)(int, uint16_t *, bb_forwarder_icon_convert);
 int (*stat_path)(const char *, struct stat *);
 bool (*cancel_search)(void);
 bool (*yield_search)(bool settling); // false: settling (the index has ended) for over 30 s
 unsigned (*generation)(const bb_system_t *); // moves when the system's published games change
 void (*index_service)(void);
 bool (*index_poll)(bool);
 bool (*library_final)(const bb_system_t *);
 const char *(*system_id)(const bb_system_t *);
 bool (*cart_identity)(const bb_system_t *, const char *, bb_content_id *, const bb_forwarder_poll *);
 bb_index_status_t (*index_status)(void);
 const char *(*index_root)(void);
 int (*count)(const bb_system_t *);
 bool (*launch_row)(const bb_system_t *, int, const bb_catalog_item *, char *, size_t);
 bool (*cancel_card)(void);   // B, or a tap on the Cancel button of the progress card on screen
 void (*cancelable)(bool on); // the progress card shows Cancel only while the work can still be stopped
} bb_forwarder_menu_io;

// A package setting, independent of the process limit a shortcut actually received.
static inline unsigned bb_forwarder_old_mib(const bb_forwarder_menu_io *io)
{
 FILE *file = io->open("romfs:/forwarder/old-mib", "rb");
 if (!file)
  return 0;
 int mib = io->getc(file);
 bool valid = (mib == 64 || mib == 80) && io->getc(file) == EOF && !io->error(file);
 return !io->close(file) && valid ? (unsigned)mib : 0;
}

typedef struct {
 const char *(*disc_path)(int row, unsigned disc);
 bool (*list_each)(const char *, bool (*)(const char *, void *), void *);
 unsigned *disc_select;
 unsigned *disc_count;
 int (*open)(const char *);
 int (*close)(void);
 int (*tracks)(unsigned char *);
 int (*track_time)(int, unsigned char *);
 int (*read_track)(const unsigned char *, void *);
} bb_forwarder_ps1_io;

typedef struct {
 bool (*homebrew)(void);
 bool (*closing)(void);
 int32_t (*service_open)(void);
 void (*service_close)(void);
 bool (*writer_begin)(void);
 void (*writer_end)(void);
 safe_name_t (*candidates)(const char *, unsigned *);
 safe_name_t (*name)(const char *, long *);
 void *(*load)(const char *, const safe_format_t *, unsigned, safe_info_t *);
 void (*release)(void *);
 bool (*write)(const char *, const safe_format_t *, const void *, bool);
 bool (*verify)(const char *, const void *, size_t);
 bool (*publish)(const char *, const char *, const void *, size_t, void *, size_t);
 int (*remove_file)(const char *);
 bool (*title_count)(bool sd, uint32_t *);
 bool (*title_list)(bool sd, uint32_t cap, uint64_t *, uint32_t *);
 bool (*product)(uint64_t, char *);
 bb_forwarder_presence (*content)(uint64_t, uint32_t *, unsigned *); // READ: one, MIXED: several
 bool (*version)(uint64_t, uint16_t *);
 bool (*sd_free)(uint64_t *bytes);
 bool (*code_open)(uint64_t, uint32_t *);
 int32_t (*code_size)(uint32_t, uint64_t *);
 int32_t (*code_read)(uint32_t, uint32_t *, uint64_t, void *, uint32_t);
 int32_t (*code_close)(uint32_t);
 bool (*begin)(uint32_t *);
 int32_t (*write_chunk)(uint32_t, uint32_t *, uint64_t, const void *, uint32_t, uint32_t);
 int32_t (*finish)(uint32_t);
 void (*cancel)(uint32_t);
 const bb_forwarder_menu_io *menu;
 const bb_forwarder_ps1_io *ps1;
 void *(*alloc)(size_t);
 void (*dealloc)(void *);
 int (*format)(char *, size_t, const char *, ...);
 bool (*digest)(const void *, size_t, uint8_t[32]);
 bool (*serial)(const char *, char *);
} bb_forwarder_platform;

#ifdef __arm__
_Static_assert(sizeof(bb_forwarder_platform) == 140u, "ARM32 forwarder overlay import table size");
#endif

extern const bb_forwarder_platform bb_forwarder_platform_3ds;
extern const bb_forwarder_ps1_io bb_forwarder_ps1_ports;
