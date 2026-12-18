/* Freestanding memory/string/float helpers for modules/resident/ (zero libc/libm links).
 * GPL-2.0-or-later. */
#ifndef BB_RESIDENT_MOD_LIBC_H
#define BB_RESIDENT_MOD_LIBC_H
#include <stddef.h>
#include <stdint.h>

void *memset(void *dst, int c, size_t n);
void *memcpy(void *dst, const void *src, size_t n);
void *memmove(void *dst, const void *src, size_t n);
int memcmp(const void *a, const void *b, size_t n);
void *memchr(const void *s, int c, size_t n);
size_t strlen(const char *s);
char *strcpy(char *dst, const char *src);
int strcmp(const char *a, const char *b);
int strncmp(const char *a, const char *b, size_t n);
int strcasecmp(const char *a, const char *b);
int strncasecmp(const char *a, const char *b, size_t n);
char *strchr(const char *s, int c);
char *strrchr(const char *s, int c);
char *strstr(const char *hay, const char *needle);

static inline float mod_fminf(float a, float b) { return a < b ? a : b; }
static inline float mod_fmaxf(float a, float b) { return a > b ? a : b; }
static inline float mod_fabsf(float a) { return a < 0.0f ? -a : a; }
static inline float mod_floorf(float x) { int i = (int)x; return (x < (float)i) ? (float)(i - 1) : (float)i; }
static inline float mod_ceilf(float x) { int i = (int)x; return (x > (float)i) ? (float)(i + 1) : (float)i; }
static inline long mod_lroundf(float x) { return (long)(x >= 0.0f ? x + 0.5f : x - 0.5f); }
static inline float mod_sqrtf(float x)
{
 if (x <= 0.0f) return 0.0f;
 float r;
 __asm__("vsqrt.f32 %0, %1" : "=t"(r) : "t"(x));
 return r;
}
static inline int mod_abs(int v) { return v < 0 ? -v : v; }

#define fminf mod_fminf
#define fmaxf mod_fmaxf
#define fabsf mod_fabsf
#define floorf mod_floorf
#define ceilf mod_ceilf
#define lroundf mod_lroundf
#define sqrtf mod_sqrtf
#define abs mod_abs

#endif
