/* Host test of the shared name lookup (app/services/bb_dns.c, included to reach its answer parser) against fake DNS
 * servers on this machine, and of the parser against hostile and random datagrams (run under ASan/UBSan). */
#include <assert.h>
#include <dirent.h>
#include <pthread.h>
#include "../../app/services/bb_dns.c"

#include "fake_dns.inc"
static uint64_t stop_at;
static bool stop_soon(void *unused) { (void)unused; return dns_now() >= stop_at; }

/* How late this machine runs things right now (ms): the worst oversleep of twenty 1 ms naps. The responsiveness checks below
 * (a stop honoured within a pass, a lookup given up in time) bound the library's own delay; they allow this on top, taken
 * right after the measurement, so parallel suites that starve this process do not read as a slow library. */
static uint64_t scheduling_slack(void)
{
	uint64_t worst = 0;
	for (int i = 0; i < 20; i++) {
		uint64_t t = dns_now();
		usleep(1000);
		uint64_t d = dns_now() - t;
		if (d > worst)
			worst = d;
	}
	return worst > 1 ? worst - 1 : 0;
}

/* A well-formed answer for "github.com" with id 0x1234, built by hand: question, then the records given. */
static size_t answer_for(uint8_t *m, const uint8_t *records, size_t records_len, unsigned count)
{
	static const uint8_t head[] = { 0x12, 0x34, 0x81, 0x80, 0, 1, 0, 0, 0, 0, 0, 0,
		6, 'g', 'i', 't', 'h', 'u', 'b', 3, 'c', 'o', 'm', 0, 0, 1, 0, 1 };
	memcpy(m, head, sizeof(head));
	m[7] = (uint8_t)count;
	memcpy(m + sizeof(head), records, records_len);
	return sizeof(head) + records_len;
}
static void parser_checks(void)
{
	uint8_t m[600];
	uint32_t addr, ttl;
	static const uint8_t a[] = { 0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4 };
	size_t n = answer_for(m, a, sizeof(a), 1);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) == BB_DNS_OK && addr == htonl(0x01020304) && ttl == 60);
	assert(read_answer(m, n, 0x1235, "github.com", &addr, &ttl) == DNS_NOT_OURS);   /* another id */
	assert(read_answer(m, n, 0x1234, "gitlab.com", &addr, &ttl) == DNS_NOT_OURS);   /* another question */
	for (size_t cut = 0; cut < n; cut++)   /* every truncation of the datagram */
		assert(read_answer(m, cut, 0x1234, "github.com", &addr, &ttl) != BB_DNS_OK);
	/* a pointer to itself, a pointer forwards, a pointer past the end: refused */
	static const uint8_t self[] = { 0xc0, 28, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4 };
	n = answer_for(m, self, sizeof(self), 1);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) != BB_DNS_OK);
	static const uint8_t ahead[] = { 0xc0, 40, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4 };
	n = answer_for(m, ahead, sizeof(ahead), 1);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) == BB_DNS_FAILED);
	static const uint8_t past[] = { 0xff, 0xff, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4 };
	n = answer_for(m, past, sizeof(past), 1);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) == BB_DNS_FAILED);
	/* a label longer than the datagram, a record longer than the datagram, more answers than there are */
	static const uint8_t label[] = { 60, 'x' };
	n = answer_for(m, label, sizeof(label), 1);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) == BB_DNS_FAILED);
	static const uint8_t longer[] = { 0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 40, 1, 2, 3, 4 };
	n = answer_for(m, longer, sizeof(longer), 1);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) == BB_DNS_FAILED);
	n = answer_for(m, a, sizeof(a), 9);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) == BB_DNS_OK);   /* the A comes first */
	/* an A record for another name, an AAAA record, an A of the wrong size: no IPv4 address for our name */
	static const uint8_t other[] = { 1, 'x', 0, 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4,
	                                 0xc0, 12, 0, 28, 0, 1, 0, 0, 0, 60, 0, 4, 1, 2, 3, 4,
	                                 0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 60, 0, 3, 1, 2, 3 };
	n = answer_for(m, other, sizeof(other), 3);
	assert(read_answer(m, n, 0x1234, "github.com", &addr, &ttl) == BB_DNS_NOT_FOUND);
	/* CNAME chains: 8 hops answered, 9 refused, a loop refused */
	for (int hops = 1; hops <= 10; hops++) {
		uint8_t rec[400];
		size_t at = 0;
		size_t names[12];
		names[0] = 12;   /* the question's name */
		for (int h = 0; h < hops; h++) {   /* <name h> CNAME h<letter>.example (a fresh name, written in full) */
			rec[at++] = 0xc0; rec[at++] = (uint8_t)names[h];
			uint8_t hd[] = { 0, 5, 0, 1, 0, 0, 0, 60, 0, 4 };
			memcpy(rec + at, hd, 10); at += 10;
			names[h + 1] = 28 + at;
			rec[at++] = 1; rec[at++] = (uint8_t)('a' + h); rec[at++] = 0xc0; rec[at++] = 12;   /* "<letter>.github.com" */
		}
		if (hops == 10) {   /* the last name points back at the first: a loop */
			rec[at++] = 0xc0; rec[at++] = (uint8_t)names[hops];
			uint8_t hd[] = { 0, 5, 0, 1, 0, 0, 0, 60, 0, 2, 0xc0, 12 };
			memcpy(rec + at, hd, sizeof(hd)); at += sizeof(hd);
		} else {
			rec[at++] = 0xc0; rec[at++] = (uint8_t)names[hops];
			uint8_t ad[] = { 0, 1, 0, 1, 0, 0, 0, 60, 0, 4, 198, 51, 100, 9 };
			memcpy(rec + at, ad, sizeof(ad)); at += sizeof(ad);
		}
		n = answer_for(m, rec, at, (unsigned)hops + 1);
		bb_dns_result got = read_answer(m, n, 0x1234, "github.com", &addr, &ttl);
		assert(hops <= DNS_HOPS ? got == BB_DNS_OK && addr == htonl(0xc6336409) : got == BB_DNS_FAILED);
	}
	/* random datagrams and random damage to a good one: never a read out of bounds, never a wrong address */
	srand(12345);
	for (int i = 0; i < 200000; i++) {
		n = answer_for(m, a, sizeof(a), 1);
		if (i & 1) { n = (size_t)(rand() % (int)sizeof(m)); for (size_t k = 0; k < n; k++) m[k] = (uint8_t)rand(); }
		else for (int k = 0; k < 1 + rand() % 4; k++) m[rand() % (int)n] = (uint8_t)rand();
		bb_dns_result got = read_answer(m, n, 0x1234, "github.com", &addr, &ttl);
		assert(got == BB_DNS_OK || got == BB_DNS_NOT_FOUND || got == BB_DNS_FAILED || got == DNS_NOT_OURS);
	}
}

/* Every entry point in every "not there" state: nothing set up yet, odd or missing arguments, no server, the kept
 * answers dropped (wake, HOME) while lookups run on other threads. The host crashes on a NULL or stale read where the
 * emulator may not. */
static fake_dns busy_server;
static unsigned forgets_done;
static void *forget_loop(void *unused)
{
	(void)unused;
	while (!__atomic_load_n(&busy_server.stop, __ATOMIC_ACQUIRE)) {bb_dns_forget(); __atomic_add_fetch(&forgets_done, 1, __ATOMIC_RELAXED); usleep(500);}
	return NULL;
}
static void *lookup_loop(void *name)
{
	char ip[16];
	for (int i = 0; i < 40; i++) {
		bb_dns_result got = bb_dns_lookup(name, ip, NULL, NULL);
		assert(got == BB_DNS_OK && !strcmp(ip, "192.0.2.7"));
	}
	return NULL;
}
static void *lookup_loop_once(void *unused)
{
	(void)unused;
	char ip[16];
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK);
	return NULL;
}
static void not_there_states(void)
{
	char ip[16];
	struct curl_slist *list = NULL;
	bb_dns_result why = BB_DNS_OK;
	/* Nothing set up: no servers, an empty table, nothing kept. */
	bb_dns_host_server_count = 0;
	bb_dns_forget(); bb_dns_forget();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_FAILED && !ip[0]);
	assert(!bb_dns_addresses("https://github.com/x", NULL, 0, NULL, NULL, &list, &why) && !list && why == BB_DNS_FAILED);
	/* Missing arguments: refused, nothing read or written past them. */
	assert(bb_dns_lookup(NULL, ip, NULL, NULL) == BB_DNS_FAILED);
	assert(bb_dns_lookup("github.com", NULL, NULL, NULL) == BB_DNS_FAILED);
	assert(!bb_dns_addresses(NULL, NULL, 0, NULL, NULL, &list, &why) && !list);
	assert(!bb_dns_addresses("https://github.com/x", NULL, 0, NULL, NULL, NULL, &why));
	assert(!bb_dns_addresses("https://github.com/x", NULL, 0, NULL, NULL, &list, NULL));
	list = (struct curl_slist *)1;
	why = BB_DNS_OK;
	assert(!bb_dns_curl(NULL, "https://github.com/x", NULL, 0, NULL, NULL, &list, &why) && !list && why == BB_DNS_FAILED);
	bb_dns_curl_done(NULL, NULL, CURLE_OK);
	bb_dns_curl_done(NULL, NULL, CURLE_COULDNT_CONNECT);
	/* Names a question cannot carry: empty, a trailing dot, an empty label, too long: no question is sent. */
	fake_dns f;
	dns_start(&f, ANSWER); dns_use(&f, NULL);
	char longname[300];
	memset(longname, 'a', sizeof(longname) - 1); longname[sizeof(longname) - 1] = 0;
	static const char *const odd[] = { "", ".", "github.com.", "a..b", "-" };
	for (unsigned i = 0; i < sizeof(odd) / sizeof(*odd); i++)
		assert(bb_dns_lookup(odd[i], ip, NULL, NULL) == (i == 4 ? BB_DNS_OK : BB_DNS_FAILED));
	assert(bb_dns_lookup(longname, ip, NULL, NULL) == BB_DNS_FAILED);
	assert(f.questions == 1);   /* only "-" (a legal label) was asked */
	/* Redirect lists that are missing or hold a missing entry. */
	static const char *const holes[] = { NULL, "release-assets.githubusercontent.com" };
	assert(bb_dns_addresses("https://example.org/x", NULL, 3, NULL, NULL, &list, &why) && list && !list->next);
	curl_slist_free_all(list);
	assert(bb_dns_addresses("https://example.org/x", holes, 2, NULL, NULL, &list, &why) && list->next && !list->next->next);
	curl_slist_free_all(list);
	dns_finish(&f);
	/* The kept answers dropped (wake, return from HOME) again and again while four threads look up. */
	dns_start(&busy_server, ANSWER); dns_use(&busy_server, NULL);
	pthread_t forgetter, lookers[4];
	assert(!pthread_create(&forgetter, NULL, forget_loop, NULL));
	static const char *const names[4] = { "github.com", "objects.githubusercontent.com", "release-assets.githubusercontent.com", "github.com" };
	for (int i = 0; i < 4; i++) assert(!pthread_create(&lookers[i], NULL, lookup_loop, (void *)names[i]));
	for (int i = 0; i < 4; i++) pthread_join(lookers[i], NULL);
	dns_finish(&busy_server);
	pthread_join(forgetter, NULL);
	assert(forgets_done > 0);
	bb_dns_forget();
	/* An answer asked for before a forget is used once and not kept (it may be from the network left behind). */
	fake_dns slow;
	dns_start(&slow, DROP_FIRST); dns_use(&slow, NULL);   /* answers the second question, a second later */
	pthread_t looker;
	assert(!pthread_create(&looker, NULL, lookup_loop_once, NULL));
	usleep(300000);
	bb_dns_forget();
	pthread_join(looker, NULL);
	for (int i = 0; i < DNS_KEPT; i++) assert(!kept[i].name);
	dns_finish(&slow);
	/* The same server listed twice is asked once per resend, and one unreachable plus one failing server fail at once. */
	dns_start(&slow, SERVER_FAILURE);
	bb_dns_host_servers[0] = slow.at; bb_dns_host_servers[1] = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(53),
		.sin_addr.s_addr = htonl(INADDR_BROADCAST) };
	bb_dns_host_server_count = 2; bb_dns_forget();
	uint64_t t0 = dns_now();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_FAILED);
	uint64_t elapsed = dns_now() - t0;
	assert(elapsed < 500 + scheduling_slack());
	dns_finish(&slow);
	puts("bb_dns not-there states: nothing set up, missing arguments, unaskable names, holes in redirect lists, answers "
	     "dropped while four threads look up: PASS");
}

int main(void)
{
	char ip[16];
	int fds = open_fds();
	not_there_states();
	parser_checks();
	/* A numeric address needs no server; no server: failed at once. */
	dns_use(NULL, NULL);
	assert(bb_dns_lookup("127.0.0.1", ip, NULL, NULL) == BB_DNS_OK && !strcmp(ip, "127.0.0.1"));
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_FAILED);
	fake_dns f, g;
	/* An answer; the second lookup is served from the kept answers (no second question). */
	dns_start(&f, ANSWER); dns_use(&f, NULL);
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && !strcmp(ip, "192.0.2.7") && f.questions == 1);
	assert(bb_dns_lookup("GitHub.com", ip, NULL, NULL) == BB_DNS_OK && f.questions == 1);
	bb_dns_forget();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && f.questions == 2);
	/* the kept time is clamped: a 120 s answer is kept 120 s, never past an hour, never under 30 s */
	assert(kept[0].until - (uint32_t)(dns_now() / 1000) <= 120);
	/* the time to live is clamped to 30 s .. 1 h */
	uint32_t now_s = (uint32_t)(dns_now() / 1000);
	fake_ttl = 0; bb_dns_forget();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && kept[0].until - now_s >= 29 && kept[0].until - now_s <= 31);
	fake_ttl = 99999; bb_dns_forget();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && kept[0].until - now_s >= 3599 && kept[0].until - now_s <= 3601);
	fake_ttl = 120;
	/* seven names in six slots: the one that expires first goes; the others are still kept */
	bb_dns_forget();
	char names[7][24];
	for (int i = 0; i < 7; i++) {
		snprintf(names[i], sizeof(names[i]), "host%d.example", i);
		fake_ttl = 100 + (uint32_t)i * 10;   /* host0 expires first */
		assert(bb_dns_lookup(names[i], ip, NULL, NULL) == BB_DNS_OK);
	}
	fake_ttl = 120;
	int asked = f.questions;
	for (int i = 1; i < 7; i++) assert(bb_dns_lookup(names[i], ip, NULL, NULL) == BB_DNS_OK);
	assert(f.questions == asked);   /* all kept */
	assert(bb_dns_lookup(names[0], ip, NULL, NULL) == BB_DNS_OK && f.questions == asked + 1);   /* evicted: asked again */
	dns_finish(&f);
	static const struct { int mode; bb_dns_result want; } cases[] = {
		{ CHAIN, BB_DNS_OK }, { NO_NAME, BB_DNS_NOT_FOUND }, { NO_V4, BB_DNS_NOT_FOUND },
		{ WRONG_ID_FIRST, BB_DNS_OK }, { SPOOFED_FIRST, BB_DNS_OK }, { TRUNCATED, BB_DNS_FAILED },
	};
	for (unsigned i = 0; i < sizeof(cases) / sizeof(*cases); i++) {
		dns_start(&f, cases[i].mode); dns_use(&f, NULL);
		bb_dns_result got = bb_dns_lookup("release-assets.githubusercontent.com", ip, NULL, NULL);
		assert(got == cases[i].want && (got != BB_DNS_OK || !strcmp(ip, "192.0.2.7")));   /* never the forged 192.0.2.66 */
		dns_finish(&f);
	}
	/* An answer to another question is not ours: the lookup waits on and gives up. */
	dns_start(&f, WRONG_QUESTION); dns_use(&f, NULL);
	stop_at = dns_now() + 300;
	assert(bb_dns_lookup("github.com", ip, stop_soon, NULL) == BB_DNS_STOPPED);
	dns_finish(&f);
	/* A lost question is asked again after a second; a silent first server: the second one answers. */
	dns_start(&f, DROP_FIRST); dns_use(&f, NULL);
	uint64_t t = dns_now();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && f.questions == 2 && dns_now() - t >= 900);
	dns_finish(&f);
	dns_start(&f, SILENT); dns_start(&g, ANSWER); dns_use(&f, &g);
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && f.questions == 1 && g.questions == 1);
	dns_finish(&g);
	/* A first server that answers with a failure: the second is asked at once (well before the 1 s resend). */
	fake_dns h;
	dns_start(&h, SERVER_FAILURE); dns_start(&g, ANSWER); dns_use(&h, &g);
	t = dns_now();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && h.questions == 1 && g.questions == 1);
	uint64_t elapsed = dns_now() - t;
	assert(elapsed < 500 + scheduling_slack());
	dns_use(&h, NULL);   /* the only server fails: failed at once */
	t = dns_now();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_FAILED);
	elapsed = dns_now() - t;
	assert(elapsed < 500 + scheduling_slack());
	dns_finish(&g); dns_finish(&h);
	/* No server can be reached (the question cannot even be sent): failed at once, not after 4 s. */
	bb_dns_host_server_count = 1;
	bb_dns_host_servers[0] = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons(53), .sin_addr.s_addr = htonl(INADDR_BROADCAST) };
	bb_dns_forget();
	t = dns_now();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_FAILED);
	elapsed = dns_now() - t;
	assert(elapsed < 500 + scheduling_slack());
	/* If the first send fails, ask the second server before the normal resend interval. */
	dns_start(&g, ANSWER);
	bb_dns_host_servers[1] = g.at;
	bb_dns_host_server_count = 2;
	t = dns_now();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_OK && g.questions == 1);
	elapsed = dns_now() - t;
	assert(elapsed < 500 + scheduling_slack());
	dns_finish(&g);
	/* A flood of strangers' packets: the stop is still honoured within a pass (a few ms), not after 4 s. */
	dns_start(&h, FLOOD); dns_use(&h, NULL);
	stop_at = dns_now() + 200;
	assert(bb_dns_lookup("github.com", ip, stop_soon, NULL) == BB_DNS_STOPPED);
	uint64_t flood_late = dns_now() - stop_at;
	assert(flood_late <= 150 + scheduling_slack());
	dns_finish(&h);
	/* A stop asked before the lookup: no question is sent at all. */
	dns_start(&h, ANSWER); dns_use(&h, NULL);
	stop_at = 0;
	assert(bb_dns_lookup("github.com", ip, stop_soon, NULL) == BB_DNS_STOPPED && h.questions == 0);
	dns_finish(&h);
	/* Silent servers (a dead network): a stop is honoured within one 10 ms poll; without one, given up in time. */
	dns_use(&f, NULL);
	stop_at = dns_now() + 300;
	assert(bb_dns_lookup("github.com", ip, stop_soon, NULL) == BB_DNS_STOPPED);
	uint64_t late = dns_now() - stop_at;
	assert(late <= 150 + scheduling_slack());
	t = dns_now();
	assert(bb_dns_lookup("github.com", ip, NULL, NULL) == BB_DNS_FAILED);
	uint64_t gave_up = dns_now() - t;
	assert(gave_up >= BB_DNS_GIVE_UP_MS - 50 && gave_up <= BB_DNS_GIVE_UP_MS + 200 + scheduling_slack());
	/* bb_dns_curl fails closed: the request's host must resolve, and then curl may not look up anything itself. */
	CURL *c = curl_easy_init();   /* the inline hand-over in bb_dns.h, as the callers use it */
	struct curl_slist *list = (struct curl_slist *)1;
	bb_dns_result why;
	stop_at = dns_now() + 50;
	assert(!bb_dns_curl(c, "https://github.com/x", NULL, 0, stop_soon, NULL, &list, &why) && !list && why == BB_DNS_STOPPED);
	dns_finish(&f);
	dns_start(&f, ANSWER); dns_use(&f, NULL);
	static const char *const redirects[] = { "release-assets.githubusercontent.com", "github.com" };
	assert(bb_dns_curl(c, "https://github.com/x", redirects, 2, NULL, NULL, &list, &why) && why == BB_DNS_OK);
	assert(!strcmp(list->data, "github.com:443:192.0.2.7") && !strcmp(list->next->data, "release-assets.githubusercontent.com:443:192.0.2.7") &&
	       !list->next->next);
	curl_slist_free_all(list);
	assert(bb_dns_curl(c, "http://127.0.0.1:8080/x", NULL, 0, NULL, NULL, &list, &why) && !strcmp(list->data, "127.0.0.1:8080:127.0.0.1"));
	curl_slist_free_all(list);
	assert(!bb_dns_curl(c, "https://user@github.com/x", NULL, 0, NULL, NULL, &list, &why) && !list);
	assert(bb_dns_refuse_lookup(NULL, NULL, NULL) == 1);
	dns_finish(&f);
	dns_start(&f, MISSING_NAMES); dns_use(&f, NULL);   /* a redirect host that does not exist is left out */
	static const char *const some_missing[] = { "missing.example", "release-assets.githubusercontent.com" };
	assert(bb_dns_curl(c, "https://github.com/x", some_missing, 2, NULL, NULL, &list, &why) && why == BB_DNS_OK);
	assert(!strcmp(list->data, "github.com:443:192.0.2.7") && !strcmp(list->next->data, "release-assets.githubusercontent.com:443:192.0.2.7") &&
	       !list->next->next);
	bb_dns_curl_done(c, list, CURLE_OK);
	assert(kept[0].name);   /* kept after a good transfer */
	assert(bb_dns_curl(c, "https://github.com/x", NULL, 0, NULL, NULL, &list, &why));   /* github.com: its two CDNs by default */
	assert(list->next && list->next->next && !list->next->next->next);
	bb_dns_curl_done(c, list, CURLE_PEER_FAILED_VERIFICATION);   /* a TLS failure: an address may be a portal's: forgotten */
	for (int i = 0; i < DNS_KEPT; i++) assert(!kept[i].name);
	dns_finish(&f);
	dns_start(&f, NO_NAME); dns_use(&f, NULL);   /* the request's host must exist */
	assert(!bb_dns_curl(c, "https://github.com/x", NULL, 0, NULL, NULL, &list, &why) && why == BB_DNS_NOT_FOUND);
	dns_finish(&f);
	curl_easy_cleanup(c);
	/* Names too long for a label, or empty labels: refused without a question. Every socket was closed. */
	assert(bb_dns_lookup("a..b", ip, NULL, NULL) == BB_DNS_FAILED);
	assert(open_fds() == fds);
	printf("bb_dns: parser (truncations, pointer loops, CNAME hops, 200000 damaged datagrams), answer, kept answer, chain, "
	       "no such name, no IPv4, stranger's and forged answers, truncated, another question, resend, second server, "
	       "stop %llu ms after it was asked (%llu ms in a flood), gave up after %llu ms, failover, unreachable server, TTL clamp, "
	       "eviction, fail-closed curl hand-over, forget on TLS failure, sockets closed: PASS\n",
	       (unsigned long long)late, (unsigned long long)flood_late, (unsigned long long)gave_up);
	return 0;
}
