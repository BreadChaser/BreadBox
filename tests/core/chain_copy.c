#include <assert.h>
#include <stdlib.h>
#include "../../core/plugins/gpulib/chain_copy.h"
int main(void)
{
 for (unsigned n = 1; n <= 255; n++) {
  uint32_t *src = malloc(n * sizeof(*src));
  assert(src);
  for (unsigned i = 0; i < n; i++) src[i] = i * 0x1234567u;
  for (unsigned offset = 0; offset < 8; offset++) {
   uint32_t dst[264], ref[264];
   memset(dst, 0x55, sizeof dst);
   memcpy(ref, dst, sizeof dst);
   memcpy(ref + offset, src, n * sizeof(*src));
   chain_copy(dst + offset, src, n);
   assert(!memcmp(ref, dst, sizeof dst));
  }
  free(src);
 }
}
