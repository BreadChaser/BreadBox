// Name lookups for every curl transfer, without ever holding the socket service. A 3DS getaddrinfo() (and curl's
// lookup, which calls it: the devkitPro libcurl has no threaded resolver) is ONE synchronous request on the process's
// single socket-service session with no timeout (libctru soc_getaddrinfo.c): on a dead or captive network it cannot
// be stopped, and every other socket call (other downloads, socExit) queues behind it. Here one UDP question goes to
// the console's DNS server on a non-blocking socket, polled every 10 ms: each socket request returns at once, a stop
// is honoured within 10 ms, and nothing is left running.
#ifndef BB_DNS_H
#define BB_DNS_H
#include <stdbool.h>
#include <curl/curl.h>

typedef enum {
	BB_DNS_OK,          // ip holds the address (dotted)
	BB_DNS_NOT_FOUND,   // the name does not exist, or has no IPv4 address
	BB_DNS_FAILED,      // no DNS server, no answer in time, a truncated or damaged answer
	BB_DNS_STOPPED,     // stop(ctx) said so (at most 10 ms after it did)
} bb_dns_result;

#ifndef BB_DNS_GIVE_UP_MS
#define BB_DNS_GIVE_UP_MS 4000
#elif BB_DNS_GIVE_UP_MS != 4000 && defined(__3DS__) && !defined(BB_UPDATE_DEV_URL)
#error A non-default DNS deadline needs a development package with BB_UPDATE_DEV_URL
#endif
typedef bool (*bb_dns_stop)(void *ctx);   // polled every 10 ms; NULL: never stopped

// host: a name or a dotted IPv4 address (returned as is). Answers are kept for their time to live, clamped to
// 30 s .. 1 h, in a fixed table (no heap).
bb_dns_result bb_dns_lookup(const char *host, char ip[16], bb_dns_stop stop, void *ctx);
void bb_dns_forget(void);   // drop every kept answer (a connection to a kept address failed)

// Before a transfer of url on c: looks up url's host (it must resolve) and each of redirects (hosts a redirect may
// lead to; none given and url on github.com: GitHub's two download CDNs; one that does not exist is left out; one that
// cannot be asked fails), hands the addresses to curl
// (CURLOPT_RESOLVE, the list in *list: free it with curl_slist_free_all once the transfer is over) and forbids curl
// any lookup of its own (bb_dns_refuse_lookup). False: do not perform c (*result says why). Fail closed: there is no
// other path to a name.
bool bb_dns_addresses(const char *url, const char *const *redirects, unsigned redirect_count, bb_dns_stop stop,
                      void *ctx, struct curl_slist **list, bb_dns_result *result);
int bb_dns_refuse_lookup(void *resolver, void *unused, void *also_unused);   // curl's lookup hook: 1, always
// The transfer on c is over: curl lets go of the list and it is freed. A connection or TLS failure may come from a
// stale or captive-portal address: the kept answers are dropped and asked again next time.
static inline void bb_dns_curl_done(CURL *c, struct curl_slist *list, CURLcode rc)
{
	if (c) curl_easy_setopt(c, CURLOPT_RESOLVE, (struct curl_slist *)NULL);
	curl_slist_free_all(list);
	if (rc == CURLE_COULDNT_CONNECT || rc == CURLE_OPERATION_TIMEDOUT || rc == CURLE_SSL_CONNECT_ERROR ||
	    rc == CURLE_PEER_FAILED_VERIFICATION) bb_dns_forget();
}
static inline bool bb_dns_curl(CURL *c, const char *url, const char *const *redirects, unsigned redirect_count,
                               bb_dns_stop stop, void *ctx, struct curl_slist **list, bb_dns_result *result)
{
	if (!c) {
		if (list) *list = NULL;
		if (result) *result = BB_DNS_FAILED;
		return false;
	}
	if (!bb_dns_addresses(url, redirects, redirect_count, stop, ctx, list, result)) return false;
	/* If any option fails the caller must not attempt the transfer. A proxy name could block too. */
	if (curl_easy_setopt(c, CURLOPT_RESOLVER_START_FUNCTION, bb_dns_refuse_lookup) == CURLE_OK &&
	    curl_easy_setopt(c, CURLOPT_PROXY, "") == CURLE_OK &&
	    curl_easy_setopt(c, CURLOPT_RESOLVE, *list) == CURLE_OK) return true;
	curl_slist_free_all(*list);
	*list = NULL;
	*result = BB_DNS_FAILED;
	return false;
}

// Worker only, with an idle multi handle. Configure the easy handle first, including bb_dns_curl(),
// a positive connect timeout and total timeout, and a cancellable progress or write callback.
// stop and the optional checkpoint run on the worker. The easy handle is removed before returning.
CURLcode bb_fetch_run(CURLM *multi, CURL *easy, bb_dns_stop stop, void *ctx, void (*checkpoint)(void));

#endif
