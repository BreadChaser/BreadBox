/* Just enough of the 3DS SDK, citro2d/3d and the app for app/ui/page_turn.c to build on the host with injectable failures.
 * Every header page_turn.c includes by quotes is one of these (the harness builds a copy of page_turn.c next to them). */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int8_t s8;
typedef int64_t s64;
#define SYSCLOCK_ARM11 268111856ull
#define GX_BUFFER_DIM(a, b) ((a) | ((b) << 16))
#define GX_TRANSFER_RAW_COPY(x) (x)
#define GPU_RGBA8 0
#define GPU_A8 8
#define GPU_LINEAR 1
#define GPU_CLAMP_TO_EDGE 2
#define GPU_GEQUAL 0
#define GPU_GREATER 1
#define GPU_ALWAYS 0
#define GPU_WRITE_COLOR 0
#define GPU_WRITE_ALL 0
#define KEY_A (1u << 0)
#define KEY_B (1u << 1)
#define KEY_Y (1u << 2)
#define KEY_L (1u << 3)
#define KEY_R (1u << 4)
#define KEY_LEFT (1u << 5)
#define KEY_RIGHT (1u << 6)
#define KEY_CPAD_LEFT (1u << 7)
#define KEY_CPAD_RIGHT (1u << 8)
#define KEY_TOUCH (1u << 9)
#define KEY_X (1u << 10)
#define KEY_UP (1u << 11)
#define KEY_DOWN (1u << 12)
#define KEY_SELECT (1u << 13)
#define KEY_START (1u << 14)
#define KEY_CPAD_UP (1u << 15)
#define KEY_CPAD_DOWN (1u << 16)
#define CUR_PROCESS_HANDLE 0
#define GPU_TEXTURE_MAG_FILTER(x) (x)
#define GPU_TEXTURE_MIN_FILTER(x) (x)
#define GPU_TEXTURE_WRAP_S(x) (x)
#define GPU_TEXTURE_WRAP_T(x) (x)
#define C2DiF_Mode_ImageMult 1
typedef struct { void *data; int fmt; size_t size; int width, height; u32 param; } C3D_Tex;
typedef struct { u16 width, height; float left, top, right, bottom; } Tex3DS_SubTexture;
typedef struct { u16 px, py; } touchPosition;
typedef struct { C3D_Tex *tex; const Tex3DS_SubTexture *subtex; } C2D_Image;
typedef struct Tex3DS_Texture_s *Tex3DS_Texture;
typedef struct { void *colorBuf; int width, height; } C3D_FrameBuf;
typedef struct { C3D_FrameBuf fb; } C3D_Context;
typedef struct { C3D_FrameBuf frameBuf; } C3D_RenderTarget;
typedef struct { u32 lines, rule, margin, ink, paper; } paper_t;
typedef struct theme_s { u32 bar, shadow, surface; } theme_t;
typedef struct theme_room_s { u32 ink; } theme_room_t;
typedef struct bb_later_file { const char *path; void *buf; size_t size; int state; void (*after)(struct bb_later_file *); } bb_later_file;
enum { BB_LATER_QUEUED = 1, BB_LATER_READING = 2, BB_LATER_DONE = 3, BB_LATER_FAILED = 4 };
typedef struct { float x0, y0, w, h, tilt, radius; u32 back, back_solid, rule, margin; float rule_y0, rule_step, margin_x; u32 shadow, ink; const C2D_Image *art; } page_curl_look;
/* the harness's own switches and counters (faults.c) */
extern size_t f_linear_free, f_heap_largest, f_heap_total;
extern int f_linear_fail_after, f_calloc_fail, f_later_reads, f_flushes, f_present, f_present_turn, f_pre_draw_calls, f_curls;
extern int f_linear_live, f_heap_live, f_sounds, f_copies;
void f_drawings(bool curls);
void f_later_run(void);   /* the later thread: runs every queued job, in order */
void *linearAlloc(size_t n); void linearFree(void *p); size_t linearSpaceFree(void);
