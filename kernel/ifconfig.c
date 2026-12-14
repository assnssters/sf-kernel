#include "ethernet.h"

/* Linux LP64 ifreq and ifconf layouts are shared by x86-64 and AArch64. */
typedef struct {
    char name[16];
    union {
        int value;
        u16 flags;
        struct { u16 family; u8 data[14]; } hardware;
        struct { u16 family,port; u32 ip; u64 zero; } address;
        u8 map[24];
    };
} IfReq;
typedef struct { int length; u64 entries; } IfConf;
_Static_assert(sizeof(IfReq)==40 && sizeof(IfConf)==16,"Linux network interface ABI");
enum {
    SIOCGIFNAME=0x8910, SIOCGIFCONF=0x8912, SIOCGIFFLAGS=0x8913, SIOCGIFADDR=0x8915,
    SIOCGIFDSTADDR=0x8917, SIOCGIFBRDADDR=0x8919, SIOCGIFNETMASK=0x891b, SIOCGIFMETRIC=0x891d,
    SIOCGIFMTU=0x8921, SIOCGIFHWADDR=0x8927, SIOCGIFINDEX=0x8933, SIOCGIFTXQLEN=0x8942
};
static int list_addresses(u64 ptr) {
    IfConf conf;
    if (!copyin(&conf,ptr,sizeof(conf))) return -E_FAULT;
    if (conf.length<0) return -E_INVAL;
    IfReq items[2]={{.name="lo"},{.name="sf0"}};
    const SfNic *nic=net_interface(false);
    unsigned count=nic && nic->address?2:1;
    items[0].address.family=2; items[0].address.ip=net_interface(true)->address;
    if (count==2) { items[1].address.family=2; items[1].address.ip=nic->address; }
    if (conf.entries) {
        count=MIN(count,conf.length/sizeof(IfReq));
        if (count && !copyout(conf.entries,items,count*sizeof(IfReq))) return -E_FAULT;
    }
    conf.length=count*sizeof(IfReq);
    return copyout(ptr,&conf.length,sizeof(conf.length))?0:-E_FAULT;
}
int interface_ioctl(unsigned request,u64 ptr) {
    if (request==SIOCGIFCONF) return list_addresses(ptr);
    if (request<0x8910 || request>0x89ff) return -E_NOTTY;
    IfReq req;
    if (!copyin(&req,ptr,sizeof(req))) return -E_FAULT;
    const SfNic *lo=net_interface(true),*nic=net_interface(false);
    req.name[sizeof(req.name)-1]=0;
    if (request==SIOCGIFNAME) {
        const char *name=req.value==lo->index?"lo":nic && req.value==nic->index?"sf0":NULL;
        if (!name) return -E_NODEV;
        strcopy(req.name,sizeof(req.name),name);
    } else {
        bool local=equal(req.name,"lo");
        if (local) nic=lo;
        else if (!nic || !equal(req.name,"sf0")) return -E_NODEV;
        memset(req.map,0,sizeof(req.map));
        switch (request) {
        case SIOCGIFINDEX: req.value=nic->index; break;
        case SIOCGIFFLAGS: req.flags=1|0x40|(local?8:2); break; /* UP, RUNNING, LOOPBACK or BROADCAST */
        case SIOCGIFMTU: req.value=nic->mtu; break;
        case SIOCGIFMETRIC: case SIOCGIFTXQLEN: req.value=0; break;
        case SIOCGIFHWADDR:
            req.hardware.family=local?772:1;
            memcpy(req.hardware.data,nic->mac,6);
            break;
        case SIOCGIFADDR: case SIOCGIFDSTADDR: case SIOCGIFNETMASK: case SIOCGIFBRDADDR:
            if (!nic->address) return -99; /* EADDRNOTAVAIL before DHCP */
            req.address.family=2; req.address.ip=nic->address;
            if (request==SIOCGIFNETMASK) req.address.ip=nic->mask;
            if (request==SIOCGIFBRDADDR) req.address.ip=local?0:nic->address|~nic->mask;
            break;
        default: return -E_NOTTY;
        }
    }
    return copyout(ptr,&req,sizeof(req))?0:-E_FAULT;
}

static char *device_row(char *p,const char *name,const SfNic *dev) {
    size_t len=strlen(name);
    memcpy(p,name,len); p+=len; *p++=':';
    u64 fields[]={dev->rx,dev->rx_packets,0,dev->rx_dropped,0,0,0,0,
                  dev->tx,dev->tx_packets,0,dev->tx_dropped,0,0,0,0};
    for (unsigned i=0;i<COUNT(fields);i++) { *p++=' '; p=digits(p,fields[i],10,1); }
    *p++='\n'; return p;
}
static char *route_row(char *p,u32 dst,u32 gateway,u32 mask) {
    memcpy(p,"sf0\t",4); p=digits(p+4,dst,16,8); *p++='\t';
    p=digits(p,gateway,16,8); *p++='\t'; p=digits(p,gateway?3:1,16,4);
    memcpy(p,"\t0\t0\t0\t",7); p=digits(p+7,mask,16,8);
    memcpy(p,"\t0\t0\t0\n",7); return p+7;
}
size_t net_proc(char *buf,size_t size,bool routes) {
    static const char dev_header[]="Inter-|   Receive                                                |  Transmit\n"
        " face |bytes    packets errs drop fifo frame compressed multicast|bytes    packets errs drop fifo colls carrier compressed\n";
    static const char route_header[]="Iface\tDestination\tGateway\tFlags\tRefCnt\tUse\tMetric\tMask\tMTU\tWindow\tIRTT\n";
    const SfNic *nic=net_interface(false);
    /* Two rows with up to sixteen 64-bit decimal counters each. */
    if (size<sizeof(dev_header)+2*(16*21+8)) return 0;
    const char *header=routes?route_header:dev_header;
    size_t len=strlen(header);
    memcpy(buf,header,len); char *p=buf+len;
    if (!routes) {
        p=device_row(p,"    lo",net_interface(true));
        if (nic) p=device_row(p,"   sf0",nic);
    } else if (nic && nic->address) {
        if (nic->gateway) p=route_row(p,0,nic->gateway,0);
        p=route_row(p,nic->address&nic->mask,0,nic->mask);
    }
    return p-buf;
}
