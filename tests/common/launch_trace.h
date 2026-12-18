/* Golden streams from before the launch UI change. Hash ordered SD operations separately from
 * their payloads so a same-length change and an extra probe both fail. */
#pragma once
#include <openssl/evp.h>
#include <stdarg.h>
#include <errno.h>
static EVP_MD_CTX *ops_hash, *bytes_hash;

/* Give each underlying inode a stable number for the desktop identity cache.
 * Keep distinct files distinct, including replacements by rename. */
static void trace_op(const char *format, ...);
static ino_t inodes[64];
static unsigned inode_count;
static int trace_stat(int rc, struct stat *st)
{
    if (rc || !ops_hash) return rc;
    unsigned i = 0;
    while (i < inode_count && inodes[i] != st->st_ino) i++;
    assert(i < sizeof inodes / sizeof *inodes);
    if (i == inode_count) inodes[inode_count++] = st->st_ino;
    st->st_ino = i + 1;
    st->st_dev = 1;
    st->st_mtim = st->st_ctim = (struct timespec){1765000000, 0};
    return rc;
}
int __real_fstat(int,struct stat *);
int __wrap_fstat(int fd,struct stat *st)
{
    trace_op("fstat");
    return trace_stat(__real_fstat(fd,st),st);
}

static void trace_start(void)
{
    assert(!ops_hash);
    inode_count = 0;
    ops_hash = EVP_MD_CTX_new();
    bytes_hash = EVP_MD_CTX_new();
    assert(ops_hash && EVP_DigestInit_ex(ops_hash, EVP_sha256(), NULL));
    assert(bytes_hash && EVP_DigestInit_ex(bytes_hash, EVP_sha256(), NULL));
}

static void trace_op(const char *format, ...)
{
    if (!ops_hash) return;
    int saved = errno;
    char line[4096];
    va_list args;
    va_start(args, format);
    int n = vsnprintf(line, sizeof line, format, args);
    va_end(args);
    assert(n > 0 && (size_t)n < sizeof line);
    assert(EVP_DigestUpdate(ops_hash, line, n + 1));
    if (getenv("BB_TRACE_SD")) fprintf(stderr, "%s\n", line);
    errno = saved;
}

static void trace_bytes(const char *kind, const void *data, size_t n)
{
    if (!ops_hash) return;
    trace_op("%s %zu", kind, n);
    assert(EVP_DigestUpdate(bytes_hash, data, n));
}

static void trace_end(const char *name, const char *operations, const char *bytes)
{
    EVP_MD_CTX *contexts[] = {ops_hash, bytes_hash};
    ops_hash = bytes_hash = NULL;
    char actual[2][65];
    for (int i = 0; i < 2; i++) {
        unsigned char digest[32];
        unsigned size;
        assert(EVP_DigestFinal_ex(contexts[i], digest, &size) && size == sizeof digest);
        EVP_MD_CTX_free(contexts[i]);
        for (unsigned j = 0; j < size; j++) sprintf(actual[i] + j*2, "%02x", digest[j]);
    }
    fprintf(stderr, "SD trace %s %s %s\n", name, actual[0], actual[1]);
    assert(!strcmp(actual[0], operations) && !strcmp(actual[1], bytes));
}

size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *p, size_t z, size_t n, FILE *f)
{
    size_t wrote = __real_fwrite(p, z, n, f);
    trace_bytes("write", p, wrote*z);
    return wrote;
}
#ifndef TRACE_CART
int __real_fclose(FILE *);
int __wrap_fclose(FILE *f) { trace_op("close"); return __real_fclose(f); }
int __real_fseek(FILE *,long,int);
int __wrap_fseek(FILE *f,long n,int w) { trace_op("seek %ld %d",n,w); return __real_fseek(f,n,w); }
#endif
#ifndef TRACE_OWNER
int __real_rename(const char *, const char *);
int __wrap_rename(const char *a,const char *b) { trace_op("rename %s %s",a,b); return __real_rename(a,b); }
int __real_remove(const char *);
int __wrap_remove(const char *p) { trace_op("remove %s",p); return __real_remove(p); }
int __real_mkdir(const char *,mode_t);
int __wrap_mkdir(const char *p,mode_t m) { trace_op("mkdir %s",p); return __real_mkdir(p,m); }
#endif

#ifdef TRACE_DIRECTORIES
#include <dirent.h>
/* Give launch traces the same directory input on ext4 and overlayfs.
 * Sort at the fixture boundary only. All stat calls, writes and reads are
 * still hashed in the order the production history scanner issues them. */
static struct fixture_dir { DIR *dir; struct dirent entries[64]; unsigned count,next; } dirs[4];
static struct fixture_dir *directory(DIR *d)
{
 for(unsigned i=0;i<4;i++)if(dirs[i].dir==d)return &dirs[i];
 return NULL;
}
int __real_closedir(DIR *);
int __wrap_closedir(DIR *d)
{
 struct fixture_dir *entry=directory(d);
 if(entry)entry->dir=NULL;
 return __real_closedir(d);
}
static int by_name(const void *a,const void *b)
{return strcmp(((const struct dirent *)a)->d_name,((const struct dirent *)b)->d_name);}
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *d)
{
 if(!ops_hash)return __real_readdir(d);
 struct fixture_dir *entry=directory(d);
 if(!entry){
  entry=directory(NULL);assert(entry);
  entry->dir=d;entry->count=entry->next=0;
  struct dirent *e;
  while((errno=0,(e=__real_readdir(d)))){
   assert(entry->count<64 && e->d_reclen<=sizeof(*e));
   memcpy(&entry->entries[entry->count++],e,e->d_reclen);
  }
  assert(!errno);
  qsort(entry->entries,entry->count,sizeof(*entry->entries),by_name);
 }
 if(entry->next<entry->count)return &entry->entries[entry->next++];
 return NULL;
}
time_t __wrap_time(time_t *t){time_t now=1765000000;if(t)*t=now;return now;}
#endif
