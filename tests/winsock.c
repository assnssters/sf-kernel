#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("WinSock failure line %d: %s, error %d\n",__LINE__,#x,WSAGetLastError()); return 1; } } while (0)

int main(int argc,char **argv) {
    WSADATA data;
    CHECK(argc==2 && !WSAStartup(MAKEWORD(2,2),&data));
    ULONG size=0,flags=GAA_FLAG_INCLUDE_GATEWAYS|GAA_FLAG_INCLUDE_PREFIX;
    CHECK(GetAdaptersAddresses(AF_INET,flags,NULL,NULL,&size)==ERROR_BUFFER_OVERFLOW);
    IP_ADAPTER_ADDRESSES *nic=malloc(size);
    CHECK(nic && !GetAdaptersAddresses(AF_INET,flags,NULL,nic,&size));
    CHECK(nic->FirstUnicastAddress && nic->FirstPrefix && nic->FirstPrefix->PrefixLength==24);
    CHECK(nic->FirstGatewayAddress && nic->FirstDnsServerAddress);
    CHECK(((SOCKADDR_IN *)nic->FirstGatewayAddress->Address.lpSockaddr)->sin_addr.s_addr==inet_addr("10.0.2.2"));
    CHECK(((SOCKADDR_IN *)nic->FirstDnsServerAddress->Address.lpSockaddr)->sin_addr.s_addr==inet_addr("10.0.2.2"));
    CHECK(!GetAdaptersAddresses(AF_INET,GAA_FLAG_SKIP_DNS_SERVER,NULL,nic,&size) && !nic->FirstDnsServerAddress);
    free(nic);
    puts("[pass] adapter, DHCP prefix, gateway and DNS server");
    ADDRINFOA hints={.ai_family=AF_INET,.ai_socktype=SOCK_STREAM,.ai_flags=AI_NUMERICHOST},*info;
    CHECK(getaddrinfo("probe.sf.test",argv[1],&hints,&info)==EAI_NONAME && !info);
    hints.ai_flags=0;
    CHECK(getaddrinfo("missing.sf.test","http",&hints,&info)==EAI_NONAME && !info);
    ADDRINFOW wide={.ai_flags=AI_CANONNAME,.ai_socktype=SOCK_STREAM},*result;
    CHECK(!GetAddrInfoW(L"probe.sf.test.",L"https",&wide,&result));
    CHECK(result->ai_canonname && !wcscmp(result->ai_canonname,L"probe.sf.test."));
    CHECK(ntohs(((SOCKADDR_IN *)result->ai_addr)->sin_port)==443);
    FreeAddrInfoW(result);
    CHECK(!getaddrinfo("probe.sf.test",argv[1],&hints,&info));
    char buf[1024];
    SOCKADDR_IN *addr=(SOCKADDR_IN *)info->ai_addr;
    CHECK(inet_ntop(AF_INET,&addr->sin_addr,buf,sizeof(buf)) && !strcmp(buf,"10.0.2.2"));
    puts("[pass] DNS A, cache, Unicode service names, NXDOMAIN and AI_NUMERICHOST");

    SOCKET raw=socket(AF_INET,SOCK_RAW,253);
    CHECK(raw!=INVALID_SOCKET);
    SOCKADDR_IN loop={.sin_family=AF_INET};
    CHECK(InetPtonW(AF_INET,L"127.0.0.1",&loop.sin_addr)==1);
    CHECK(!bind(raw,(SOCKADDR *)&loop,sizeof(loop)));
    int ttl=42,len=sizeof(ttl);
    CHECK(!setsockopt(raw,IPPROTO_IP,IP_TTL,(char *)&ttl,len));
    ttl=0;
    CHECK(!getsockopt(raw,IPPROTO_IP,IP_TTL,(char *)&ttl,&len) && ttl==42);
    WSAPOLLFD p={.fd=raw,.events=POLLRDNORM};
    CHECK(WSAPoll(&p,1,20)==0 && !p.revents);
    CHECK(sendto(raw,"local",5,0,(SOCKADDR *)&loop,sizeof(loop))==5);
    CHECK(WSAPoll(&p,1,2000)==1 && (p.revents&POLLRDNORM));
    CHECK(recv(raw,buf,sizeof(buf),0)==25 && buf[8]==42 && (unsigned char)buf[9]==253 && !memcmp(buf+20,"local",5));
    CHECK(!closesocket(raw));
    CHECK(WSAPoll(&p,1,0)==1 && p.revents==POLLNVAL);
    puts("[pass] raw IPv4 loopback, IP_TTL, WSAPoll timeout, data and closed handle");

    SOCKET server=socket(AF_INET,SOCK_STREAM,0),next=socket(AF_INET,SOCK_STREAM,0);
    CHECK(!bind(server,(SOCKADDR *)&loop,sizeof(loop)) && !listen(server,2));
    len=sizeof(loop);
    CHECK(!getsockname(server,(SOCKADDR *)&loop,&len) && loop.sin_port);
    int reuse=1;
    len=sizeof(reuse);
    CHECK(!getsockopt(next,SOL_SOCKET,SO_REUSEADDR,(char *)&reuse,&len) && !reuse);
    CHECK(bind(next,(SOCKADDR *)&loop,sizeof(loop))==SOCKET_ERROR && WSAGetLastError()==WSAEADDRINUSE);
    SOCKET client=socket(AF_INET,SOCK_STREAM,0);
    CHECK(!connect(client,(SOCKADDR *)&loop,sizeof(loop)));
    SOCKET peer=accept(server,NULL,NULL);
    CHECK(peer!=INVALID_SOCKET && !closesocket(peer) && !closesocket(server));
    CHECK(!recv(client,buf,1,0) && !closesocket(client));
    Sleep(30);
    CHECK(!bind(next,(SOCKADDR *)&loop,sizeof(loop)) && !listen(next,2) && !closesocket(next));
    puts("[pass] live listener conflict and immediate TCP restart after FIN");

    SOCKET s=socket(info->ai_family,info->ai_socktype,info->ai_protocol);
    u_long nonblock=1;
    CHECK(s!=INVALID_SOCKET && !ioctlsocket(s,FIONBIO,&nonblock));
    CHECK(!connect(s,info->ai_addr,info->ai_addrlen) || WSAGetLastError()==WSAEWOULDBLOCK);
    freeaddrinfo(info);
    fd_set w,x; FD_ZERO(&w); FD_SET(s,&w); x=w;
    TIMEVAL timeout={3,0};
    CHECK(select(0,NULL,&w,&x,&timeout)==1 && FD_ISSET(s,&w) && !FD_ISSET(s,&x));
    char req[]="GET /probe HTTP/1.0\r\nHost: probe.sf.test\r\n\r\n";
    CHECK(send(s,req,sizeof(req)-1,0)==sizeof(req)-1);
    p=(WSAPOLLFD){.fd=s,.events=POLLIN};
    int n,used=0;
    do {
        CHECK(WSAPoll(&p,1,3000)==1 && (p.revents&POLLRDNORM));
        n=recv(s,buf+used,sizeof(buf)-1-used,0);
        CHECK(n>=0); used+=n;
    } while (n);
    buf[used]=0;
    CHECK(strstr(buf,"200 OK") && strstr(buf,"SF over HTTP"));
    puts(buf);
    CHECK(!closesocket(s) && !WSACleanup());
    puts("[pass] nonblocking TCP connect, select, HTTP and FIN");
    return 0;
}
