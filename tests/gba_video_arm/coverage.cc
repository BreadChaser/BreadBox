#include <stdio.h>
#include "arm/gba_video_arm.h"
#include "harness.h"

/* Wrap calls from video.cc without instrumenting the production assembly. */
#define WRAP(name, params, args)                         \
  static unsigned calls_##name;                         \
  extern "C" decltype(name) __real_##name;               \
  extern "C" void __wrap_##name params {                 \
    ++calls_##name;                                     \
    __real_##name args;                                 \
  }
#define TEXT_KERNEL(name) WRAP(name, (const GbaTextArmArgs *a), (a))
#define BLEND_KERNEL(name) WRAP(name, (uint16_t *dst, const void *src, uint32_t count, \
                                      const uint16_t *pal, const void *bp0,           \
                                      const void *bp1, uint32_t flags),               \
                                     (dst, src, count, pal, bp0, bp1, flags))
#define BRIGHTNESS_KERNEL(name) WRAP(name, (uint16_t *srcdst, uint32_t count, \
                                           const uint16_t *pal, uint32_t y, \
                                           uint32_t brighten),              \
                                          (srcdst, count, pal, y, brighten))
#include "kernels.inc"
#undef WRAP

unsigned text_kernel_calls() {
  unsigned total = 0;
#undef TEXT_KERNEL
#undef BLEND_KERNEL
#undef BRIGHTNESS_KERNEL
#define TEXT_KERNEL(name) total += calls_##name;
#define BLEND_KERNEL(name)
#define BRIGHTNESS_KERNEL(name)
#include "kernels.inc"
  return total;
}

static bool report_kernel(const char *name, unsigned calls) {
  if (calls == 0) {
    fprintf(stderr, "FAIL %s was never called\n", name);
    return false;
  }
  printf("  %s: %u calls\n", name, calls);
  return true;
}

bool check_kernel_coverage() {
  bool pass = true;
#undef TEXT_KERNEL
#undef BLEND_KERNEL
#undef BRIGHTNESS_KERNEL
#define TEXT_KERNEL(name) pass &= report_kernel(#name, calls_##name);
#define BLEND_KERNEL(name) TEXT_KERNEL(name)
#define BRIGHTNESS_KERNEL(name) TEXT_KERNEL(name)
#include "kernels.inc"
  return pass;
}
