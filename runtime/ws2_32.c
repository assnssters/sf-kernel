/* WinSock IPv4 endpoints share the kernel network stack with Linux. */
#define WINSOCK_API_LINKAGE
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdint.h>
#ifndef SIO_BASE_HANDLE
#define SIO_BSP_HANDLE _WSAIOR(IOC_WS2,27)
#define SIO_BSP_HANDLE_SELECT _WSAIOR(IOC_WS2,28)
#define SIO_BSP_HANDLE_POLL _WSAIOR(IOC_WS2,29)
#define SIO_BASE_HANDLE _WSAIOR(IOC_WS2,34)
#endif
#define EXPORT __declspec(dllexport)
__declspec(dllimport) intptr_t SfSocket(uintptr_t,const uintptr_t *);

static int error(int e) {
    switch (e) {
    case 9: return WSAENOTSOCK;
    case 11: case 115: return WSAEWOULDBLOCK;
    case 12: return WSAENOBUFS;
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
EXPORT int WINAPI WSASend(SOCKET s,LPWSABUF bufs,DWORD n,LPDWORD sent,DWORD flags,LPWSAOVERLAPPED ov,LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    if (!sent || !bufs || ov || cb) return fail(WSAEOPNOTSUPP);
    *sent=0;
    for (DWORD i=0;i<n;i++) {
        int rc=send(s,bufs[i].buf,bufs[i].len,flags);
        if (rc<0) return *sent?0:SOCKET_ERROR;
        *sent+=rc;
        if ((DWORD)rc<bufs[i].len) break;
    }
    return 0;
}
EXPORT int WINAPI ioctlsocket(SOCKET s,long op,u_long *v) {
    return v && (ULONG)op==FIONBIO?CALL(16,s,*v,0,0,0,0):fail(WSAEOPNOTSUPP);
}
EXPORT int WINAPI WSAIoctl(SOCKET s,DWORD code,LPVOID in,DWORD ni,LPVOID out,DWORD no,LPDWORD used,
                         LPWSAOVERLAPPED ov,LPWSAOVERLAPPED_COMPLETION_ROUTINE cb) {
    (void)in; (void)ni;
    if (ov || cb || !used || !out || no<sizeof(s)) return fail(WSAEINVAL);
    if (code!=SIO_BASE_HANDLE && code!=SIO_BSP_HANDLE && code!=SIO_BSP_HANDLE_POLL && code!=SIO_BSP_HANDLE_SELECT)
        return fail(WSAEOPNOTSUPP);
    *(SOCKET *)out=s; *used=sizeof(s); return 0;
}
static int opt(int level,int name) {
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
EXPORT void WINAPI freeaddrinfo(PADDRINFOA info) { HeapFree(GetProcessHeap(),0,info); }
EXPORT int WINAPI getaddrinfo(PCSTR host,PCSTR service,const ADDRINFOA *hint,PADDRINFOA *out) {
    if (!out || (!host && !service)) return EAI_NONAME;
    *out=NULL;
    if (hint && hint->ai_family && hint->ai_family!=AF_INET) return EAI_FAMILY;
    unsigned port=0;
    if (service) while (*service) {
        if (*service<'0' || *service>'9' || (port=port*10+*service++-'0')>65535) return EAI_SERVICE;
    }
    ULONG ip=htonl(INADDR_LOOPBACK);
    if (!host) { if (hint && (hint->ai_flags&AI_PASSIVE)) ip=0; }
    else if (!ipv4(host,&ip)) {
        const char *s="localhost";
        while (*s && (*host|32)==*s) { ++s; ++host; }
        if (*s || *host || (hint && (hint->ai_flags&AI_NUMERICHOST))) return EAI_NONAME;
    }
    ADDRINFOA *ai=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*ai)+sizeof(SOCKADDR_IN));
    if (!ai) return EAI_MEMORY;
    SOCKADDR_IN *a=(void *)(ai+1);
    a->sin_family=ai->ai_family=AF_INET; a->sin_addr.s_addr=ip; a->sin_port=htons(port);
    ai->ai_socktype=hint?hint->ai_socktype:0; ai->ai_protocol=hint?hint->ai_protocol:0;
    ai->ai_addr=(void *)a; ai->ai_addrlen=sizeof(*a); *out=ai; return 0;
}
