/* Host call counts for a whole first move. Count missing stat as file + directory, and directory reads
 * in batches of 16 plus EOF. Stdio requests are at the mover boundary, not physical SD transfers. */
static struct {
	unsigned stats, ring_stats, missed, dirs, batches, make, slot_makes, opens, reads, writes, flush, sync, closes, renames;
	unsigned long long in, out;
} io;
static bool counting;

int __real_stat(const char *, struct stat *);
int __wrap_stat(const char *p, struct stat *st)
{
	int r = __real_stat(p, st);
	/* The reader probes the image size. A sparse disc this big exceeds the host suite's file limit.
	 * Only the disc is simulated here. Every progress file has its actual length. */
	if (!r && !strcmp(p, CRASH_DISC ".bin")) st->st_size = 632083536;
	if (counting) {
		io.stats++;
		io.missed += r && errno == ENOENT;
		if (strstr(p, "/backups/After/")) io.ring_stats++;
	}
	return r;
}
#include "../common/sd_mkdir.h"
int __wrap_mkdir(const char *p, mode_t m)
{
	if (counting) { io.make++; io.slot_makes += !!strstr(p, "/Slot 1"); }
	return test_sd_mkdir(p, m);
}
DIR *__real_opendir(const char *);
DIR *__wrap_opendir(const char *p)
{
	if (counting) io.dirs++;
	return __real_opendir(p);
}
struct dirent *__real_readdir(DIR *);
struct dirent *__wrap_readdir(DIR *d)
{
	static DIR *current;
	static unsigned index;
	struct dirent *e = __real_readdir(d);
	if (counting) {
		if (current != d) { current = d; index = 0; }
		if (!e) { io.batches++; current = NULL; }
		else if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..") && !(index++ % 16)) io.batches++;
	}
	return e;
}
FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *p, const char *m)
{
	if (counting) io.opens++;
	return __real_fopen(p, m);
}
int __real_open(const char *, int, ...);
int __wrap_open(const char *p, int flags, ...)
{
	if (counting) io.opens++;
	if (!(flags & O_CREAT)) return __real_open(p, flags);
	va_list args;
	va_start(args, flags);
	mode_t m = va_arg(args, mode_t);
	va_end(args);
	return __real_open(p, flags, m);
}
size_t __real_fread(void *, size_t, size_t, FILE *);
size_t __wrap_fread(void *p, size_t s, size_t n, FILE *f)
{
	size_t got = __real_fread(p, s, n, f);
	if (counting) { io.reads++; io.in += s * got; }
	return got;
}
size_t __real_fwrite(const void *, size_t, size_t, FILE *);
size_t __wrap_fwrite(const void *p, size_t s, size_t n, FILE *f)
{
	if (counting) { io.writes++; io.out += s * n; }
	return __real_fwrite(p, s, n, f);
}
int __real_fgetc(FILE *);
int __wrap_fgetc(FILE *f)
{
	if (counting) io.reads++;
	return __real_fgetc(f);
}
int __real_fsync(int);
int __wrap_fsync(int fd)
{
	if (counting) io.sync++;
	return __real_fsync(fd);
}
int __real_fflush(FILE *);
int __wrap_fflush(FILE *f)
{
	if (counting) io.flush++;
	return __real_fflush(f);
}
int __real_fclose(FILE *);
int __wrap_fclose(FILE *f)
{
	if (counting) io.closes++;
	return __real_fclose(f);
}
int __real_renameat2(int, const char *, int, const char *, unsigned);
int __wrap_renameat2(int a, const char *p, int b, const char *q, unsigned flags)
{
	if (counting) io.renames++;
	return __real_renameat2(a, p, b, q, flags);
}
static void report_requests(void)
{
	printf("upgrade requests: stat %u missed %u dir %u batches %u mkdir %u slot %u open %u read %u write %u "
		"rename %u total %u flush %u sync %u close %u read bytes %llu written %llu\n",
		io.stats, io.missed, io.dirs, io.batches, io.make, io.slot_makes, io.opens, io.reads, io.writes, io.renames,
		io.stats + io.missed + io.dirs + io.batches + io.make + io.opens + io.reads + io.writes + io.renames,
		io.flush, io.sync, io.closes, io.in, io.out);
}
