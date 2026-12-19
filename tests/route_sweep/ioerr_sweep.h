/* I/O error injection sweep (EIO transient, EIO persistent, ENOSPC on writes) over real production routes. */
#ifndef ROUTE_SWEEP_IOERR_SWEEP_H
#define ROUTE_SWEEP_IOERR_SWEEP_H

#include "sweep.h"
#include <stdbool.h>

typedef struct {
	bool full;                /* false = --quick sampled, true = --full every call */
	bool keep_going;
	const char *scenario_filter;
	unsigned long cut_from;
	unsigned long cut_to;
} extra_sweep_opts;

typedef struct {
	unsigned long cases;
	unsigned long violations;
	unsigned scenarios;
} extra_sweep_totals;

/* Run I/O error sweep (E1, E2, E3a, E3b, E4). Returns true if 0 violations (or keep_going). */
bool run_ioerr_sweep(const extra_sweep_opts *opts, const char *work_root, extra_sweep_totals *totals);

#endif
