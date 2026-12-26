// The upload harness supplies the actual path, publication and busy checks.
#include <arpa/inet.h>
#include "mbedtls/sha256.h"
typedef uint32_t u32;
typedef int Result;
typedef int httpcContext;
#define R_FAILED(x) ((x)<0)
#define R_SUCCEEDED(x) ((x)>=0)
#define HTTPC_METHOD_GET 0
#define HTTPC_RESULTCODE_DOWNLOADPENDING (-2)
#define BB_MENU_CODE
static u32 length, start, received, fail_at;
static bool bad_length, stalled, full, slow;
static int mock_peer(int fd, struct sockaddr *a, socklen_t *len) {
    struct sockaddr_in *p=(void *)a;
    p->sin_family=AF_INET;
    p->sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    return 0;
}
#define getpeername mock_peer
static int httpcInit(unsigned n) { start=received=0;return 0; }
static void httpcExit(void) {}
static int httpcOpenContext(int *c,int m,const char *url,int proxy) { return 0; }
static void httpcCloseContext(int *c) {}
static void httpcCancelConnection(int *c) {}
static int httpcAddRequestHeaderField(int *c,const char *name,const char *value) {
    assert(!strcmp(name,"Range"));
    assert(sscanf(value,"bytes=%u-",&start)==1);
    return 0;
}
static int httpcBeginRequest(int *c) { return 0; }
static int httpcGetResponseStatusCodeTimeout(int *c,u32 *code,u64 ns) {
    *code=start?206:200;return 0;
}
static int httpcGetResponseHeader(int *c,const char *name,char *out,size_t n) {
    if (!strcmp(name,"Content-Length")) snprintf(out,n,"%u",length-start+bad_length);
    else snprintf(out,n,"bytes %u-%u/%u",start,length-1,length);
    return 0;
}
static int httpcGetDownloadSizeState(int *c,u32 *done,u32 *total) {
    *done=received;return 0;
}
static int httpcReceiveDataTimeout(int *c,u8 *buf,u32 n,u64 ns) {
    assert(ns==15000000000ULL && n<=65536 && received+start+n<=length);
    if (stalled || (fail_at && received>=fail_at)) return -1;
    memset(buf,0,n);
    received+=n;
    return received+start==length ? 0 : HTTPC_RESULTCODE_DOWNLOADPENDING;
}
static size_t mock_write(const void *buf,size_t size,size_t n,FILE *out) {
    if (slow) usleep(5000);
    if (full) { errno=ENOSPC;return 0; }
    return fwrite(buf,size,n,out);
}
#define fwrite mock_write
#include "devpull.h"
#undef fwrite
static void pull_tests(void) {
    const char *cmd="http://127.0.0.1:1234/a sdmc:/roms/disc one 67108864 "
                    "3b6a07d0d404fab4e23b6d34bc6696a6a312dd92821332385e5af7c01c421351";
    length=67108864;
    assert(!pull_peer(1,"https://127.0.0.1:80/a"));
    assert(!pull_peer(1,"http://127.0.0.2:80/a"));
    assert(!pull_peer(1,"http://127.0.0.1:80@other/a"));
    bad_length=true;pull_game(1,cmd);assert(strstr(response,"error") && !received);
    bad_length=false;stalled=true;pull_game(1,cmd);assert(strstr(response,"error"));
    stalled=false;full=true;pull_game(1,cmd);assert(strstr(response,"error"));
    full=false;slow=true;fail_at=131072;pull_game(1,cmd);
    assert(strstr(response,"error") && received==fail_at && access("sdmc:/roms/disc one",F_OK));
    slow=false;fail_at=0;pull_game(1,cmd);
    assert(start==131072 && strstr(response,"sha256") && !access("sdmc:/roms/disc one",F_OK));
    length=3;
    pull_game(1,"http://127.0.0.1:1234/a sdmc:/roms/disc one 3 "
              "0000000000000000000000000000000000000000000000000000000000000000 overwrite");
    struct stat st;
    assert(strstr(response,"error") && !stat("sdmc:/roms/disc one",&st) && st.st_size==67108864);
    puts("pull: slow SD, stall, ENOSPC, disconnect, resume, length, hash and rollback PASS");
}
