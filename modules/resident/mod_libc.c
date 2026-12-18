/* Freestanding memory and string helpers compiled directly into resident.bbm.
 * Avoids linking newlib or absolute app addresses into the fixed-VA resident module.
 * GPL-2.0-or-later. */
#include <stddef.h>
#include <stdint.h>

static inline unsigned char fold_ascii(unsigned char c)
{
 return (c >= 'A' && c <= 'Z') ? (unsigned char)(c + ('a' - 'A')) : c;
}

__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memset(void *dst, int c, size_t n)
{
 unsigned char *p = dst;
 unsigned char v = (unsigned char)c;
 while(n--)
  *p++ = v;
 return dst;
}

__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memcpy(void *dst, const void *src, size_t n)
{
 unsigned char *d = dst;
 const unsigned char *s = src;
 while(n--)
  *d++ = *s++;
 return dst;
}

__attribute__((optimize("no-tree-loop-distribute-patterns")))
void *memmove(void *dst, const void *src, size_t n)
{
 unsigned char *d = dst;
 const unsigned char *s = src;
 if(d == s || n == 0)
  return dst;
 if(d < s) {
  while(n--)
   *d++ = *s++;
 } else {
  d += n;
  s += n;
  while(n--)
   *--d = *--s;
 }
 return dst;
}

int memcmp(const void *a, const void *b, size_t n)
{
 const unsigned char *pa = a;
 const unsigned char *pb = b;
 while(n--) {
  if(*pa != *pb)
   return (int)*pa - (int)*pb;
  pa++;
  pb++;
 }
 return 0;
}

void *memchr(const void *s, int c, size_t n)
{
 const unsigned char *p = s;
 unsigned char target = (unsigned char)c;
 for(size_t i = 0; i < n; i++) {
  if(p[i] == target)
   return (void *)(p + i);
 }
 return NULL;
}

size_t strlen(const char *s)
{
 size_t n = 0;
 while(s[n])
  n++;
 return n;
}

char *strcpy(char *dst, const char *src)
{
 char *out = dst;
 while((*dst++ = *src++) != '\0') {}
 return out;
}

int strcmp(const char *a, const char *b)
{
 while(*a && *a == *b) {
  a++;
  b++;
 }
 return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int strncmp(const char *a, const char *b, size_t n)
{
 while(n && *a && *a == *b) {
  a++;
  b++;
  n--;
 }
 return n ? (int)(unsigned char)*a - (int)(unsigned char)*b : 0;
}

int strcasecmp(const char *a, const char *b)
{
 while(*a && fold_ascii((unsigned char)*a) == fold_ascii((unsigned char)*b)) {
  a++;
  b++;
 }
 return (int)fold_ascii((unsigned char)*a) - (int)fold_ascii((unsigned char)*b);
}

int strncasecmp(const char *a, const char *b, size_t n)
{
 while(n && *a && fold_ascii((unsigned char)*a) == fold_ascii((unsigned char)*b)) {
  a++;
  b++;
  n--;
 }
 return n ? (int)fold_ascii((unsigned char)*a) - (int)fold_ascii((unsigned char)*b) : 0;
}

char *strchr(const char *s, int c)
{
 do {
  if ((unsigned char)*s == (unsigned char)c) return (char *)s;
 } while (*s++);
 return NULL;
}

char *strrchr(const char *s, int c)
{
 char *last = NULL;
 char target = (char)c;
 for(;; s++) {
  if(*s == target)
   last = (char *)s;
  if(!*s)
   return last;
 }
}

char *strstr(const char *hay, const char *needle)
{
 if(!*needle)
  return (char *)hay;
 for(; *hay; hay++) {
  const char *h = hay;
  const char *n = needle;
  while(*h && *n && *h == *n) {
   h++;
   n++;
  }
  if(!*n)
   return (char *)hay;
 }
 return NULL;
}

size_t strspn(const char *s, const char *accept)
{
 const char *start = s;
 while(*s && strchr(accept, *s))
  s++;
 return (size_t)(s - start);
}
