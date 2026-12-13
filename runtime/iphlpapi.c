#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include "nt_files.h"
#define EXPORT __declspec(dllexport)
__declspec(dllimport) LONG SfStats(SfNic *,ULONG_PTR);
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
    WCHAR friendly[4],description[16];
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
