/* Two-cuts-by-two-owners sweep (T1=S1, T2=S2, T3=S3): cut owner A at i, run & cut owner B at j
 * (all B commit boundaries + seeded random sample), then restart cleanly in both orders under I1-I5. */
#ifndef ROUTE_SWEEP_TWO_CUT_SWEEP_H
#define ROUTE_SWEEP_TWO_CUT_SWEEP_H

#include "ioerr_sweep.h"

bool run_twocut_sweep(const extra_sweep_opts *opts, const char *work_root, extra_sweep_totals *totals);

#endif
