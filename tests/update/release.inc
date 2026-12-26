/* Same production translation unit without BB_UPDATE_DEV_URL, real local TLS. */
#include <sys/socket.h>
#include <netinet/in.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <time.h>
#include "fake_dns.inc"
static fake_dns release_dns;
/* The three update origins go to the fixture by name ("fixture.test", in production's resolve list): curl's lookup
 * hook stays the refusing one, so any other host a redirect names is refused before a connection. */
static void route_origins(unsigned port)
{
 static const char *const origins[]={"github.com","objects.githubusercontent.com","release-assets.githubusercontent.com"};
 curl_slist_free_all(discovery_connect);discovery_connect=NULL;
 for(unsigned i=0;i<3;i++){char r[128];snprintf(r,sizeof(r),"%s:443:fixture.test:%u",origins[i],port);discovery_connect=curl_slist_append(discovery_connect,r);assert(discovery_connect);}
}
static u64 wall_ms(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (u64)t.tv_sec*1000+(u64)(t.tv_nsec/1000000);}
typedef struct {
 const char *url;
 bool ok;
 size_t size;
 long code;
 unsigned done;
} fetch_trial;

static void *fetch_worker(void *arg)
{
 fetch_trial *trial=arg;
 char body[4096];
 trial->ok=update_memory_fetch(trial->url,body,sizeof(body),&trial->size,&trial->code);
 __atomic_store_n(&trial->done,1,__ATOMIC_RELEASE);
 return NULL;
}

static pthread_t start_fetch(fetch_trial *trial)
{
 update_net_busy=0;update_net_abort=0;
 pthread_t worker;assert(!pthread_create(&worker,NULL,fetch_worker,trial));
 for(u64 t=wall_ms();!bb_update_net_busy() && wall_ms()-t<2000;)usleep(1000);
 assert(bb_update_net_busy());
 return worker;
}

static void finish_fetch(pthread_t worker,fetch_trial *trial,u64 since,unsigned max_ms)
{
 while(!__atomic_load_n(&trial->done,__ATOMIC_ACQUIRE) && wall_ms()-since<max_ms)usleep(1000);
 assert(__atomic_load_n(&trial->done,__ATOMIC_ACQUIRE));
 pthread_join(worker,NULL);
 assert(!trial->ok && !bb_update_net_busy());
}

static int listen_local(struct sockaddr_in *address,int backlog)
{
 int fd=socket(AF_INET,SOCK_STREAM,0);
 *address=(struct sockaddr_in){.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
 socklen_t len=sizeof(*address);
 assert(fd>=0 && !bind(fd,(struct sockaddr *)address,len) && !listen(fd,backlog) &&
        !getsockname(fd,(struct sockaddr *)address,&len));
 return fd;
}

static int stop_bound_test(const char *port)
{
 /* DNS receives the question but never answers. Simulate a launch's frame-by-frame stop. */
 alarm(20);
 int fds=open_fds();fake_dns dead;dns_start(&dead,SILENT);dns_use(&dead,NULL);
 fetch_trial trial={.url=RELEASE_API};
 pthread_t worker=start_fetch(&trial);
 for(u64 t=wall_ms();!__atomic_load_n(&dead.questions,__ATOMIC_ACQUIRE) && wall_ms()-t<2000;)usleep(1000);
 assert(__atomic_load_n(&dead.questions,__ATOMIC_ACQUIRE)==1);
 u64 asked=wall_ms();
 while(!bb_update_net_stop() && wall_ms()-asked<150)usleep(1000);
 finish_fetch(worker,&trial,asked,150);
 dns_finish(&dead);assert(open_fds()==fds);
 printf("dead DNS: launch stop observed in %llu ms, no open socket\n",(unsigned long long)(wall_ms()-asked));

 /* Fill the TCP listen queue, leaving subsequent SYNs unanswered on loopback.
  * The probe verifies the setup really stalls before involving curl. */
 dns_use(&release_dns,NULL);
 struct sockaddr_in address;
 int hole=listen_local(&address,0);
 int queued=socket(AF_INET,SOCK_STREAM,0), probe=socket(AF_INET,SOCK_STREAM,0);
 assert(queued>=0 && probe>=0);
 assert(!connect(queued,(struct sockaddr *)&address,sizeof(address)));
 assert(!fcntl(probe,F_SETFL,O_NONBLOCK));
 assert(connect(probe,(struct sockaddr *)&address,sizeof(address))==-1 && errno==EINPROGRESS);
 struct pollfd pending={.fd=probe,.events=POLLOUT};
 assert(poll(&pending,1,100)==0);
 close(probe);
 route_origins(ntohs(address.sin_port));
 fixture_connect_ms=400;
 fixture_total_ms=2000;
 trial=(fetch_trial){.url=RELEASE_API};
 asked=wall_ms();worker=start_fetch(&trial);
 finish_fetch(worker,&trial,asked,1500);
 assert(wall_ms()-asked>=350 && !trial.code && !trial.size);
 printf("stalled TCP connect: deadline observed in %llu ms\n",(unsigned long long)(wall_ms()-asked));
 close(queued);close(hole);

 /* The peer receives our TCP connection but never answers TLS. Exit must cancel
  * before the much longer transport timeout, even while GPU rights still hold. */
 fixture_connect_ms=fixture_total_ms=0;
 hole=listen_local(&address,4);
 route_origins(ntohs(address.sin_port));
 trial=(fetch_trial){.url=RELEASE_API};
 worker=start_fetch(&trial);
 pending=(struct pollfd){.fd=hole,.events=POLLIN};
 assert(poll(&pending,1,2000)==1);
 int peer=accept(hole,NULL,NULL);assert(peer>=0);
 asked=wall_ms();
 update_apt(APTHOOK_ONEXIT,NULL);
 finish_fetch(worker,&trial,asked,150);
 assert(!trial.code && bb_update_shutdown_timeout(UPDATE_NS(1)));
 printf("silent TLS: exit stop observed in %llu ms\n",(unsigned long long)(wall_ms()-asked));
 close(peer);close(hole);

 /* Receive part of a real HTTPS response. With no cancellation, the total
  * request timeout stops it. Sleep must stop the same transfer early. */
 route_origins((unsigned)atoi(port));
 fixture_total_ms=700;
 trial=(fetch_trial){.url="https://github.com/stalled-body"};
 asked=wall_ms();worker=start_fetch(&trial);
 finish_fetch(worker,&trial,asked,2000);
 assert(wall_ms()-asked>=650 && trial.code==200 && trial.size==1);
 printf("stalled body: deadline observed in %llu ms after one byte\n",(unsigned long long)(wall_ms()-asked));
 fixture_total_ms=0;

 trial=(fetch_trial){.url="https://github.com/stalled-body"};
 __atomic_store_n(&fixture_body_seen,0,__ATOMIC_RELEASE);
 worker=start_fetch(&trial);
 for(u64 t=wall_ms();!__atomic_load_n(&fixture_body_seen,__ATOMIC_ACQUIRE) && wall_ms()-t<2000;)usleep(1000);
 assert(__atomic_load_n(&fixture_body_seen,__ATOMIC_ACQUIRE));
 asked=wall_ms();
 update_apt(APTHOOK_ONSLEEP,NULL);
 finish_fetch(worker,&trial,asked,150);
 assert(trial.code==200 && trial.size==1);
 printf("stalled body: sleep stop observed in %llu ms\n",(unsigned long long)(wall_ms()-asked));

 /* A normal check still works afterward. If DNS is absent, nothing reaches curl. */
 update_apt(APTHOOK_ONWAKEUP,NULL);
 update_net_busy=0;update_net_abort=0;
 size_t size=0;long code=0;char manifest[4096];
 assert(update_memory_fetch("https://github.com/update.json",manifest,sizeof(manifest),&size,&code));
 assert(code==200 && size>0 && strstr(transport_resolve,"github.com:443:") && strstr(transport_resolve,"release-assets.githubusercontent.com:443:"));
 unsigned before=release_requests;
 fixture_refuse_proxy_option=true;
 assert(!update_memory_fetch("https://github.com/update.json",manifest,sizeof(manifest),&size,&code) && code==0 && release_requests==before);
 fixture_refuse_proxy_option=false;transport_options=0;
 dns_use(NULL,NULL);
 assert(!update_memory_fetch("https://github.com/update.json",manifest,sizeof(manifest),&size,&code) && code==0 && release_requests==before);
 curl_slist_free_all(discovery_connect);discovery_connect=NULL;update_network_close();
 dns_finish(&release_dns);
 alarm(0);
 puts("PASS: dead DNS, stalled TCP and body deadlines, sleep and exit cancellation, recovery and fail-closed transport");
 return 0;
}
static int release_transport_test(int argc,char **argv)
{
 assert(argc==4);   /* trusted fixture, an untrusted CA, a trusted certificate for another name */
 dns_start(&release_dns,ANSWER);dns_use(&release_dns,NULL);
 /* TLS verification is unchanged under CURLOPT_RESOLVE: github.com served by an untrusted CA, then by a trusted
  * certificate for another name: each check reaches the handshake and fails it (status 14: a TLS verification failure). */
 for(int bad=2;bad<=3;bad++){
  route_origins((unsigned)atoi(argv[bad]));update_status=0;update_machine.state=BB_UPDATE_IDLE;update_net_busy=0;update_net_abort=0;
  update_discover_job(NULL);
  assert(update_status==14 && update_machine.state==BB_UPDATE_IDLE);
 }
 update_status=0;update_check_failures=0;
 route_origins((unsigned)atoi(argv[1]));
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(APP_SD_ROOT,0700);mkdir(UPDATE_ROOT,0700);
 const char *good[]={"https://github.com/asset","https://objects.githubusercontent.com/asset?token=x","https://release-assets.githubusercontent.com/asset?token=x"};
 for(unsigned i=0;i<3;i++)assert(update_transport_url(good[i]));
 const char *bad[]={NULL,"http://github.com/asset","https://github.com.evil/asset","https://github.com@foreign.test/asset","https://foreign.test/asset","https://github.com:443/asset","https://github.com\\@foreign.test/asset","https://sub.github.com/asset"};
 for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(!update_transport_url(bad[i]));
 /* Discovery always starts at the fixed URL. Server advances through trusted
  * CDN, foreign HTTPS, downgrade, redirect loop, bad hostname and bad CA. Foreign hosts are never looked up or
  * contacted (curl's lookup hook refuses them); the final-URL check stays behind it. */
 update_discover_job(NULL);
 assert(!strcmp(transport_request,"https://github.com/BreadChaser/BreadBox/releases/download/v1/whatsnew.txt") && update_status==2 && update_machine.state==BB_UPDATE_DOWNLOAD);
 assert(update_notes && update_notes->count==2 && !strcmp(update_notes->lines[0],"Faster saves"));
 update_notes_clear();
 for(unsigned i=0;i<5;i++){
  update_machine.state=BB_UPDATE_IDLE;update_discover_job(NULL);
  assert(!strcmp(transport_request,RELEASE_API) && update_status!=2 && update_machine.state==BB_UPDATE_IDLE && !starts);
 }
 /* A trusted redirect chain is reusable for ranged CIA chunks. Foreign finals
  * fail (refused before a connection), and must never enter the CDN cache. */
 char bytes[128];const char *source="https://github.com/BreadChaser/BreadBox/releases/download/v1/BreadBox.cia";
 for(unsigned i=0;i<4;i++){
  long code=0;sink s={.file=tmpfile(),.limit=sizeof(bytes)};assert(s.file);
  bool ok=update_fetch(source,&s,"0-31",&code);fclose(s.file);
  if(i==0){assert(ok && code==206 && s.used==32);assert(!strcmp(update_asset_url,"https://release-assets.githubusercontent.com/asset"));}
  if(i==1){assert(ok && code==206 && s.used==32);assert(!strcmp(transport_request,"https://release-assets.githubusercontent.com/asset"));update_asset_url[0]=0;}
  if(i==2){assert(!ok && !s.used && !update_asset_url[0]);}   /* a redirect to a foreign host: refused before any connection */
  if(i==3){assert(!ok && !update_asset_url[0]);}
 }
 /* Reject a foreign cached CDN URL before configuring or sending a request. */
 strcpy(update_asset_source,source);strcpy(update_asset_url,"https://foreign.test/asset");
 sink cached={.file=tmpfile(),.limit=sizeof(bytes)};long code=0;assert(cached.file);
 assert(!update_fetch(source,&cached,"0-31",&code) && !cached.used && !update_asset_url[0] && !transport_options);fclose(cached.file);
 curl_slist_free_all(discovery_connect);discovery_connect=NULL;update_network_close();
 puts("PASS: release HTTPS/TLS/CA/discovery options, trusted CDN redirects/cache/Range, foreign hosts refused before a connection, HTTP downgrade, redirect limit, untrusted CA and host-name mismatch refused in the handshake");
 return stop_bound_test(argv[1]);
}
