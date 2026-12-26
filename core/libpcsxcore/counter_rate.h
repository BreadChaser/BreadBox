#ifndef PSX_COUNTER_RATE_H
#define PSX_COUNTER_RATE_H
#include <stdint.h>

/* Root counter 1 can count scanlines. Constant divisors use a multiply
 * on ARM11. Restored counters may carry a different rate. */
static inline uint32_t counter1_ticks(uint32_t elapsed, uint32_t rate)
{
    if (rate == PSXCLK / 60 / 263)
        return elapsed / (PSXCLK / 60 / 263);
    if (rate == PSXCLK / 50 / 314)
        return elapsed / (PSXCLK / 50 / 314);
    return rate > 1 ? elapsed / rate : elapsed;
}
#endif
