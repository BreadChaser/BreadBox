/* The Nintendo DS session loop & shared save-service ops (nds_run.c). GPL-2.0-or-later. */
#ifndef BB_NDS_RUN_H
#define BB_NDS_RUN_H
#include "bb_system.h"

extern const bb_save_ops bb_nds_save_ops;
extern const bb_dev_ops bb_nds_dev_ops;
bb_run_result bb_nds_run(const bb_launch *launch, char *error, size_t cap);

#endif
