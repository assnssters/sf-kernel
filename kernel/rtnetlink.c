#include "ethernet.h"

/* Read-only NETLINK_ROUTE, shared by iproute2, BusyBox and getifaddrs().
 * A snapshot of both interfaces and NLMSG_DONE fits in one datagram. */
enum { NL_ERROR=2, NL_DONE=3, NL_MULTI=2, NL_DUMP=0x300,
       GETLINK=18, GETADDR=22, GETROUTE=26 };
typedef struct { u32 len; u16 type,flags; u32 seq,pid; } Header;
typedef struct { u16 len,type; } Attr;
typedef struct { u8 family,pad; u16 type; u32 index,flags,change; } Link;
typedef struct { u8 family,prefix,flags,scope; u32 index; } Address;
typedef struct { u8 family,dst,src,tos,table,protocol,scope,type; u32 flags; } Route;
typedef struct { u8 *data; size_t used,cap; Header *msg; u32 seq,pid; } Reply;

static void *reserve(Reply *r,size_t n) {
    n=ROUND(n,4ull);
    if (n>r->cap-r->used) return NULL;
    void *p=r->data+r->used;
    memset(p,0,n); r->used+=n;
    return p;
}
static bool message(Reply *r,u16 type,bool multi,const void *data,size_t size) {
    Header *h=reserve(r,sizeof(*h)+size);
    if (!h) return false;
    *h=(Header){sizeof(*h)+size,type,multi?NL_MULTI:0,r->seq,r->pid};
    memcpy(h+1,data,size); r->msg=h;
    return true;
}
static bool attr(Reply *r,unsigned type,const void *data,unsigned len) {
    Attr *a=reserve(r,sizeof(*a)+len);
    if (!a) return false;
    *a=(Attr){sizeof(*a)+len,type}; memcpy(a+1,data,len);
    r->msg->len+=ROUND(a->len,4u);
    return true;
}
static unsigned prefix(u32 mask) {
    unsigned n=0;
    while (mask) { n++; mask&=mask-1; }
    return n;
}
static bool link_info(Reply *r,const SfNic *dev,bool lo,bool multi) {
    Link l={.type=lo?772:1,.index=dev->index,.flags=0x10041u|(lo?8:2)};
    u32 qlen=0; /* Ethernet drivers transmit directly. */
    u8 state=lo?0:6,brd[6]; memset(brd,lo?0:255,6);
    u64 stats[25]={dev->rx_packets,dev->tx_packets,dev->rx,dev->tx,0,0,dev->rx_dropped,dev->tx_dropped,dev->rx_group};
    return message(r,GETLINK-2,multi,&l,sizeof(l)) && attr(r,3,lo?"lo":"sf0",lo?3:4) &&
        attr(r,1,dev->mac,6) && attr(r,2,brd,6) && attr(r,4,&dev->mtu,4) &&
        attr(r,13,&qlen,4) && attr(r,16,&state,1) && attr(r,23,stats,sizeof(stats));
}
static bool address_info(Reply *r,const SfNic *dev,bool lo) {
    Address a={2,prefix(dev->mask),0x80,lo?254:0,dev->index};
    u32 broadcast=dev->address|~dev->mask;
    return message(r,GETADDR-2,true,&a,sizeof(a)) && attr(r,1,&dev->address,4) &&
        attr(r,2,&dev->address,4) && attr(r,3,lo?"lo":"sf0",lo?3:4) && (lo || attr(r,4,&broadcast,4));
}
static bool route_info(Reply *r,const SfNic *dev,bool gateway,bool dump,u32 target) {
    Route rt={.family=2,.dst=dump?(gateway?0:prefix(dev->mask)):32,.table=254,
              .protocol=gateway?16:2,.scope=gateway?0:253,.type=1};
    u32 index=dev->index,network=dump?dev->address&dev->mask:target;
    return message(r,GETROUTE-2,dump,&rt,sizeof(rt)) && attr(r,4,&index,4) &&
        (!gateway || attr(r,5,&dev->gateway,4)) && (!rt.dst || attr(r,1,&network,4)) &&
        attr(r,7,&dev->address,4);
}
int route_request(const void *buf,size_t len,u32 pid,void *out,size_t cap) {
    const Header *h=buf;
    if (len<sizeof(*h)+1 || h->len<=sizeof(*h) || h->len>len || !(h->flags&1)) return -E_INVAL;
    Reply r={.data=out,.cap=cap,.seq=h->seq,.pid=pid};
    const u8 *payload=(const u8 *)(h+1);
    bool dump=(h->flags&NL_DUMP)==NL_DUMP;
    unsigned index=0;
    u32 target=0;
    if (!dump && (h->type==GETLINK || h->type==GETROUTE)) {
        unsigned off=sizeof(*h)+(h->type==GETLINK?sizeof(Link):sizeof(Route));
        if (off>h->len) return -E_INVAL;
        if (h->type==GETLINK) index=((const Link *)payload)->index;
        while (off<h->len) {
            const Attr *a=(const Attr *)((const u8 *)buf+off);
            if (h->len-off<sizeof(*a) || a->len<sizeof(*a) || a->len>h->len-off) return -E_INVAL;
            if (h->type==GETLINK && a->type==3) {
                const char *name=(const char *)(a+1);
                if (a->len==sizeof(*a) || name[a->len-sizeof(*a)-1]) return -E_INVAL;
                const SfNic *dev=net_interface(equal(name,"lo"));
                index=dev && (equal(name,"lo") || equal(name,"sf0"))?dev->index:0;
            }
            if (h->type==GETROUTE && a->type==1 && a->len==sizeof(*a)+4) memcpy(&target,a+1,4);
            off+=ROUND(a->len,4u);
        }
    }
    int error=0;
    if (h->type==GETLINK || h->type==GETADDR) {
        for (int lo=1;lo>=0;lo--) {
            const SfNic *dev=net_interface(lo);
            if (!dev) continue;
            if (h->type==GETLINK && (dump || index==dev->index)) {
                if (!link_info(&r,dev,lo,dump)) return -E_NOMEM;
            } else if (h->type==GETADDR && dump && (!*payload || *payload==2) && dev->address) {
                if (!address_info(&r,dev,lo)) return -E_NOMEM;
            }
        }
        if (!dump && !r.used) error=-E_NODEV;
    } else if (h->type==GETROUTE) {
        const SfNic *dev=net_interface(!dump && (target&255)==127);
        if (dev && dev->address && (!*payload || *payload==2)) {
            if (dump && dev->gateway && !route_info(&r,dev,true,true,0)) return -E_NOMEM;
            bool gateway=!dump && ((dev->address^target)&dev->mask);
            if (gateway && !dev->gateway) error=-101;
            else if (!route_info(&r,dev,gateway,dump,target)) return -E_NOMEM;
        } else if (!dump) error=-101;
    } else error=-E_OPNOTSUPP;
    if (error) {
        struct { int code; Header request; } err={error,*h};
        if (!message(&r,NL_ERROR,false,&err,sizeof(err))) return -E_NOMEM;
    } else if (dump && !message(&r,NL_DONE,true,&error,4)) return -E_NOMEM;
    return r.used;
}
