#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Portable mirrors of Tex3DS_SubTexture / C2D_Image (verified by _Static_assert on 3DS). */
typedef struct {
 uint16_t width;
 uint16_t height;
 float left;
 float top;
 float right;
 float bottom;
} bb_theme_subtex;

typedef struct {
 void *tex;
 const bb_theme_subtex *subtex;
} bb_theme_img;

typedef struct {
 FILE *(*fopen)(const char *, const char *);
 size_t (*fread)(void *, size_t, size_t, FILE *);
 int (*fseek)(FILE *, long, int);
 long (*ftell)(FILE *);
 int (*fclose)(FILE *);
 void *(*malloc)(size_t);
 void (*free)(void *);
 void *(*linear_alloc)(size_t);
 void (*linear_free)(void *);
 void (*log_msg)(const char *, const char *);
 bool (*gsp_has_gpu_right)(void);
 void (*video_gpu_idle)(void);
 void (*flush_data_cache)(void *, uint32_t);
 void (*store_data_cache)(void *, uint32_t);
 const char *(*detect_model)(void);
 uint8_t *(*decode_png_rgba)(const char *, int, int, int *, int *);
 void *(*tex_create)(uint16_t, uint16_t, bool, bool, void **);
 void (*tex_destroy)(void *);
 void *(*font_load)(const void *, size_t);   /* a checked CFNT file, whole: the SDK copies it */
 void (*font_free)(void *);
 int (*button_style)(void);
 int (*ui_font)(void);   /* legacy, unused: superseded by ui_font_id below (kept so the table keeps its layout) */
 int (*paper_style)(void);
 const char *(*ui_font_id)(void);    /* Customize > Font: "" Theme, hand, clean, classic, mono, pixel, rounded, sd:<name> (may be NULL) */
 const char *(*icon_pack_id)(void);  /* Customize > Icons: "" Theme, hand, clean, sd:<folder> (may be NULL) */
 void *(*font_reseat)(void *);   /* new handle = moved, input = seated, NULL = release for game */
} bb_theme_assets_io;

void bb_theme_assets_bind(void);
