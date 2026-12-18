#pragma once

#include "bb_forwarder_app.h"
#include "menu_overlay.h"

enum { BB_FORWARDER_OVERLAY_ABI = 5 };

typedef enum {
 BB_FW_OVERLAY_ADD,
 BB_FW_OVERLAY_RESOLVE,
 BB_FW_OVERLAY_OWNED,
 BB_FW_OVERLAY_STATUS,
} bb_forwarder_overlay_op;

typedef struct {
 bb_forwarder_overlay_op op;
 union {
  struct {
   const struct bb_system *system;
   int row;
   const char *short_title, *long_title, *publisher;
   const uint16_t *fallback;
   const bb_forwarder_banner *banner;
  } add;
  struct {
   const bb_forwarder_launch *launch;
   char *path;
   size_t cap;
  } resolve;
  struct {
   uint64_t sender;
   const uint8_t *arg;
  } owned;
  struct {
   const struct bb_system *system;
   int row;
   bool *cancel;
  } status;
 } input;
} bb_forwarder_overlay_request;

unsigned bb_forwarder_overlay_entry(const bb_overlay_imports *, void *);
