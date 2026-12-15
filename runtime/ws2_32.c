/* WinSock IPv4 endpoints share the kernel network stack with Linux. */
#define WINSOCK_API_LINKAGE
#include <winsock2.h>
#include <ws2tcpip.h>
#include "nt_files.h"
#ifndef SIO_BASE_HANDLE
#define SIO_BSP_HANDLE _WSAIOR(IOC_WS2,27)
#define SIO_BSP_HANDLE_SELECT _WSAIOR(IOC_WS2,28)
#define SIO_BSP_HANDLE_POLL _WSAIOR(IOC_WS2,29)
#define SIO_BASE_HANDLE _WSAIOR(IOC_WS2,34)
#endif
#define EXPORT __declspec(dllexport)
__declspec(dllimport) intptr_t SfSocket(uintptr_t,const uintptr_t *);
__declspec(dllimport) LONG SfStats(SfNic *,ULONG_PTR);

static int error(int e) {
    switch (e) {
    case 9: return WSAENOTSOCK;
    case 11: case 115: return WSAEWOULDBLOCK;
    case 12: return WSAENOBUFS;
    case 13: return WSAEACCES;
    case 14: return WSAEFAULT;
    case 24: return WSAEMFILE;
    case 32: return WSAESHUTDOWN;
    case 90: return WSAEMSGSIZE;
    case 92: return WSAENOPROTOOPT;
    case 93: return WSAEPROTONOSUPPORT;
    case 97: return WSAEAFNOSUPPORT;
    case 98: return WSAEADDRINUSE;
    case 101: return WSAENETUNREACH;
    case 103: return WSAECONNABORTED;
    case 104: return WSAECONNRESET;
    case 107: return WSAENOTCONN;
    case 111: return WSAECONNREFUSED;
    default: return WSAEINVAL;
    }
}
static int fail(int e) { SetLastError(e); return SOCKET_ERROR; }
static intptr_t call(int op,uintptr_t *v) {
    intptr_t result=SfSocket(op,v);
    return result<0?fail(error(-result)):result;
}
#define CALL(n,a,b,c,d,e,f) call(n,(uintptr_t[]){(uintptr_t)(a),(uintptr_t)(b),(uintptr_t)(c),(uintptr_t)(d),(uintptr_t)(e),(uintptr_t)(f)})
EXPORT int WINAPI WSAStartup(WORD version,LPWSADATA data) {
    if (!data) return WSAEFAULT;
    if (!LOBYTE(version) || LOBYTE(version)>2) return WSAVERNOTSUPPORTED;
    *data=(WSADATA){.wVersion=version,.wHighVersion=0x202,.szDescription="SF Winsock IPv4",.szSystemStatus="Running"};
    return 0;
}
EXPORT int WINAPI WSACleanup(void) { return 0; }
EXPORT int WINAPI WSAGetLastError(void) { return GetLastError(); }
EXPORT void WINAPI WSASetLastError(int e) { SetLastError(e); }
EXPORT u_short WINAPI htons(u_short n) { return __builtin_bswap16(n); }
EXPORT u_short WINAPI ntohs(u_short n) { return htons(n); }
EXPORT u_long WINAPI htonl(u_long n) { return __builtin_bswap32(n); }
EXPORT u_long WINAPI ntohl(u_long n) { return htonl(n); }
EXPORT SOCKET WINAPI socket(int family,int type,int proto) {
    return CALL(41,family,type,proto,0,0,0);
}
EXPORT SOCKET WINAPI WSASocketW(int family,int type,int proto,LPWSAPROTOCOL_INFOW info,GROUP group,DWORD flags) {
    if (info || group || (flags&~(WSA_FLAG_OVERLAPPED|WSA_FLAG_NO_HANDLE_INHERIT))) return (SOCKET)fail(WSAEINVAL);
    return socket(family,type,proto);
}
EXPORT int WINAPI closesocket(SOCKET s) { return CALL(3,s,0,0,0,0,0); }
EXPORT int WINAPI bind(SOCKET s,const struct sockaddr *a,int n) { return CALL(49,s,a,n,0,0,0); }
EXPORT int WINAPI connect(SOCKET s,const struct sockaddr *a,int n) { return CALL(42,s,a,n,0,0,0); }
EXPORT int WINAPI listen(SOCKET s,int n) { return CALL(50,s,n,0,0,0,0); }
EXPORT SOCKET WINAPI accept(SOCKET s,struct sockaddr *a,int *n) { return CALL(43,s,a,n,0,0,0); }
EXPORT int WINAPI shutdown(SOCKET s,int how) { return CALL(48,s,how,0,0,0,0); }
EXPORT int WINAPI getsockname(SOCKET s,struct sockaddr *a,int *n) { return CALL(51,s,a,n,0,0,0); }
EXPORT int WINAPI getpeername(SOCKET s,struct sockaddr *a,int *n) { return CALL(52,s,a,n,0,0,0); }
EXPORT int WINAPI sendto(SOCKET s,const char *p,int n,int flags,const struct sockaddr *a,int len) {
    return n<0?fail(WSAEINVAL):CALL(44,s,p,n,flags,a,len);
}
EXPORT int WINAPI recvfrom(SOCKET s,char *p,int n,int flags,struct sockaddr *a,int *len) {
    return n<0?fail(WSAEINVAL):CALL(45,s,p,n,flags,a,len);
}
EXPORT int WINAPI send(SOCKET s,const char *p,int n,int flags) { return sendto(s,p,n,flags,NULL,0); }
EXPORT int WINAPI recv(SOCKET s,char *p,int n,int flags) { return recvfrom(s,p,n,flags,NULL,NULL); }
/* Give all buffers to the kernel in one operation so a UDP message remains
 * atomic. On receive the kernel returns the source length and MSG_TRUNC. */
static int transfer(SOCKET s,BOOL write,LPWSABUF bufs,DWORD count,LPDWORD bytes,LPDWORD flags,
                    const struct sockaddr *addr,int *length) {
    if (!bytes || !bufs || !flags || (addr && !length)) return fail(WSAEFAULT);
    if (!count || count>1024 || (addr && *length<0)) return fail(WSAEINVAL);
    if (*flags&~(write?MSG_DONTROUTE:MSG_PEEK)) return fail(WSAEOPNOTSUPP);
    SfIoVec small[16],*v=count<=16?small:HeapAlloc(GetProcessHeap(),0,sizeof(*v)*count);
    if (!v) return fail(WSAENOBUFS);
    for (DWORD i=0;i<count;i++) v[i]=(SfIoVec){(uintptr_t)bufs[i].buf,bufs[i].len};
    SfSocketMessage msg={.name=(uintptr_t)addr,.namelen=addr?*length:0,.iov=(uintptr_t)v,.count=count};
    intptr_t rc=SfSocket(write?46:47,(uintptr_t[]){s,(uintptr_t)&msg,*flags,0,0,0});
    if (v!=small) HeapFree(GetProcessHeap(),0,v);
    *bytes=0;
    if (rc<0) return fail(error(-rc));
    *bytes=rc;
    if (!write) {
        if (addr) *length=msg.namelen;
        *flags=0;
        if (msg.flags&32) return fail(WSAEMSGSIZE);
    }
    return 0;
}
EXPORT int WINAPI WSASendTo(SOCKET s,LPWSABUF bufs,DWORD n,LPDWORD sent,DWORD flags,const struct sockaddr *addr,int length,
                             LPWSAOVERLAPPED ov,LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    if (ov || cb) return fail(WSAEOPNOTSUPP);
    return transfer(s,TRUE,bufs,n,sent,&flags,addr,&length);
}
EXPORT int WINAPI WSASend(SOCKET s,LPWSABUF bufs,DWORD n,LPDWORD sent,DWORD flags,LPWSAOVERLAPPED ov,LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    return WSASendTo(s,bufs,n,sent,flags,NULL,0,ov,cb);
}
EXPORT int WINAPI WSARecvFrom(SOCKET s,LPWSABUF bufs,DWORD n,LPDWORD received,LPDWORD flags,struct sockaddr *addr,int *length,
                               LPWSAOVERLAPPED ov,LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    if (ov || cb) return fail(WSAEOPNOTSUPP);
    return transfer(s,FALSE,bufs,n,received,flags,addr,length);
}
EXPORT int WINAPI WSARecv(SOCKET s,LPWSABUF bufs,DWORD n,LPDWORD received,LPDWORD flags,LPWSAOVERLAPPED ov,LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    return WSARecvFrom(s,bufs,n,received,flags,NULL,NULL,ov,cb);
}
EXPORT int WINAPI ioctlsocket(SOCKET s,long op,u_long *v) {
    if (!v) return fail(WSAEFAULT);
    if ((ULONG)op==FIONBIO) return CALL(16,s,SF_FIONBIO,v,0,0,0);
    if ((ULONG)op==FIONREAD) return CALL(16,s,SF_FIONREAD,v,0,0,0);
    return fail(WSAEOPNOTSUPP);
}
EXPORT int WINAPI WSAIoctl(SOCKET s,DWORD code,LPVOID in,DWORD ni,LPVOID out,DWORD no,LPDWORD used,
                         LPWSAOVERLAPPED ov,LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    if (ov || cb || !used) return fail(WSAEINVAL);
    *used=0;
    if (code==FIONBIO) {
        if (!in || ni<sizeof(ULONG)) return fail(WSAEFAULT);
        return ioctlsocket(s,code,in);
    }
    if (code==FIONREAD) {
        if (!out || no<sizeof(ULONG)) return fail(WSAEFAULT);
        if (ioctlsocket(s,code,out)) return SOCKET_ERROR;
        *used=sizeof(ULONG); return 0;
    }
    if (!out || no<sizeof(s)) return fail(WSAEINVAL);
    if (code!=SIO_BASE_HANDLE && code!=SIO_BSP_HANDLE && code!=SIO_BSP_HANDLE_POLL && code!=SIO_BSP_HANDLE_SELECT)
        return fail(WSAEOPNOTSUPP);
    *(SOCKET *)out=s; *used=sizeof(s); return 0;
}
static int opt(int level,int name) {
    if (level==IPPROTO_IP) return name==IP_TTL?2:-1;
    if (level!=SOL_SOCKET) return name;
    switch (name) {
    case SO_REUSEADDR: return 2;
    case SO_TYPE: return 3;
    case SO_ERROR: return 4;
    case SO_BROADCAST: return 6;
    case SO_SNDBUF: return 7;
    case SO_RCVBUF: return 8;
    case SO_KEEPALIVE: return 9;
    default: return -1;
    }
}
EXPORT int WINAPI setsockopt(SOCKET s,int level,int name,const char *v,int n) {
    return CALL(54,s,level==SOL_SOCKET?1:level,opt(level,name),v,n,0);
}
EXPORT int WINAPI getsockopt(SOCKET s,int level,int name,char *v,int *n) {
    if (!n || *n<4 || !v) return fail(WSAEFAULT);
    int rc=CALL(55,s,level==SOL_SOCKET?1:level,opt(level,name),v,n,0);
    if (!rc && level==SOL_SOCKET && name==SO_ERROR && *(int *)v) *(int *)v=error(*(int *)v);
    return rc;
}
static BOOL ipv4(const char *s,ULONG *address) {
    ULONG n=0;
    for (unsigned i=0;i<4;i++) {
        unsigned v=0;
        if (*s<'0' || *s>'9') return FALSE;
        while (*s>='0' && *s<='9') if ((v=v*10+*s++-'0')>255) return FALSE;
        if (*s++!=(i==3?0:'.')) return FALSE;
        n=n*256+v;
    }
    *address=htonl(n); return TRUE;
}
EXPORT unsigned long WINAPI inet_addr(const char *s) { ULONG ip; return s && ipv4(s,&ip)?ip:INADDR_NONE; }
EXPORT int WINAPI inet_pton(int family,PCSTR text,void *out) {
    if (family!=AF_INET) return fail(WSAEAFNOSUPPORT);
    if (!text || !out) return fail(WSAEFAULT);
    return ipv4(text,out);
}
EXPORT int WINAPI InetPtonW(int family,PCWSTR text,void *out) {
    char s[16];
    if (!text) return fail(WSAEFAULT);
    if (!WideCharToMultiByte(CP_UTF8,0,text,-1,s,sizeof(s),NULL,NULL)) return 0;
    return inet_pton(family,s,out);
}
EXPORT PCSTR WINAPI inet_ntop(int family,const void *src,char *out,size_t cap) {
    if (family!=AF_INET) { fail(WSAEAFNOSUPPORT); return NULL; }
    if (!src || !out) { fail(WSAEFAULT); return NULL; }
    char text[16]; unsigned n=0;
    for (unsigned i=0;i<4;i++) {
        unsigned b=((const BYTE *)src)[i];
        if (i) text[n++]='.';
        if (b>=100) text[n++]='0'+b/100;
        if (b>=10) text[n++]='0'+(b/10)%10;
        text[n++]='0'+b%10;
    }
    if (n>=cap) { fail(WSAEFAULT); return NULL; }
    for (unsigned i=0;i<n;i++) out[i]=text[i];
    out[n]=0; return out;
}
EXPORT PCWSTR WINAPI InetNtopW(int family,const void *src,WCHAR *out,size_t cap) {
    char text[16];
    if (!inet_ntop(family,src,text,cap)) return NULL;
    if (!out) { fail(WSAEFAULT); return NULL; }
    for (unsigned i=0;;i++) if (!(out[i]=text[i])) return out;
}
EXPORT int WINAPI WSAAddressToStringW(LPSOCKADDR addr,DWORD bytes,LPWSAPROTOCOL_INFOW info,LPWSTR out,LPDWORD size) {
    (void)info;
    if (!addr || !size || bytes<sizeof(SOCKADDR_IN)) return fail(WSAEFAULT);
    if (addr->sa_family!=AF_INET) return fail(WSAEAFNOSUPPORT);
    SOCKADDR_IN *in=(SOCKADDR_IN *)addr;
    WCHAR text[22];
    if (!InetNtopW(AF_INET,&in->sin_addr,text,16)) return SOCKET_ERROR;
    unsigned n=lstrlenW(text),port=ntohs(in->sin_port);
    if (port) {
        text[n++]=':';
        unsigned div=1;
        while (div<=port/10) div*=10;
        for (;div;div/=10) text[n++]='0'+port/div%10;
    }
    text[n]=0;
    DWORD cap=*size; *size=n+1;
    if (!out || cap<=n) return fail(WSAEFAULT);
    lstrcpyW(out,text);
    return 0;
}
static BOOL same(const char *text,const char *lower) {
    while (*lower && (*text|32)==*lower) { ++text; ++lower; }
    return !*text && !*lower;
}
static int resolve(const char *host,int flags,ULONG *ip) {
    if (!host) { *ip=flags&AI_PASSIVE?0:htonl(INADDR_LOOPBACK); return 0; }
    if (ipv4(host,ip)) return 0;
    if (flags&AI_NUMERICHOST) return EAI_NONAME;
    if (same(host,"localhost")) { *ip=htonl(INADDR_LOOPBACK); return 0; }
    intptr_t rc=SfSocket(SF_SOCKET_RESOLVE,(uintptr_t[]){(uintptr_t)host,(uintptr_t)ip,0,0,0,0});
    return rc==-11?EAI_AGAIN:rc?EAI_NONAME:0;
}
/* WinSock owns the returned buffers until the next call on this thread. */
typedef struct {
    struct hostent entry;
    char *addresses[2],*aliases[1];
    ULONG ip;
    char name[256],text[16];
} Host;
static void WINAPI release_host(void *p) { HeapFree(GetProcessHeap(),0,p); }
static Host *host_buffer(void) {
    static LONG index=-1;
    LONG i=__atomic_load_n(&index,__ATOMIC_ACQUIRE);
    if (i==-1) {
        DWORD slot=FlsAlloc(release_host);
        if (slot==~0u) goto fail;
        LONG expected=-1;
        if (__atomic_compare_exchange_n(&index,&expected,slot,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) i=slot;
        else { FlsFree(slot); i=expected; }
    }
    Host *host=FlsGetValue(i);
    if (host) return host;
    host=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*host));
    if (host && FlsSetValue(i,host)) return host;
    if (host) release_host(host);
fail:
    SetLastError(WSAENOBUFS); return NULL;
}
EXPORT char *WINAPI inet_ntoa(struct in_addr ip) {
    Host *h=host_buffer();
    return h?(char *)inet_ntop(AF_INET,&ip,h->text,sizeof(h->text)):NULL;
}
EXPORT struct hostent *WINAPI gethostbyname(const char *name) {
    Host *h=host_buffer();
    if (!h) return NULL;
    if (!name || !*name) {
        WCHAR computer[MAX_COMPUTERNAME_LENGTH+1];
        DWORD len=MAX_COMPUTERNAME_LENGTH+1;
        if (!GetComputerNameW(computer,&len) ||
            !WideCharToMultiByte(CP_ACP,0,computer,-1,h->name,sizeof(h->name),NULL,NULL)) return NULL;
        SfNic nic;
        h->ip=!SfStats(&nic,2) && nic.address?nic.address:htonl(INADDR_LOOPBACK);
    } else {
        unsigned len=lstrlenA(name);
        if (len>=sizeof(h->name)) { WSASetLastError(WSAHOST_NOT_FOUND); return NULL; }
        int rc=resolve(name,0,&h->ip);
        if (rc) { WSASetLastError(rc==EAI_AGAIN?WSATRY_AGAIN:WSAHOST_NOT_FOUND); return NULL; }
        for (unsigned i=0;i<=len;i++) h->name[i]=name[i];
    }
    h->addresses[0]=(char *)&h->ip;
    h->entry=(struct hostent){h->name,h->aliases,AF_INET,sizeof(h->ip),h->addresses};
    return &h->entry;
}
static int lookup(PCSTR host,PCSTR service,const ADDRINFOA *hint,PADDRINFOA *out,BOOL wide) {
    if (!out) return EAI_FAIL;
    *out=NULL;
    if (!host && !service) return EAI_NONAME;
    int flags=hint?hint->ai_flags:0,type=hint?hint->ai_socktype:0,protocol=hint?hint->ai_protocol:0;
    if (flags&~(AI_PASSIVE|AI_CANONNAME|AI_NUMERICHOST|AI_NUMERICSERV|AI_ADDRCONFIG|AI_V4MAPPED|AI_ALL)) return EAI_BADFLAGS;
    if (hint && hint->ai_family && hint->ai_family!=AF_INET) return EAI_FAMILY;
    if (type && type!=SOCK_STREAM && type!=SOCK_DGRAM && type!=SOCK_RAW) return EAI_SOCKTYPE;
    if (type==SOCK_STREAM && protocol && protocol!=IPPROTO_TCP) return EAI_SOCKTYPE;
    if (type==SOCK_DGRAM && protocol && protocol!=IPPROTO_UDP) return EAI_SOCKTYPE;
    if (!protocol && type==SOCK_STREAM) protocol=IPPROTO_TCP;
    if (!protocol && type==SOCK_DGRAM) protocol=IPPROTO_UDP;
    if (!type && protocol==IPPROTO_TCP) type=SOCK_STREAM;
    if (!type && protocol==IPPROTO_UDP) type=SOCK_DGRAM;
    unsigned port=0;
    if (service && *service) {
        if (*service>='0' && *service<='9') {
            while (*service) if (*service<'0' || *service>'9' || (port=port*10+*service++-'0')>65535) return EAI_SERVICE;
        } else if (flags&AI_NUMERICSERV) return EAI_NONAME;
        else if (same(service,"domain")) port=53;
        else if (type!=SOCK_DGRAM && same(service,"http")) port=80;
        else if (type!=SOCK_DGRAM && same(service,"https")) port=443;
        else return EAI_SERVICE;
    }
    ULONG ip;
    int rc=resolve(host,flags,&ip);
    if (rc) return rc;
    size_t bytes=0;
    if ((flags&AI_CANONNAME) && host) {
        while (host[bytes]) bytes++;
        bytes=(bytes+1)*(wide?sizeof(WCHAR):1);
    }
    ADDRINFOA *ai=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*ai)+sizeof(SOCKADDR_IN)+bytes);
    if (!ai) return EAI_MEMORY;
    SOCKADDR_IN *a=(void *)(ai+1);
    a->sin_family=ai->ai_family=AF_INET; a->sin_addr.s_addr=ip; a->sin_port=htons(port);
    ai->ai_socktype=type; ai->ai_protocol=protocol;
    if (bytes) {
        ai->ai_canonname=(void *)(a+1);
        if (wide) MultiByteToWideChar(CP_UTF8,0,host,-1,(WCHAR *)(a+1),bytes/sizeof(WCHAR));
        else for (size_t i=0;i<bytes;i++) ai->ai_canonname[i]=host[i];
    }
    ai->ai_addr=(void *)a; ai->ai_addrlen=sizeof(*a); *out=ai; return 0;
}
EXPORT void WINAPI freeaddrinfo(PADDRINFOA info) { if (info) HeapFree(GetProcessHeap(),0,info); }
EXPORT void WINAPI FreeAddrInfoW(PADDRINFOW info) { freeaddrinfo((PADDRINFOA)info); }
EXPORT int WINAPI getaddrinfo(PCSTR host,PCSTR service,const ADDRINFOA *hint,PADDRINFOA *out) {
    int rc=lookup(host,service,hint,out,FALSE);
    SetLastError(rc); return rc;
}
EXPORT int WINAPI GetAddrInfoW(PCWSTR host,PCWSTR service,const ADDRINFOW *hint,PADDRINFOW *out) {
    char name[256],port[32];
    ADDRINFOA options={0},*result=NULL;
    if (hint) {
        options.ai_family=hint->ai_family; options.ai_flags=hint->ai_flags;
        options.ai_socktype=hint->ai_socktype; options.ai_protocol=hint->ai_protocol;
    }
    int rc;
    if (!out) rc=EAI_FAIL;
    else if (host && !WideCharToMultiByte(CP_UTF8,0,host,-1,name,sizeof(name),NULL,NULL)) rc=EAI_NONAME;
    else if (service && !WideCharToMultiByte(CP_UTF8,0,service,-1,port,sizeof(port),NULL,NULL)) rc=EAI_SERVICE;
    else rc=lookup(host?name:NULL,service?port:NULL,&options,&result,TRUE);
    if (out) *out=(PADDRINFOW)result;
    SetLastError(rc); return rc;
}

/* The NT bridge uses the same event bits as poll(2). Windows has a different
 * bit layout, and select uses arrays of handles rather than a bitmap. */
EXPORT int WINAPI WSAPoll(WSAPOLLFD *fds,ULONG n,INT timeout) {
    SfPoll p[FD_SETSIZE];
    if (!fds || !n || n>FD_SETSIZE) return fail(WSAEINVAL);
    for (ULONG i=0;i<n;i++) {
        int e=fds[i].events;
        if (e&~(POLLIN|POLLOUT)) return fail(WSAEINVAL);
        p[i]=(SfPoll){.handle=fds[i].fd,.events=((e&POLLRDNORM)?1:0)|((e&POLLOUT)?4:0)};
    }
    int rc=CALL(SF_SOCKET_POLL,p,n,timeout,0,0,0);
    if (rc<0) return rc;
    for (ULONG i=0;i<n;i++) {
        int e=p[i].revents;
        fds[i].revents=((e&1)?POLLRDNORM:0)|((e&4)?POLLOUT:0)|((e&8)?POLLERR:0)|
            ((e&16)?POLLHUP:0)|((e&32)?POLLNVAL:0);
    }
    return rc;
}
EXPORT int WINAPI __WSAFDIsSet(SOCKET s,fd_set *set) {
    if (set) for (unsigned i=0;i<set->fd_count;i++) if (set->fd_array[i]==s) return 1;
    return 0;
}
EXPORT int WINAPI select(int nfds,fd_set *read,fd_set *write,fd_set *except,const TIMEVAL *delay) {
    (void)nfds;
    fd_set *sets[]={read,write,except};
    WSAPOLLFD poll[FD_SETSIZE];
    int events[]={POLLRDNORM,POLLOUT,0},ms=-1;
    if (delay) {
        if (delay->tv_sec<0 || delay->tv_usec<0 || delay->tv_usec>=1000000) return fail(WSAEINVAL);
        int64_t t=1000LL*delay->tv_sec+(delay->tv_usec+999)/1000;
        ms=t>INT_MAX?INT_MAX:t;
    }
    unsigned n=0;
    for (unsigned i=0;i<3;i++) if (sets[i]) {
        if (sets[i]->fd_count>FD_SETSIZE) return fail(WSAEINVAL);
        for (unsigned j=0;j<sets[i]->fd_count;j++) {
            SOCKET s=sets[i]->fd_array[j]; unsigned k=0;
            while (k<n && poll[k].fd!=s) k++;
            if (k==n) {
                if (n==FD_SETSIZE) return fail(WSAEINVAL);
                poll[n++]=(WSAPOLLFD){.fd=s};
            }
            poll[k].events|=events[i];
        }
    }
    if (WSAPoll(poll,n,ms)<0) return SOCKET_ERROR;
    for (unsigned k=0;k<n;k++) if (poll[k].revents&POLLNVAL) return fail(WSAENOTSOCK);
    int count=0;
    for (unsigned i=0;i<3;i++) if (sets[i]) {
        unsigned used=0;
        for (unsigned j=0;j<sets[i]->fd_count;j++) {
            SOCKET s=sets[i]->fd_array[j]; unsigned k=0;
            while (k<n && poll[k].fd!=s) k++;
            if (k==n) continue;
            int e=poll[k].revents;
            if (i==0?(e&(POLLRDNORM|POLLHUP)):i==1?((e&POLLOUT) && !(e&POLLERR)):(e&POLLERR))
                sets[i]->fd_array[used++]=s;
        }
        sets[i]->fd_count=used; count+=used;
    }
    return count;
}
