typedef struct cover_lane cover_lane;
typedef struct cover_record cover_record;
#include "bb_forwarder_icon.h"

struct bb_cover_worker_io;
typedef struct {
 void (*bind)(const struct bb_cover_worker_io *);
 void (*close_lane)(cover_lane *lane);
 void (*free_lane)(cover_lane *lane);
 void (*flush)(void);
 enum spine_logo_answer (*spine)(cover_lane *lane, const cover_record *record, spine_logo_pixels *out);
 uint32_t * (*recipe)(cover_lane *lane, const cover_record *record, int *w, int *h);
 void (*run)(void *arg);
 bool (*icon)(int, uint16_t *, bb_forwarder_icon_convert);
} bb_cover_worker_api;
