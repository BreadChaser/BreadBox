#include <assert.h>
#define PSXCLK 33868800
#include "../../core/libpcsxcore/counter_rate.h"

int main(void)
{
    static const uint32_t rates[] = {0, 1, 2, 5, 8, 2146, 2157, 65535, UINT32_MAX};
    for (unsigned i = 0; i < sizeof(rates)/sizeof(rates[0]); ++i) {
        volatile uint32_t rate = rates[i];
        for (unsigned q = 0; q <= 0x10001; q++) {
            for (int offset = -1; offset <= 1; ++offset) {
                uint32_t elapsed = q * rate + offset;
                uint32_t ref = rate > 1 ? elapsed / rate : elapsed;
                assert(counter1_ticks(elapsed, rate) == ref);
            }
        }
    }
}
