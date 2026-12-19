/* Name lookups for every curl transfer, without ever holding the socket service (bb_dns.h). The answer is read from
 * untrusted network bytes: it is accepted only from the server asked, with our random id and our question, every
 * name and compression pointer bounded, A records only, a CNAME chain followed inside the answer for at most
 * DNS_HOPS hops, and a truncated answer is a failure. TLS verification is untouched, so a forged answer can only
 * make a transfer fail. */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "bb_dns.h"
#include "cold_code.h"
#if defined(BB_DNS_TEST_SERVER) && !defined(BB_UPDATE_DEV_URL)
#error BB_DNS_TEST_SERVER is for development packages only (with BB_UPDATE_DEV_URL, whose marker packaging refuses)
#endif
#ifdef __3DS__
#include <3ds.h>
BB_MENU_OBJECT;
static uint64_t dns_now(void) { return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000); }   /* ms since boot */
static uint32_t dns_entropy(void) { return (uint32_t)svcGetSystemTick(); }
static void dns_nap(void) { svcSleepThread(10000000LL); }
static void dns_yield(void) { svcSleepThread(100000LL); }
#else
#include <time.h>
struct sockaddr_in bb_dns_host_servers[2];   /* host builds: the test's servers (the console asks its socket service) */
int bb_dns_host_server_count;
static uint64_t dns_now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000;
}
static uint32_t dns_entropy(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)t.tv_nsec ^ (uint32_t)t.tv_sec * 2654435761u;
}
static void dns_nap(void) { usleep(10000); }
static void dns_yield(void) { usleep(100); }
#endif

#define DNS_PACKET 512
#define DNS_NAME 256
#define DNS_RESEND_MS 1000
#define DNS_HOPS 8
#define DNS_JUMPS 16
#define DNS_KEEP_MIN_S 30u
#define DNS_KEEP_MAX_S 3600u
#define DNS_KEPT 6

/* Kept answers: a hash of the name, its address, until when (seconds since boot). Fixed, no names, no heap. */
typedef struct { uint32_t name, addr, until; } dns_kept;
static dns_kept kept[DNS_KEPT] BB_MENU_BSS;
static uint32_t kept_lock BB_MENU_BSS;   /* several threads look up (update worker, cover lanes) */
static uint32_t id_state BB_MENU_BSS;
static uint32_t kept_epoch BB_MENU_BSS;   /* moves on every forget: an answer asked for before it is not kept */

static void lock(void) { while (__atomic_exchange_n(&kept_lock, 1, __ATOMIC_ACQUIRE)) dns_yield(); }
static void unlock(void) { __atomic_store_n(&kept_lock, 0, __ATOMIC_RELEASE); }

static uint32_t name_hash(const char *s)
{
	uint32_t h = 2166136261u;
	for (; *s; s++) h = (h ^ (uint8_t)(*s | 0x20)) * 16777619u;
	return h | 1;   /* 0 marks an empty slot */
}
static void dotted(uint32_t addr, char ip[16])
{
	const uint8_t *a = (const uint8_t *)&addr;   /* network order */
	snprintf(ip, 16, "%u.%u.%u.%u", a[0], a[1], a[2], a[3]);
}
/* A fresh question id: the clock mixed into a running state (xorshift), never the same twice in a row. */
static uint16_t next_id(void)
{
	uint32_t x = __atomic_load_n(&id_state, __ATOMIC_RELAXED) ^ dns_entropy() ^ 0x9e3779b9u;
	x ^= x << 13; x ^= x >> 17; x ^= x << 5;
	__atomic_store_n(&id_state, x, __ATOMIC_RELAXED);
	return (uint16_t)(x ^ (x >> 16));
}

void bb_dns_forget(void)
{
	lock();
	memset(kept, 0, sizeof(kept));
	kept_epoch++;
	unlock();
}

/* The console's DNS servers (at most two). */
static int dns_servers(struct sockaddr_in out[2])
{
#if defined(__3DS__) && defined(BB_DNS_TEST_SERVER)
	/* Console fixture builds only (cia-development): a dead DNS server without touching the console's settings. */
	out[0] = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(53) };
	return inet_pton(AF_INET, BB_DNS_TEST_SERVER, &out[0].sin_addr) == 1;
#elif defined(__3DS__)
	/* The service answers NETOPT_DNS_TABLE with 336 bytes (soc.h): the buffer holds at least that, in whole entries. */
	SOCU_DNSTableEntry table[(336 + sizeof(SOCU_DNSTableEntry) - 1) / sizeof(SOCU_DNSTableEntry)];
	_Static_assert(sizeof(table) >= 336, "NETOPT_DNS_TABLE needs 336 bytes");
	socklen_t len = sizeof(table);
	memset(table, 0, sizeof(table));
	if (SOCU_GetNetworkOpt(SOL_CONFIG, NETOPT_DNS_TABLE, table, &len) < 0 || len > sizeof(table)) return 0;
	int n = 0;
	for (unsigned i = 0; i < len / sizeof(*table) && n < 2; i++)
		if (table[i].family == AF_INET && table[i].ip.s_addr && !(n && out[0].sin_addr.s_addr == table[i].ip.s_addr))   /* a server listed twice counts once */
			out[n++] = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(53), .sin_addr = table[i].ip };
	return n;
#else
	int n = bb_dns_host_server_count < 2 ? bb_dns_host_server_count : 2;
	memcpy(out, bb_dns_host_servers, (size_t)n * sizeof(*out));
	return n;
#endif
}

/* "a.b.c" as DNS labels at q; the length written, 0 when it does not fit or a label is empty or too long. */
static size_t put_name(uint8_t *q, size_t cap, const char *host)
{
	size_t at = 0, total = strlen(host);
	if (!total || total > 253 || host[total - 1] == '.') return 0;   /* no root, no trailing dot: the answer names it so */
	while (*host) {
		const char *dot = strchr(host, '.');
		size_t n = dot ? (size_t)(dot - host) : strlen(host);
		if (!n || n > 63 || at + 1 + n + 1 > cap) return 0;
		q[at++] = (uint8_t)n;
		memcpy(q + at, host, n);
		at += n;
		host += n + (dot != NULL);
	}
	q[at++] = 0;
	return at;
}

/* The name at m[*off] (lowercase, dotted) into out; *off moves past it in place (a pointer counts 2 bytes). Pointers
 * must point backwards (no loops), at most DNS_JUMPS of them; nothing is read past n. False on any damage. */
static bool read_name(const uint8_t *m, size_t n, size_t *off, char out[DNS_NAME])
{
	size_t at = *off, len = 0;
	bool jumped = false;
	for (int jumps = 0;;) {
		if (at >= n) return false;
		uint8_t c = m[at];
		if (!c) { if (!jumped) *off = at + 1; break; }
		if ((c & 0xc0) == 0xc0) {
			if (at + 1 >= n || ++jumps > DNS_JUMPS) return false;
			size_t to = ((size_t)(c & 0x3f) << 8) | m[at + 1];
			if (to >= at) return false;   /* only backwards: no loops */
			if (!jumped) *off = at + 2;
			jumped = true;
			at = to;
			continue;
		}
		if (c & 0xc0 || at + 1 + c > n || len + c + 1 >= DNS_NAME) return false;
		if (len) out[len++] = '.';
		for (unsigned i = 0; i < c; i++) {
			char ch = (char)m[at + 1 + i];
			out[len++] = ch >= 'A' && ch <= 'Z' ? (char)(ch | 0x20) : ch;
		}
		at += 1 + c;
	}
	out[len] = 0;
	return true;
}

#define DNS_NOT_OURS ((bb_dns_result)(BB_DNS_STOPPED + 1))   /* another id or question: ignored, the wait goes on */
typedef struct { char name[DNS_NAME]; unsigned type, klass, size; uint32_t ttl; size_t data; } dns_record;
/* The record at *off; *off moves past it. */
static bool read_record(const uint8_t *m, size_t n, size_t *off, dns_record *r)
{
	if (!read_name(m, n, off, r->name) || *off + 10 > n) return false;
	const uint8_t *p = m + *off;
	r->type = (p[0] << 8) | p[1];
	r->klass = (p[2] << 8) | p[3];
	r->ttl = ((uint32_t)p[4] << 24) | ((uint32_t)p[5] << 16) | ((uint32_t)p[6] << 8) | p[7];
	r->size = (p[8] << 8) | p[9];
	r->data = *off + 10;
	if (r->data + r->size > n) return false;
	*off = r->data + r->size;
	return true;
}

/* An answer to our question (id, host, type A): its address, following CNAMEs inside the answer. */
BB_MENU_CODE static bb_dns_result read_answer(const uint8_t *m, size_t n, uint16_t id, const char *host,
                                              uint32_t *addr, uint32_t *ttl)
{
	if (n < 12 || ((m[0] << 8) | m[1]) != id || !(m[2] & 0x80) || (m[2] & 0x78)) return DNS_NOT_OURS;   /* our id, a reply */
	unsigned rcode = m[3] & 15, questions = (m[4] << 8) | m[5], answers = (m[6] << 8) | m[7];
	size_t off = 12;
	char name[DNS_NAME], want[DNS_NAME];
	if (questions != 1 || !read_name(m, n, &off, name) || off + 4 > n || strcasecmp(name, host) ||
	    ((m[off] << 8) | m[off + 1]) != 1 || ((m[off + 2] << 8) | m[off + 3]) != 1) return DNS_NOT_OURS;   /* our question */
	off += 4;
	if (m[2] & 0x02) return BB_DNS_FAILED;   /* truncated: no TCP here */
	if (rcode == 3) return BB_DNS_NOT_FOUND;
	if (rcode) return BB_DNS_FAILED;
	size_t first = off;
	snprintf(want, sizeof(want), "%s", host);
	for (int hops = 0;; hops++) {   /* one pass over the answers per name of the chain */
		bool moved = false;
		off = first;
		for (unsigned i = 0; i < answers && !moved; i++) {
			dns_record r;
			if (!read_record(m, n, &off, &r)) return BB_DNS_FAILED;
			if (r.klass != 1 || strcasecmp(r.name, want)) continue;
			if (r.type == 1 && r.size == 4) { memcpy(addr, m + r.data, 4); *ttl = r.ttl; return BB_DNS_OK; }
			if (r.type == 5) {
				if (hops == DNS_HOPS) return BB_DNS_FAILED;   /* a chain longer than DNS_HOPS, or a loop */
				size_t at = r.data;
				if (!read_name(m, r.data + r.size, &at, name)) return BB_DNS_FAILED;
				snprintf(want, sizeof(want), "%s", name);
				moved = true;
			}
		}
		if (!moved) return BB_DNS_NOT_FOUND;   /* the name has no IPv4 address in this answer */
	}
}

/* Which of the servers asked sent this (-1: none of them). */
static int which_server(const struct sockaddr_in *from, const struct sockaddr_in *servers, int count)
{
	for (int i = 0; i < count; i++)
		if (from->sin_family == AF_INET && from->sin_port == servers[i].sin_port &&
		    from->sin_addr.s_addr == servers[i].sin_addr.s_addr) return i;
	return -1;
}

#define DNS_READS 8   /* datagrams read per pass: a flood of strangers' packets still meets the stop check and the nap */
/* One question, asked again every second (alternating servers; at once of the other server when one answers with a
 * failure), answered or given up within BB_DNS_GIVE_UP_MS. Every pass checks stop and naps 10 ms. */
BB_MENU_CODE static bb_dns_result ask(const char *host, uint32_t *addr, uint32_t *ttl, bb_dns_stop stop, void *ctx)
{
	if (stop && stop(ctx)) return BB_DNS_STOPPED;
	struct sockaddr_in servers[2];
	int count = dns_servers(servers);
	if (!count) return BB_DNS_FAILED;
	uint8_t q[DNS_PACKET], r[DNS_PACKET];
	uint16_t id = next_id();
	memset(q, 0, 12);
	q[0] = (uint8_t)(id >> 8); q[1] = (uint8_t)id; q[2] = 1; q[5] = 1;   /* recursion desired, one question */
	size_t len = put_name(q + 12, sizeof(q) - 12 - 4, host);
	if (!len) return BB_DNS_FAILED;
	len += 12;
	q[len++] = 0; q[len++] = 1; q[len++] = 0; q[len++] = 1;   /* type A, class IN */
	int fd = socket(AF_INET, SOCK_DGRAM, 0);
	if (fd < 0) return BB_DNS_FAILED;
	bb_dns_result result = BB_DNS_FAILED;
	int flags = fcntl(fd, F_GETFL, 0);
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) goto done;
	uint64_t start = dns_now(), sent = 0;
	unsigned all = (1u << count) - 1, unusable = 0;
	int next = 0;
	bool send_now = true;
	for (;;) {
		if (stop && stop(ctx)) {result = BB_DNS_STOPPED; break;}
		uint64_t now = dns_now();
		if (now - start >= BB_DNS_GIVE_UP_MS) break;
		if (send_now || now - sent >= DNS_RESEND_MS) {
			if (unusable & (1u << next)) next = (next + 1) % count;
			const struct sockaddr_in *to = &servers[next];
			send_now = sendto(fd, q, len, 0, (const struct sockaddr *)to, sizeof(*to)) < 0 &&
			           errno != EAGAIN && errno != EWOULDBLOCK;
			if (send_now && (unusable |= 1u << next) == all) break;
			next = (next + 1) % count;
			if (send_now) continue;   /* ask the other server after the next stop check */
			sent = now;
		}
		for (int reads = 0; reads < DNS_READS; reads++) {
			struct sockaddr_in from;
			socklen_t from_len = sizeof(from);
			memset(&from, 0, sizeof(from));
			ssize_t got = recvfrom(fd, r, sizeof(r), 0, (struct sockaddr *)&from, &from_len);
			if (got < 0 && errno != EAGAIN && errno != EWOULDBLOCK) goto done;
			if (got <= 0) break;
			int server = which_server(&from, servers, count);
			if (server < 0) continue;   /* not from a server we asked */
			bb_dns_result answer = read_answer(r, (size_t)got, id, host, addr, ttl);
			if (answer == DNS_NOT_OURS) continue;   /* a late answer to an earlier question, or a stranger's: read on */
			if (answer == BB_DNS_FAILED && (unusable |= 1u << server) != all) {send_now = true; continue;}   /* ask the other */
			result = answer;
			goto done;
		}
		dns_nap();
	}
done:
	close(fd);
	return result;
}

BB_MENU_CODE bb_dns_result bb_dns_lookup(const char *host, char ip[16], bb_dns_stop stop, void *ctx)
{
	if (!host || !ip) return BB_DNS_FAILED;
	ip[0] = 0;
	struct in_addr literal;
	if (inet_pton(AF_INET, host, &literal) == 1) {dotted(literal.s_addr, ip); return BB_DNS_OK;}
	uint32_t name = name_hash(host), now = (uint32_t)(dns_now() / 1000);
	lock();
	uint32_t epoch = kept_epoch;
	for (int i = 0; i < DNS_KEPT; i++)
		if (kept[i].name == name && now < kept[i].until) {uint32_t a = kept[i].addr; unlock(); dotted(a, ip); return BB_DNS_OK;}
	unlock();
	uint32_t addr = 0, ttl = 0;
	bb_dns_result result = ask(host, &addr, &ttl, stop, ctx);
	if (result != BB_DNS_OK) return result;
	dotted(addr, ip);
	ttl = ttl < DNS_KEEP_MIN_S ? DNS_KEEP_MIN_S : ttl > DNS_KEEP_MAX_S ? DNS_KEEP_MAX_S : ttl;
	lock();
	if (epoch != kept_epoch) {unlock(); return BB_DNS_OK;}   /* forgotten while asked (a wake, HOME): used once, not kept */
	dns_kept *slot = &kept[0];
	for (int i = 0; i < DNS_KEPT; i++) {
		if (kept[i].name == name) {slot = &kept[i]; break;}
		if (kept[i].until < slot->until) slot = &kept[i];   /* the oldest, or an empty one, is replaced */
	}
	*slot = (dns_kept){ name, addr, now + ttl };
	unlock();
	return BB_DNS_OK;
}

/* curl may never start a lookup of its own: every name this transfer may meet was handed to it. */
int bb_dns_refuse_lookup(void *resolver, void *unused, void *also_unused)
{
	(void)resolver; (void)unused; (void)also_unused;
	return 1;
}

/* "<host>:<port>:<address>" onto *list; false when it cannot be added. */
static bool add_entry(struct curl_slist **list, const char *host, unsigned port, const char *ip)
{
	char entry[DNS_NAME + 32];
	snprintf(entry, sizeof(entry), "%s:%u:%s", host, port, ip);
	struct curl_slist *next = curl_slist_append(*list, entry);
	if (next) *list = next;
	return next != NULL;
}

BB_MENU_CODE bool bb_dns_addresses(const char *url, const char *const *redirects, unsigned redirect_count,
                                   bb_dns_stop stop, void *ctx, struct curl_slist **list, bb_dns_result *result)
{
	if (!list || !result) return false;
	*list = NULL;
	*result = BB_DNS_FAILED;
	const char *at = url ? strstr(url, "://") : NULL;
	if (!at) return false;
	at += 3;
	size_t n = strcspn(at, ":/?#");
	char host[DNS_NAME], ip[16];
	if (!n || n >= sizeof(host) || memchr(at, '@', n)) return false;
	memcpy(host, at, n);
	host[n] = 0;
	unsigned port = strncmp(url, "https:", 6) ? 80 : 443;
	if (at[n] == ':') port = (unsigned)strtoul(at + n + 1, NULL, 10);
	if ((*result = bb_dns_lookup(host, ip, stop, ctx)) != BB_DNS_OK || !add_entry(list, host, port, ip)) goto fail;
	if (!redirects) redirect_count = 0;
	static const char *const github_cdns[] = { "release-assets.githubusercontent.com", "objects.githubusercontent.com" };
	if (!redirect_count && !strcasecmp(host, "github.com")) {redirects = github_cdns; redirect_count = 2;}
	for (unsigned i = 0; i < redirect_count; i++) {
		if (!redirects[i] || !strcasecmp(redirects[i], host)) continue;
		bb_dns_result other = bb_dns_lookup(redirects[i], ip, stop, ctx);
		if (other == BB_DNS_NOT_FOUND) continue;   /* a redirect there fails; nothing else does */
		if (other != BB_DNS_OK) {*result = other; goto fail;}
		if (!add_entry(list, redirects[i], 443, ip)) goto fail;
	}
	*result = BB_DNS_OK;
	return true;
fail:
	if (*result == BB_DNS_OK) *result = BB_DNS_FAILED;
	curl_slist_free_all(*list);
	*list = NULL;
	return false;
}

CURLcode bb_fetch_run(CURLM *multi, CURL *easy, bb_dns_stop stop, void *ctx, void (*checkpoint)(void))
{
	if (stop && stop(ctx)) return CURLE_ABORTED_BY_CALLBACK;
	if (curl_multi_add_handle(multi, easy) != CURLM_OK) return CURLE_FAILED_INIT;
	CURLcode result = CURLE_ABORTED_BY_CALLBACK;
	while (!stop || !stop(ctx)) {
		int running;
		if (curl_multi_perform(multi, &running) != CURLM_OK) {
			result = CURLE_RECV_ERROR;
			break;
		}
		if (!running) {
			int left;
			CURLMsg *msg = curl_multi_info_read(multi, &left);
			result = msg && msg->msg == CURLMSG_DONE && msg->easy_handle == easy
				? msg->data.result : CURLE_RECV_ERROR;
			break;
		}
		/* A blocking poll would hold the 3DS socket session used by other workers. */
		curl_multi_poll(multi, NULL, 0, 0, NULL);
		if (stop && stop(ctx)) break;
		if (checkpoint) checkpoint();
		dns_nap();
	}
	curl_multi_remove_handle(multi, easy);
	return result;
}
