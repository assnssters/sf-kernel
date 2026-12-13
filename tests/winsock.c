#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("WinSock failure line %d: %s, error %d\n",__LINE__,#x,WSAGetLastError()); return 1; } } while (0)

static int udp_test(void) {
    SOCKET receiver=socket(AF_INET,SOCK_DGRAM,0),sender=socket(AF_INET,SOCK_DGRAM,0);
    SOCKADDR_IN dst={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)},src={0};
    int len=sizeof(dst);
    CHECK(receiver!=INVALID_SOCKET && sender!=INVALID_SOCKET);
    CHECK(!bind(receiver,(SOCKADDR *)&dst,len) && !getsockname(receiver,(SOCKADDR *)&dst,&len) && dst.sin_port);
    WSABUF out[]={{4,"test"},{3,"ing"}};
    DWORD bytes,flags=0;
    CHECK(!WSASendTo(sender,out,2,&bytes,0,(SOCKADDR *)&dst,len,NULL,NULL) && bytes==7);
    CHECK(!connect(sender,(SOCKADDR *)&dst,len));
    CHECK(!WSASend(sender,out,2,&bytes,0,NULL,NULL) && bytes==7);
    CHECK(send(sender,"",0,0)==0);
    WSAPOLLFD p={.fd=receiver,.events=POLLRDNORM};
    CHECK(WSAPoll(&p,1,2000)==1);
    ULONG available=0;
    for (int i=0;i<20;i++) {
        CHECK(!ioctlsocket(receiver,FIONREAD,&available));
        if (available==14) break;
        Sleep(10);
    }
    CHECK(available==14);
    char data[10];
    WSABUF in[]={{3,data},{7,data+3}};
    CHECK(!WSARecvFrom(receiver,in,2,&bytes,&flags,(SOCKADDR *)&src,&len,NULL,NULL));
    CHECK(len==sizeof(src) && src.sin_addr.s_addr==dst.sin_addr.s_addr && src.sin_port);
    CHECK(bytes==7 && !flags && !memcmp(data,"testing",7));
    CHECK(!ioctlsocket(receiver,FIONREAD,&available) && available==7);
    flags=MSG_PEEK;
    CHECK(recv(receiver,data,3,MSG_PEEK)==SOCKET_ERROR && WSAGetLastError()==WSAEMSGSIZE);
    CHECK(WSARecv(receiver,in,1,&bytes,&flags,NULL,NULL)==SOCKET_ERROR && WSAGetLastError()==WSAEMSGSIZE);
    CHECK(bytes==3 && !memcmp(data,"tes",3));
    flags=0;
    CHECK(!WSARecv(receiver,in,2,&bytes,&flags,NULL,NULL) && bytes==7 && !memcmp(data,"testing",7));
    CHECK(recv(receiver,data,sizeof(data),0)==0);
    ULONG enabled=1;
    CHECK(!WSAIoctl(receiver,FIONBIO,&enabled,sizeof(enabled),NULL,0,&bytes,NULL,NULL) && !bytes);
    CHECK(recv(receiver,data,sizeof(data),0)==SOCKET_ERROR && WSAGetLastError()==WSAEWOULDBLOCK);
    CHECK(!closesocket(sender) && !closesocket(receiver));
    puts("[pass] UDP scatter/gather, FIONREAD queue, truncation and empty packet");
    return 0;
}
int main(int argc,char **argv) {
    WSADATA data;
    CHECK(argc==2 && !WSAStartup(MAKEWORD(2,2),&data));
    ULONG size=0,flags=GAA_FLAG_INCLUDE_GATEWAYS|GAA_FLAG_INCLUDE_PREFIX;
    CHECK(GetAdaptersAddresses(AF_INET,flags,NULL,NULL,&size)==ERROR_BUFFER_OVERFLOW);
    IP_ADAPTER_ADDRESSES *nic=malloc(size);
    CHECK(nic && !GetAdaptersAddresses(AF_INET,flags,NULL,nic,&size));
    CHECK(nic->FirstUnicastAddress && nic->FirstPrefix && nic->FirstPrefix->PrefixLength==24);
    CHECK(nic->FirstGatewayAddress && nic->FirstDnsServerAddress);
    MIB_IF_TABLE2 *table=NULL;
    CHECK(!GetIfTable2(&table) && table && table->NumEntries==1);
    MIB_IF_ROW2 *row=table->Table;
    CHECK(!wcscmp(row->Alias,L"sf0") && !wcscmp(row->Description,nic->Description));
    CHECK(row->MediaConnectState==MediaConnectStateConnected && row->OperStatus==IfOperStatusUp);
    CHECK(row->AdminStatus==NET_IF_ADMIN_STATUS_UP && row->InterfaceAndOperStatusFlags.HardwareInterface);
    ULONGLONG speed=!wcscmp(row->Description,L"Intel 82540EM")?1000000000:
                    !wcscmp(row->Description,L"Realtek RTL8139")?100000000:~0ull;
    CHECK(row->TransmitLinkSpeed==speed && row->ReceiveLinkSpeed==speed);
    CHECK(nic->TransmitLinkSpeed==speed && nic->ReceiveLinkSpeed==speed);
    CHECK(row->PhysicalAddressLength==6 && nic->PhysicalAddressLength==6 && !memcmp(row->PhysicalAddress,nic->PhysicalAddress,6));
    CHECK(!memcmp(row->PhysicalAddress,"\x52\x54\x00\x12\x34\x56",6));
    CHECK(row->InOctets && row->OutOctets && row->Mtu==1500 && row->InterfaceIndex==nic->IfIndex && nic->IfIndex==2);
    CHECK(row->InUcastPkts+row->InNUcastPkts && row->OutNUcastPkts);
    ULONGLONG rx=row->InOctets,tx=row->OutOctets;
    char model[32];
    CHECK(WideCharToMultiByte(CP_UTF8,0,row->Description,-1,model,sizeof(model),NULL,NULL)>0);
    printf("[pass] sf0 %s\n",model);
    FreeMibTable(table);
    CHECK(((SOCKADDR_IN *)nic->FirstGatewayAddress->Address.lpSockaddr)->sin_addr.s_addr==inet_addr("10.0.2.2"));
    CHECK(((SOCKADDR_IN *)nic->FirstDnsServerAddress->Address.lpSockaddr)->sin_addr.s_addr==inet_addr("10.0.2.2"));
    CHECK(!GetAdaptersAddresses(AF_INET,GAA_FLAG_SKIP_DNS_SERVER,NULL,nic,&size) && !nic->FirstDnsServerAddress);
    free(nic);
    puts("[pass] adapter, DHCP prefix, gateway and DNS server");
    CHECK(!udp_test());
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
    CHECK(peer!=INVALID_SOCKET && send(client,"hello",5,0)==5);
    p=(WSAPOLLFD){.fd=peer,.events=POLLRDNORM};
    CHECK(WSAPoll(&p,1,2000)==1);
    ULONG available=0,used_bytes=0;
    CHECK(!ioctlsocket(peer,FIONREAD,&available) && available==5);
    CHECK(recv(peer,buf,2,0)==2 && !memcmp(buf,"he",2));
    CHECK(!WSAIoctl(peer,FIONREAD,NULL,0,&available,sizeof(available),&used_bytes,NULL,NULL));
    CHECK(used_bytes==sizeof(available) && available==3 && recv(peer,buf,3,0)==3 && !memcmp(buf,"llo",3));
    CHECK(!closesocket(peer) && !closesocket(server));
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
    enum { bulk=256*1024, capacity=bulk+1024 };
    char *reply=malloc(capacity);
    CHECK(reply);
    int n,used=0;
    do {
        CHECK(WSAPoll(&p,1,3000)==1 && (p.revents&POLLRDNORM));
        CHECK(used<capacity-1);
        n=recv(s,reply+used,capacity-1-used,0);
        CHECK(n>=0); used+=n;
    } while (n);
    reply[used]=0;
    char *start=strstr(reply,"\r\n\r\nSF over HTTP ");
    CHECK(strstr(reply,"200 OK") && start);
    char *line_end=strchr(start+4,'\n');
    CHECK(line_end && reply+used-line_end-1==bulk);
    char *bytes=line_end+1;
    for (int i=0;i<bulk;i++) CHECK((unsigned char)bytes[i]==(unsigned char)(i^(i>>8)^(i>>16)));
    *bytes=0;
    puts(reply);
    free(reply);
    CHECK(!GetIfTable2(&table) && table->NumEntries==1);
    CHECK(table->Table->InOctets>=rx+bulk && table->Table->OutOctets>tx);
    CHECK(table->Table->InUcastPkts>=bulk/1500 && table->Table->OutUcastPkts>0);
    FreeMibTable(table);
    puts("[pass] 256 KiB payload and adapter byte counters");
    CHECK(!closesocket(s) && !WSACleanup());
    puts("[pass] nonblocking TCP connect, select, HTTP and FIN");
    return 0;
}
