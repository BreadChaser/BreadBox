/* A fake DNS server on 127.0.0.1 for the updater's tests (dns.c, release.inc): mode decides what it answers. */
#include <dirent.h>
#include <pthread.h>
extern struct sockaddr_in bb_dns_host_servers[2];
extern int bb_dns_host_server_count;
enum { ANSWER, CHAIN, NO_NAME, SILENT, DROP_FIRST, WRONG_ID_FIRST, NO_V4, TRUNCATED, WRONG_QUESTION, SPOOFED_FIRST,
       SERVER_FAILURE, FLOOD, MISSING_NAMES };   /* MISSING_NAMES: no such name for names starting "missing", else ANSWER */
static uint32_t fake_ttl = 120;   /* the time to live of every answer */
typedef struct { int fd, mode, questions, stop; pthread_t thread; struct sockaddr_in at; } fake_dns;

static int open_fds(void)
{
	int n = 0;
	DIR *d = opendir("/proc/self/fd");
	for (struct dirent *e; d && (e = readdir(d));) n += e->d_name[0] != '.';
	if (d) closedir(d);
	return n;
}

/* An answer to question q (n bytes) in r: mode decides what it says. The address is 192.0.2.7 unless spoofed. */
static size_t make_answer(const uint8_t *q, size_t n, uint8_t *r, int mode, uint8_t last)
{
	memcpy(r, q, n);
	r[2] = 0x81; r[3] = 0x80;
	size_t at = n;
	if (mode == TRUNCATED) r[2] |= 0x02;
	if (mode == WRONG_QUESTION) r[13] ^= 0x01;   /* the first letter of the question name */
	if (mode == MISSING_NAMES) mode = n > 20 && !memcmp(q + 13, "missing", 7) ? NO_NAME : ANSWER;
	if (mode == NO_NAME) { r[3] = 0x83; return at; }
	if (mode == SERVER_FAILURE) { r[3] = 0x82; return at; }
	if (mode == NO_V4) return at;
	int answers = 0;
	if (mode == CHAIN) {   /* <name> CNAME edge.example ; edge.example A */
		static const uint8_t edge[] = { 4, 'e', 'd', 'g', 'e', 7, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 0 };
		r[at++] = 0xc0; r[at++] = 12;
		uint8_t head[] = { 0, 5, 0, 1, 0, 0, 0, 60, 0, sizeof(edge) };
		memcpy(r + at, head, 10); at += 10;
		size_t edge_at = at;
		memcpy(r + at, edge, sizeof(edge)); at += sizeof(edge);
		r[at++] = 0xc0; r[at++] = (uint8_t)edge_at;
		answers++;
	} else { r[at++] = 0xc0; r[at++] = 12; }
	uint8_t a[] = { 0, 1, 0, 1, (uint8_t)(fake_ttl >> 24), (uint8_t)(fake_ttl >> 16), (uint8_t)(fake_ttl >> 8), (uint8_t)fake_ttl,
	                0, 4, 192, 0, 2, last };
	memcpy(r + at, a, sizeof(a)); at += sizeof(a);
	r[7] = (uint8_t)(answers + 1);
	return at;
}
static void *serve(void *arg)
{
	fake_dns *f = arg;
	uint8_t q[512], r[600];
	for (;;) {
		struct sockaddr_in from;
		socklen_t fl = sizeof(from);
		ssize_t n = recvfrom(f->fd, q, sizeof(q), 0, (struct sockaddr *)&from, &fl);
		if (__atomic_load_n(&f->stop, __ATOMIC_ACQUIRE)) return NULL;
		if (n < 12) continue;
		int seen = __atomic_add_fetch(&f->questions, 1, __ATOMIC_ACQ_REL);
		if (f->mode == SILENT || (f->mode == DROP_FIRST && seen == 1)) continue;
		if (f->mode == FLOOD) {   /* strangers' answers (wrong id), without a pause, until told to stop */
			size_t len = make_answer(q, (size_t)n, r, ANSWER, 66);
			r[0] ^= 0x55;
			while (!__atomic_load_n(&f->stop, __ATOMIC_ACQUIRE)) sendto(f->fd, r, len, 0, (struct sockaddr *)&from, fl);
			return NULL;
		}
		if (f->mode == WRONG_ID_FIRST && seen == 1) {   /* a late answer to someone else's question first */
			size_t len = make_answer(q, (size_t)n, r, ANSWER, 66);
			r[0] ^= 0x55;
			sendto(f->fd, r, len, 0, (struct sockaddr *)&from, fl);
		}
		if (f->mode == SPOOFED_FIRST) {   /* a forged answer with the right id, from another port */
			int other = socket(AF_INET, SOCK_DGRAM, 0);
			size_t len = make_answer(q, (size_t)n, r, ANSWER, 66);
			sendto(other, r, len, 0, (struct sockaddr *)&from, fl);
			close(other);
			usleep(20000);
		}
		int mode = f->mode == DROP_FIRST || f->mode == WRONG_ID_FIRST || f->mode == SPOOFED_FIRST ? ANSWER : f->mode;
		size_t len = make_answer(q, (size_t)n, r, mode, 7);
		sendto(f->fd, r, len, 0, (struct sockaddr *)&from, fl);
	}
}
static void dns_start(fake_dns *f, int mode)
{
	memset(f, 0, sizeof(*f));
	f->mode = mode;
	f->fd = socket(AF_INET, SOCK_DGRAM, 0);
	f->at = (struct sockaddr_in){ .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
	socklen_t len = sizeof(f->at);
	assert(f->fd >= 0 && !bind(f->fd, (struct sockaddr *)&f->at, len) && !getsockname(f->fd, (struct sockaddr *)&f->at, &len));
	assert(!pthread_create(&f->thread, NULL, serve, f));
}
static void dns_finish(fake_dns *f)
{
	__atomic_store_n(&f->stop, 1, __ATOMIC_RELEASE);
	int poke = socket(AF_INET, SOCK_DGRAM, 0);
	sendto(poke, "x", 1, 0, (struct sockaddr *)&f->at, sizeof(f->at));
	close(poke);
	pthread_join(f->thread, NULL);
	close(f->fd);
}
static void dns_use(fake_dns *a, fake_dns *b)
{
	bb_dns_host_server_count = 0;
	if (a) bb_dns_host_servers[bb_dns_host_server_count++] = a->at;
	if (b) bb_dns_host_servers[bb_dns_host_server_count++] = b->at;
	bb_dns_forget();
}
