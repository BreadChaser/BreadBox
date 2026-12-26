// Exercise the production list walker with synchronous and queued renderers.
#include <assert.h>
#include "../../core/plugins/gpulib/gpu.c"

static uint16_t pixels[512][1024];
uint16_t *psx3d_vram2;
static uint32_t queue[8][3];
static unsigned pending, submitted;
#define XY(x,y) ((unsigned)(x) | ((unsigned)(y) << 16))
#define AREA(x,y) ((unsigned)(x) | ((unsigned)(y) << 10))
#define FILL(x,y,w,h) 0x02000000, XY(x,y), XY(w,h)

void renderer_sync_ecmds(uint32_t *regs) {}
void gpu_async_sync_ecmds(struct psx_gpu *g) {}
void renderer_update_caches(int x, int y, int w, int h, int changed) {}

static void execute(const uint32_t *p)
{
  assert(p[0] == 0x02000000);
  for (unsigned y = 0; y < (p[2] >> 16); ++y)
    for (unsigned x = 0; x < (((p[2] & 1023) + 15) & ~15u); ++x)
      pixels[((p[1] >> 16) + y) & 511][((p[1] & 1008) + x) & 1023] = 0;
}

void renderer_flush_queues(void)
{
  for (unsigned i = 0; i < pending; ++i) execute(queue[i]);
  pending = 0;
}

int renderer_do_cmd_list(uint32_t *p, int n, uint32_t *regs, int *s, int *l, int *cmd)
{
  assert(!gpu.async && n == 3);
  ++submitted;
  execute(p);
  return n;
}

int gpu_async_do_cmd_list(struct psx_gpu *g, const uint32_t *p, int n,
    int *s, int *l, int *cmd, int *dirty)
{
  assert(g->async && n == 3 && pending < 8);
  ++submitted;
  memcpy(queue[pending++], p, 12);
  return n;
}

static void skip(uint32_t *p, int n)
{
  int sum = 0, last = 0, cmd = -1;
  assert(do_cmd_list_skip(&gpu, p, n, &sum, &last, &cmd) == n);
}

static void check(int immediate, unsigned x, unsigned y, unsigned w, unsigned h)
{
  uint32_t fill[] = {FILL(x,y,w,h)};
  submitted = 0;
  skip(fill, 3);
  assert(submitted == immediate);
  assert(!!gpu.frameskip.pending_fill[0] == !immediate);
  renderer_flush_queues();
}

static void run(int async)
{
  memset(&gpu, 0, sizeof(gpu));
  gpu.vram = &pixels[0][0];
  gpu.async = async ? (void *)&queue : NULL;
  gpu.screen.w = 256;
  gpu.screen.h = 240;
  gpu.ex_regs[3] = AREA(0,0);
  gpu.ex_regs[4] = AREA(255,239);
  memset(pixels, 0x55, sizeof(pixels));
  // Move the draw buffer in the very list that clears two texture rows.
  uint32_t rows[] = {0xe3000000 | AREA(256,0), 0xe4000000 | AREA(511,239),
    FILL(0,384,64,12), FILL(0,396,64,12), FILL(256,0,16,1)};
  submitted = 0;
  skip(rows, ARRAY_SIZE(rows));
  assert(submitted == 2 && gpu.frameskip.pending_fill[1] == XY(256,0));
  uint32_t next[] = {0xe1000000};
  skip(next, 1);
  uint32_t glyph[] = {0x80000000, XY(896,240), XY(2,384), XY(2,8)};
  do_vram_copy(gpu.vram, gpu.ex_regs, glyph);
  for (int y = 0; y < 24; ++y)
    for (int x = 0; x < 64; ++x)
      assert(pixels[384+y][x] == (y < 8 && x >= 2 && x < 4 ? 0x5555 : 0));
  assert(pixels[0][256] == 0x5555 && pixels[384][64] == 0x5555);
  check(0, 255,239,1,1);
  check(0, 511,239,1,1);
  check(1, 512,239,1,1);
  check(0, 1008,0,17,1);
  check(0, 0,510,1,3);
  check(1, 1008,510,16,2);
  gpu.screen.src_x = 960;
  gpu.screen.src_y = 500;
  check(0, 0,0,16,1);
  check(1, 192,228,16,1);
  gpu.screen.src_x = gpu.screen.src_y = 0;
  gpu.status = PSX_GPU_STATUS_INTERLACE | PSX_GPU_STATUS_DHEIGHT;
  gpu.screen.y1 = 16;
  gpu.screen.y2 = 256;
  update_height(&gpu);
  assert(gpu.screen.h == 480);
  check(0, 0,479,16,1);
  check(1, 0,480,16,1);
  gpu.status |= PSX_GPU_STATUS_RGB24;
  check(0, 368,400,16,1);
  check(1, 384,400,16,1);
  check(1, 0,0,512,480); // large clears still execute
}

int main(void)
{
  run(0);
  run(1);
  return 0;
}
