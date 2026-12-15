#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <icmpapi.h>
#include "nt_files.h"
#define EXPORT __declspec(dllexport)
__declspec(dllimport) LONG SfStats(SfNic *,ULONG_PTR);
__declspec(dllimport) intptr_t SfSocket(ULONG_PTR,const ULONG_PTR *);
_Static_assert(sizeof(SfTcpRow)==sizeof(MIB_TCPROW) && sizeof(SfUdpRow)==sizeof(MIB_UDPROW),"MIB row ABI");
static LPCWSTR description(const SfNic *nic) {
    switch (nic->driver) {
    case SF_NIC_E1000: return L"Intel 82540EM";
    case SF_NIC_RTL8139: return L"Realtek RTL8139";
    default: return L"VirtIO Ethernet";
    }
}
/* Legacy VirtIO does not negotiate a rate. NDIS uses UINT64_MAX for unknown. */
static ULONG64 link_speed(const SfNic *nic) {
    return nic->driver==SF_NIC_E1000?1000000000:nic->driver==SF_NIC_RTL8139?100000000:UINT64_MAX;
}
EXPORT void WINAPI FreeMibTable(PVOID p) { LocalFree(p); }
EXPORT DWORD WINAPI GetIfTable(PMIB_IFTABLE out,PULONG size,BOOL order) {
    (void)order;
    if (!size) return ERROR_INVALID_PARAMETER;
    DWORD need=FIELD_OFFSET(MIB_IFTABLE,table)+sizeof(MIB_IFROW),cap=*size;
    *size=need;
    if (!out || cap<need) return ERROR_INSUFFICIENT_BUFFER;
    SfNic nic;
    if (SfStats(&nic,2)) return ERROR_NO_DATA;
    for (unsigned i=0;i<need;i++) ((BYTE *)out)[i]=0;
    out->dwNumEntries=1;
    MIB_IFROW *row=&out->table[0];
    lstrcpyW(row->wszName,L"sf0");
    row->dwIndex=nic.index; row->dwType=IF_TYPE_ETHERNET_CSMACD; row->dwMtu=nic.mtu;
    ULONG64 speed=link_speed(&nic);
    row->dwSpeed=speed>ULONG_MAX?ULONG_MAX:(ULONG)speed;
    row->dwPhysAddrLen=6; row->dwAdminStatus=MIB_IF_ADMIN_STATUS_UP; row->dwOperStatus=MIB_IF_OPER_STATUS_OPERATIONAL;
    for (unsigned i=0;i<6;i++) row->bPhysAddr[i]=nic.mac[i];
    row->dwInOctets=nic.rx; row->dwOutOctets=nic.tx;
    row->dwInUcastPkts=nic.rx_packets-nic.rx_group; row->dwOutUcastPkts=nic.tx_packets-nic.tx_group;
    row->dwInNUcastPkts=nic.rx_group; row->dwOutNUcastPkts=nic.tx_group;
    row->dwInDiscards=nic.rx_dropped; row->dwOutDiscards=nic.tx_dropped;
    const WCHAR *desc=description(&nic);
    unsigned n=min((unsigned)lstrlenW(desc),(unsigned)sizeof(row->bDescr)-1);
    for (unsigned i=0;i<n;i++) row->bDescr[i]=(BYTE)desc[i];
    row->dwDescrLen=n;
    return NO_ERROR;
}
static DWORD mib_query(ULONG kind,PVOID table,PULONG size,SIZE_T header,SIZE_T row_size) {
    if (!size) return ERROR_INVALID_PARAMETER;
    DWORD cap=*size;
    SIZE_T rows=table && cap>=header?(cap-header)/row_size:0;
    ULONG_PTR args[]={kind,table?(ULONG_PTR)table+header:0,rows,0,0,0};
    LONG rc=SfSocket(SF_SOCKET_MIB,args);
    if (rc<0) return -rc==13?ERROR_ACCESS_DENIED:-rc==14?ERROR_INVALID_PARAMETER:ERROR_GEN_FAILURE;
    SIZE_T need=header+(SIZE_T)rc*row_size;
    if (need>MAXDWORD) return ERROR_INSUFFICIENT_BUFFER;
    *size=need;
    if (!table || cap<need) return ERROR_INSUFFICIENT_BUFFER;
    ((DWORD *)table)[0]=(DWORD)rc;
    return NO_ERROR;
}
static int compare_addr(DWORD a,DWORD port_a,DWORD b,DWORD port_b) {
    if (a!=b) return ntohl(a)<ntohl(b)?-1:1;
    return (int)ntohs(port_a)-ntohs(port_b);
}
static int compare_tcp(const void *x,const void *y) {
    const MIB_TCPROW *a=x,*b=y;
    int local=compare_addr(a->dwLocalAddr,a->dwLocalPort,b->dwLocalAddr,b->dwLocalPort);
    return local?local:compare_addr(a->dwRemoteAddr,a->dwRemotePort,b->dwRemoteAddr,b->dwRemotePort);
}
static int compare_udp(const void *x,const void *y) {
    const MIB_UDPROW *a=x,*b=y;
    return compare_addr(a->dwLocalAddr,a->dwLocalPort,b->dwLocalAddr,b->dwLocalPort);
}
EXPORT DWORD WINAPI GetTcpTable(PMIB_TCPTABLE table,PULONG size,BOOL order) {
    DWORD rc=mib_query(SF_TCP_TABLE,table,size,FIELD_OFFSET(MIB_TCPTABLE,table),sizeof(MIB_TCPROW));
    if (!rc && order) qsort(table->table,table->dwNumEntries,sizeof(MIB_TCPROW),compare_tcp);
    return rc;
}
EXPORT DWORD WINAPI GetUdpTable(PMIB_UDPTABLE table,PULONG size,BOOL order) {
    DWORD rc=mib_query(SF_UDP_TABLE,table,size,FIELD_OFFSET(MIB_UDPTABLE,table),sizeof(MIB_UDPROW));
    if (!rc && order) qsort(table->table,table->dwNumEntries,sizeof(MIB_UDPROW),compare_udp);
    return rc;
}
EXPORT DWORD WINAPI GetTcpStatistics(PMIB_TCPSTATS stats) {
    if (!stats) return ERROR_INVALID_PARAMETER;
    SfTcpStats s;
    ULONG_PTR args[]={SF_TCP_STATS,(ULONG_PTR)&s,0,0,0,0};
    LONG rc=SfSocket(SF_SOCKET_MIB,args);
    if (rc) return rc==-13?ERROR_ACCESS_DENIED:ERROR_GEN_FAILURE;
    *stats=(MIB_TCPSTATS){s.algorithm,s.rto_min,s.rto_max,s.max_conn,s.active,s.passive,s.failed,s.resets,
                          s.established,s.received,s.sent,s.retransmits,s.errors,s.out_resets,s.count};
    return NO_ERROR;
}
EXPORT DWORD WINAPI GetUdpStatistics(PMIB_UDPSTATS stats) {
    if (!stats) return ERROR_INVALID_PARAMETER;
    SfUdpStats s;
    ULONG_PTR args[]={SF_UDP_STATS,(ULONG_PTR)&s,0,0,0,0};
    LONG rc=SfSocket(SF_SOCKET_MIB,args);
    if (rc) return rc==-13?ERROR_ACCESS_DENIED:ERROR_GEN_FAILURE;
    *stats=(MIB_UDPSTATS){s.received,s.unbound,s.errors,s.sent,s.count};
    return NO_ERROR;
}
EXPORT HANDLE WINAPI IcmpCreateFile(void) {
    SOCKET s=WSASocketW(AF_INET,SOCK_RAW,IPPROTO_ICMP,NULL,0,0);
    return s==INVALID_SOCKET?INVALID_HANDLE_VALUE:(HANDLE)s;
}
EXPORT BOOL WINAPI IcmpCloseHandle(HANDLE h) {
    return h!=INVALID_HANDLE_VALUE && closesocket((SOCKET)h)==0;
}
static USHORT checksum(const BYTE *data,unsigned n) {
    unsigned sum=0;
    while (n>1) { sum+=((unsigned)data[0]<<8)|data[1]; data+=2; n-=2; }
    if (n) sum+=(unsigned)data[0]<<8;
    while (sum>>16) sum=(sum&0xffff)+(sum>>16);
    return htons((USHORT)~sum);
}
EXPORT DWORD WINAPI IcmpSendEcho(HANDLE h,IPAddr destination,LPVOID request,WORD request_size,
                                  PIP_OPTION_INFORMATION options,LPVOID buffer,DWORD buffer_size,DWORD timeout) {
    enum { ICMP_HEADER=8, PACKET_SIZE=1500 };
    if (h==INVALID_HANDLE_VALUE) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    if (request_size>PACKET_SIZE-28) { SetLastError(IP_PACKET_TOO_BIG); return 0; }
    if (options && (options->OptionsSize || options->Flags || options->Tos)) { SetLastError(IP_BAD_OPTION); return 0; }
    if ((request_size && !request) || !buffer || buffer_size<sizeof(ICMP_ECHO_REPLY)+request_size) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    BYTE packet[PACKET_SIZE]={8,0};
    static unsigned sequence;
    USHORT id=htons(GetCurrentProcessId()),seq=htons(__atomic_add_fetch(&sequence,1,__ATOMIC_RELAXED));
    memcpy(packet+4,&id,2); memcpy(packet+6,&seq,2);
    if (request_size) memcpy(packet+ICMP_HEADER,request,request_size);
    USHORT sum=checksum(packet,ICMP_HEADER+request_size);
    memcpy(packet+2,&sum,2);
    int ttl=options && options->Ttl?options->Ttl:128;
    if (setsockopt((SOCKET)h,IPPROTO_IP,IP_TTL,(const char *)&ttl,sizeof(ttl))) return 0;
    SOCKADDR_IN to={.sin_family=AF_INET,.sin_addr.s_addr=destination};
    DWORD start=GetTickCount();
    if (sendto((SOCKET)h,(const char *)packet,ICMP_HEADER+request_size,0,(SOCKADDR *)&to,sizeof(to))==SOCKET_ERROR)
        return 0;
    BYTE received[PACKET_SIZE];
    for (;;) {
        DWORD elapsed=GetTickCount()-start,remaining=elapsed<timeout?timeout-elapsed:0;
        WSAPOLLFD fd={.fd=(SOCKET)h,.events=POLLRDNORM};
        int ready=WSAPoll(&fd,1,min(remaining,(DWORD)INT_MAX));
        if (ready<0) return 0;
        if (!ready) { SetLastError(IP_REQ_TIMED_OUT); return 0; }
        SOCKADDR_IN from;
        int fromlen=sizeof(from);
        int n=recvfrom((SOCKET)h,(char *)received,sizeof(received),0,(SOCKADDR *)&from,&fromlen);
        if (n>=28 && (received[0]>>4)==4) {
            unsigned iplen=(received[0]&15)*4;
            if (iplen>=20 && (unsigned)n>=iplen+ICMP_HEADER) {
                BYTE *echo=received+iplen;
                if (!echo[0] && !echo[1] && !memcmp(echo+4,packet+4,4) && !checksum(echo,n-iplen) &&
                    from.sin_addr.s_addr==destination) {
                    DWORD data_size=n-iplen-ICMP_HEADER;
                    if (buffer_size<sizeof(ICMP_ECHO_REPLY)+data_size) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
                    ICMP_ECHO_REPLY *reply=buffer;
                    BYTE *payload=(BYTE *)buffer+sizeof(*reply);
                    for (DWORD i=0;i<data_size;i++) payload[i]=echo[ICMP_HEADER+i];
                    *reply=(ICMP_ECHO_REPLY){.Address=from.sin_addr.s_addr,.Status=IP_SUCCESS,
                        .RoundTripTime=GetTickCount()-start,.DataSize=data_size,.Data=payload,
                        .Options={.Ttl=received[8],.Tos=received[1]}};
                    return 1;
                }
            }
        } else if (n==SOCKET_ERROR && WSAGetLastError()!=WSAEWOULDBLOCK) return 0;
        if (GetTickCount()-start>=timeout) { SetLastError(IP_REQ_TIMED_OUT); return 0; }
    }
}
EXPORT DWORD WINAPI GetIfTable2(PMIB_IF_TABLE2 *out) {
    SfNic nic;
    if (!out) return ERROR_INVALID_PARAMETER;
    if (SfStats(&nic,2)) return ERROR_NO_DATA;
    MIB_IF_TABLE2 *t=LocalAlloc(LPTR,sizeof(*t)); if (!t) return ERROR_NOT_ENOUGH_MEMORY;
    t->NumEntries=1;
    MIB_IF_ROW2 *row=t->Table;
    row->InterfaceIndex=nic.index; row->Type=IF_TYPE_ETHERNET_CSMACD; row->Mtu=nic.mtu;
    row->OperStatus=IfOperStatusUp; row->PhysicalAddressLength=6;
    row->MediaConnectState=MediaConnectStateConnected; row->AdminStatus=NET_IF_ADMIN_STATUS_UP;
    row->InterfaceAndOperStatusFlags.HardwareInterface=TRUE;
    row->TransmitLinkSpeed=row->ReceiveLinkSpeed=link_speed(&nic);
    for (int i=0;i<6;i++) row->PermanentPhysicalAddress[i]=row->PhysicalAddress[i]=nic.mac[i];
    row->InOctets=nic.rx; row->OutOctets=nic.tx;
    row->InUcastPkts=nic.rx_packets-nic.rx_group; row->InNUcastPkts=nic.rx_group;
    row->OutUcastPkts=nic.tx_packets-nic.tx_group; row->OutNUcastPkts=nic.tx_group;
    row->InDiscards=nic.rx_dropped; row->OutDiscards=nic.tx_dropped;
    lstrcpyW(row->Alias,L"sf0"); lstrcpyW(row->Description,description(&nic));
    *out=t; return 0;
}
typedef struct {
    IP_ADAPTER_ADDRESSES a;
    IP_ADAPTER_UNICAST_ADDRESS u;
    IP_ADAPTER_DNS_SERVER_ADDRESS dns;
    IP_ADAPTER_GATEWAY_ADDRESS gateway;
    IP_ADAPTER_PREFIX prefix;
    SOCKADDR_IN ip,server,router,network;
    char name[4];
    WCHAR friendly[4],description[16],suffix[1];
} Adapter;
static SOCKET_ADDRESS ipv4(SOCKADDR_IN *a,ULONG ip) {
    a->sin_family=AF_INET; a->sin_addr.s_addr=ip;
    return (SOCKET_ADDRESS){(void *)a,sizeof(*a)};
}
EXPORT ULONG WINAPI GetAdaptersAddresses(ULONG family,ULONG flags,PVOID reserved,PIP_ADAPTER_ADDRESSES data,PULONG size) {
    if (!size || reserved || (family && family!=AF_INET)) return ERROR_INVALID_PARAMETER;
    SfNic nic;
    if (SfStats(&nic,2)) return ERROR_NO_DATA;
    ULONG cap=*size; *size=sizeof(Adapter);
    if (!data || cap<*size) return ERROR_BUFFER_OVERFLOW;
    Adapter *p=(void *)data;
    for (unsigned i=0;i<sizeof(*p);i++) ((BYTE *)p)[i]=0;
    data->Length=sizeof(*data); data->IfIndex=nic.index; data->IfType=IF_TYPE_ETHERNET_CSMACD;
    p->name[0]='s'; p->name[1]='f'; p->name[2]='0'; data->AdapterName=p->name;
    if (!(flags&GAA_FLAG_SKIP_FRIENDLY_NAME)) data->FriendlyName=lstrcpyW(p->friendly,L"sf0");
    data->Description=lstrcpyW(p->description,description(&nic));
    data->DnsSuffix=p->suffix;
    data->Flags=IP_ADAPTER_DHCP_ENABLED|IP_ADAPTER_IPV4_ENABLED;
    data->Mtu=nic.mtu; data->OperStatus=IfOperStatusUp; data->PhysicalAddressLength=6;
    data->TransmitLinkSpeed=data->ReceiveLinkSpeed=link_speed(&nic);
    for (int i=0;i<6;i++) data->PhysicalAddress[i]=nic.mac[i];
    if (nic.address && !(flags&GAA_FLAG_SKIP_UNICAST)) {
        data->FirstUnicastAddress=&p->u; p->u.Length=sizeof(p->u);
        p->u.Address=ipv4(&p->ip,nic.address);
        p->u.OnLinkPrefixLength=__builtin_popcount(nic.mask);
        p->u.PrefixOrigin=IpPrefixOriginDhcp; p->u.SuffixOrigin=IpSuffixOriginDhcp;
        p->u.DadState=IpDadStatePreferred;
    }
    if (nic.dns && !(flags&GAA_FLAG_SKIP_DNS_SERVER)) {
        data->FirstDnsServerAddress=&p->dns; p->dns.Length=sizeof(p->dns);
        p->dns.Address=ipv4(&p->server,nic.dns);
    }
    if (nic.gateway && (flags&GAA_FLAG_INCLUDE_GATEWAYS)) {
        data->FirstGatewayAddress=&p->gateway; p->gateway.Length=sizeof(p->gateway);
        p->gateway.Address=ipv4(&p->router,nic.gateway);
    }
    if (nic.address && (flags&GAA_FLAG_INCLUDE_PREFIX)) {
        data->FirstPrefix=&p->prefix; p->prefix.Length=sizeof(p->prefix);
        p->prefix.Address=ipv4(&p->network,nic.address&nic.mask);
        p->prefix.PrefixLength=__builtin_popcount(nic.mask);
    }
    return 0;
}
EXPORT DWORD WINAPI GetNetworkParams(PFIXED_INFO data,PULONG size) {
    if (!size) return ERROR_INVALID_PARAMETER;
    if (!data || *size<sizeof(*data)) { *size=sizeof(*data); return ERROR_BUFFER_OVERFLOW; }
    *size=sizeof(*data);
    for (unsigned i=0;i<sizeof(*data);i++) ((BYTE *)data)[i]=0;
    WCHAR name[MAX_COMPUTERNAME_LENGTH+1];
    DWORD len=MAX_COMPUTERNAME_LENGTH+1;
    if (!GetComputerNameW(name,&len) ||
        !WideCharToMultiByte(CP_ACP,0,name,-1,data->HostName,sizeof(data->HostName),NULL,NULL)) return GetLastError();
    data->NodeType=BROADCAST_NODETYPE;
    SfNic nic;
    if (!SfStats(&nic,2) && nic.dns) {
        IP_ADDR_STRING *server=&data->DnsServerList;
        if (!inet_ntop(AF_INET,&nic.dns,server->IpAddress.String,sizeof(server->IpAddress.String))) return ERROR_INVALID_DATA;
        data->CurrentDnsServer=server;
        data->EnableDns=TRUE;
    }
    return ERROR_SUCCESS;
}
