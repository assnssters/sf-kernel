#include "io.h"
#include "ethernet.h"
#include <lwip/init.h>
#include <lwip/netif.h>
#include <lwip/etharp.h>
#include <lwip/dhcp.h>
#include <lwip/dns.h>
#include <lwip/timeouts.h>
#include <lwip/tcp.h>
#include <lwip/priv/tcp_priv.h>
#include <lwip/stats.h>
#include <lwip/raw.h>
#include <lwip/udp.h>
#include <netif/ethernet.h>

static struct netif nic;
static Ethernet adapter;
static SfNic counters,loopback;
struct stats_ lwip_stats;
void stats_init(void) { memset(&lwip_stats,0,sizeof(lwip_stats)); }
unsigned short sf_dns_port=53;
const SfNic *net_interface(bool local) {
    if (local) return &loopback;
    if (!adapter.poll) return NULL;
    counters.address=nic.ip_addr.addr; counters.mask=nic.netmask.addr; counters.gateway=nic.gw.addr;
    counters.dns=dns_getserver(0)->addr; counters.mtu=nic.mtu;
    return &counters;
}
bool net_info(u64 out) {
    const SfNic *info=net_interface(false);
    return info && copyout(out,info,sizeof(*info));
}
/* NO_SYS: the network poller cannot change a PCB list during a syscall.
 * Count first so a short buffer never contains a partial snapshot. */
i64 net_mib(u64 kind,u64 out,u64 capacity) {
    if (!permitted(NETWORK)) return -E_ACCES;
    const struct stats_mib2 *m=&lwip_stats.mib2;
    u32 n=0;
    if (kind==SF_UDP_TABLE || kind==SF_UDP_STATS) {
        for (struct udp_pcb *p=udp_pcbs;p;p=p->next) n++;
        if (kind==SF_UDP_STATS) {
            SfUdpStats s={m->udpindatagrams,m->udpnoports,m->udpinerrors,m->udpoutdatagrams,n};
            return copyout(out,&s,sizeof(s))?0:-E_FAULT;
        }
        if (capacity<n) return n;
        for (struct udp_pcb *p=udp_pcbs;p;p=p->next) {
            SfUdpRow row={p->local_ip.addr,lwip_htons(p->local_port)};
            if (!copyout(out,&row,sizeof(row))) return -E_FAULT;
            out+=sizeof(row);
        }
        return n;
    }
    if (kind!=SF_TCP_TABLE && kind!=SF_TCP_STATS) return -E_INVAL;
    const struct tcp_pcb_listen *listeners=tcp_listen_pcbs.listen_pcbs;
    const struct tcp_pcb *lists[]={tcp_active_pcbs,tcp_tw_pcbs};
    u32 established=0;
    for (const struct tcp_pcb_listen *p=listeners;p;p=p->next) n++;
    for (unsigned i=0;i<2;i++) for (const struct tcp_pcb *p=lists[i];p;p=p->next) {
        n++;
        if (p->state==ESTABLISHED || p->state==CLOSE_WAIT) established++;
    }
    if (kind==SF_TCP_STATS) {
        SfTcpStats s={4,TCP_SLOW_INTERVAL,0x7fff*TCP_SLOW_INTERVAL,UINT32_MAX,
                      m->tcpactiveopens,m->tcppassiveopens,m->tcpattemptfails,m->tcpestabresets,established,
                      m->tcpinsegs,m->tcpoutsegs,m->tcpretranssegs,m->tcpinerrs,m->tcpoutrsts,n};
        return copyout(out,&s,sizeof(s))?0:-E_FAULT;
    }
    if (capacity<n) return n;
    for (const struct tcp_pcb_listen *p=listeners;p;p=p->next) {
        SfTcpRow row={LISTEN+1,p->local_ip.addr,lwip_htons(p->local_port),0,0};
        if (!copyout(out,&row,sizeof(row))) return -E_FAULT;
        out+=sizeof(row);
    }
    for (unsigned i=0;i<2;i++) for (const struct tcp_pcb *p=lists[i];p;p=p->next) {
        SfTcpRow row={p->state+1,p->local_ip.addr,lwip_htons(p->local_port),p->remote_ip.addr,lwip_htons(p->remote_port)};
        if (!copyout(out,&row,sizeof(row))) return -E_FAULT;
        out+=sizeof(row);
    }
    return n;
}
/* lwIP delivers loopback IP directly, without calling an Ethernet driver. */
int sf_ip_input(const struct netif *dev,unsigned len) {
    if (dev!=&nic) {
        loopback.rx+=len; loopback.tx+=len;
        loopback.rx_packets++; loopback.tx_packets++;
    }
    return 0;
}
u32 sys_now(void) { return ticks*(1000/HZ); }
u32 net_random(void) { return arch_counter(); }
static err_t transmit(struct netif *dev,struct pbuf *p) {
    (void)dev;
    u8 frame[1518];
    if (p->tot_len>sizeof(frame)) return ERR_BUF;
    const void *data=p->payload;
    if (p->next) {
        pbuf_copy_partial(p,frame,p->tot_len,0);
        data=frame;
    }
    if (!adapter.send(data,p->tot_len)) { counters.tx_dropped++; return ERR_IF; }
    counters.tx+=p->tot_len;
    counters.tx_packets++; counters.tx_group+=*(const u8 *)data&1;
    return ERR_OK;
}
void net_receive(const void *data,unsigned len) {
    if (len<14 || len>1518) return;
    counters.rx+=len;
    counters.rx_packets++; counters.rx_group+=*(const u8 *)data&1;
    struct pbuf *p=pbuf_alloc(PBUF_RAW,len,PBUF_RAM);
    if (!p) { counters.rx_dropped++; return; }
    if (pbuf_take(p,data,len)!=ERR_OK || nic.input(p,&nic)!=ERR_OK) { counters.rx_dropped++; pbuf_free(p); }
}
static err_t ethernet_init(struct netif *dev) {
    dev->name[0]='s'; dev->name[1]='f'; dev->mtu=1500; dev->hwaddr_len=6;
    memcpy(dev->hwaddr,adapter.mac,6);
    dev->flags=NETIF_FLAG_BROADCAST|NETIF_FLAG_ETHARP|NETIF_FLAG_ETHERNET;
    dev->output=etharp_output; dev->linkoutput=transmit;
    return ERR_OK;
}
static void lease(struct netif *dev) {
    if (!dev->ip_addr.addr) return;
    Node *config_dns=lookup("/.sfdns",false);
    if (config_dns && !config_dns->disk && config_dns->size==6) {
        ip_addr_t server;
        memcpy(&server.addr,config_dns->data,4);
        memcpy(&sf_dns_port,config_dns->data+4,2);
        dns_setserver(0,&server);
    }
    logstr("[net] DHCP "); logstr(ip4addr_ntoa(&dev->ip_addr));
    logstr(" gateway "); logstr(ip4addr_ntoa(&dev->gw));
    static char config[40]="nameserver ";
    const char *addr=ip4addr_ntoa(dns_getserver(0));
    logstr(" DNS "); logstr(addr); putc('\n');
    strcopy(config+11,sizeof(config)-11,addr); config[11+strlen(addr)]='\n'; config[12+strlen(addr)]=0;
    set_dns(config);
}
/* lwIP owns the in-flight lookup and may finish after the caller exits. Only
 * save the thread ID in callback data, never a task or user-space pointer. */
static void dns_done(const char *name,const ip_addr_t *address,void *arg) {
    Task *task=task_find((int)(u64)arg);
    if (!task || task->dns_state!=1 || !iequal(task->dns_name,name)) return;
    task->dns_state=address?2:-E_NOENT;
    if (address) task->dns_address=address->addr;
}
i64 net_resolve(u64 src,u64 out) {
    if (!permitted(NETWORK)) return -E_ACCES;
    char name[256];
    if (!userstr(name,sizeof(name),src) || !vm_check(current->vm,out,4,RW)) return -E_FAULT;
    size_t len=strlen(name);
    if (len && name[len-1]=='.') name[--len]=0;
    if (!len || len>253) return -E_NOENT;
    unsigned label=0;
    for (size_t i=0;i<=len;i++) {
        if (name[i] && name[i]!='.') { label++; continue; }
        if (!label || label>63) return -E_NOENT;
        label=0;
    }
    if (!current->dns_state || !iequal(name,current->dns_name)) {
        ip_addr_t address;
        strcopy(current->dns_name,sizeof(current->dns_name),name);
        current->dns_state=1;
        err_t rc=dns_gethostbyname(name,&address,dns_done,(void *)(u64)current->tid);
        if (rc!=ERR_INPROGRESS) {
            current->dns_state=0;
            if (rc!=ERR_OK) return rc==ERR_MEM?-E_AGAIN:-E_NOENT;
            return copyout(out,&address.addr,4)?0:-E_FAULT;
        }
    }
    if (current->dns_state==1) return io_wait(0);
    int state=current->dns_state;
    current->dns_state=0;
    if (state<0) return state;
    return copyout(out,&current->dns_address,4)?0:-E_FAULT;
}
void net_init(void) {
    lwip_init();
    /* lwIP registers lo before the optional physical interface. */
    loopback.index=netif_get_index(netif_list);
    loopback.address=netif_list->ip_addr.addr; loopback.mask=netif_list->netmask.addr;
    loopback.mtu=65536;
    if (virtio_net_init(&adapter)) counters.driver=SF_NIC_VIRTIO;
#ifndef __aarch64__
    else if (e1000_init(&adapter)) counters.driver=SF_NIC_E1000;
    else if (rtl8139_init(&adapter)) counters.driver=SF_NIC_RTL8139;
#endif
    else return;
    static const char *const names[]={"virtio-net","e1000","rtl8139"};
    logstr("[net] sf0 "); logstr(names[counters.driver]); putc('\n');
    CHECK(netif_add(&nic,NULL,NULL,NULL,NULL,ethernet_init,ethernet_input));
    counters.index=netif_get_index(&nic); memcpy(counters.mac,nic.hwaddr,6);
    netif_set_default(&nic); netif_set_status_callback(&nic,lease);
    netif_set_link_up(&nic); netif_set_up(&nic);
    CHECK(dhcp_start(&nic)==ERR_OK);
    /* QEMU can hold incoming frames while the link comes up. Let the timer
     * drive DHCP during boot, with a deadline for disconnected adapters. */
    u64 deadline=ticks+3*HZ;
    while (!nic.ip_addr.addr && ticks<deadline) arch_idle();
}
void net_poll(void) {
    if (adapter.poll) adapter.poll();
    netif_poll_all(); sys_check_timeouts();
}

typedef struct { u16 family,port; u32 addr; u64 pad; } Addr;
typedef struct Rights { unsigned count; Object *files[8]; } Rights;
typedef struct { unsigned len; u8 bytes[108]; } LocalName;
typedef struct Packet {
    struct Packet *next;
    size_t len,off;
    Rights *rights;
    union { Addr from; LocalName sender; };
    u8 data[];
} Packet;
typedef struct Socket {
    int type,error;
    bool connected,pending,eof,listen,shutdown,recverr,local_dgram,passcred,local_seqpacket;
    struct tcp_pcb *tcp;
    struct udp_pcb *udp;
    struct raw_pcb *raw;
    struct Socket *peer,*incoming,*next;
    Packet *head,*tail;
    size_t buffered;
    Addr dst;
    int pid,peer_pid;
    u32 uid,gid,peer_uid,peer_gid;
    unsigned backlog,queued;
    u32 portid;
    struct Socket *bound;
    LocalName local;
} Socket;
enum { STREAM=1,DGRAM=2,RAW=3,LOCAL=4,ROUTE=5 };
typedef struct { u16 family,pad; u32 pid,groups; } NetlinkAddress;
static bool allowed(const Socket *s) {
    return s->type==LOCAL || (permitted(NETWORK) && (!s->raw || permitted(RAW_SOCKET)));
}
static bool message_socket(const Socket *s) { return s->udp || s->raw || s->local_dgram || s->local_seqpacket || s->type==ROUTE; }
int socket_ioctl(Object *o,unsigned request,u64 ptr) {
    Socket *s=o->private;
    if (!allowed(s)) return -E_ACCES;
    if (request==SF_FIONBIO) {
        int enabled;
        if (!copyin(&enabled,ptr,sizeof(enabled))) return -E_FAULT;
        o->flags=(o->flags&~2048u)|(enabled?2048:0);
        return 0;
    }
    if (request==SF_FIONREAD) {
        if (s->listen) return -E_INVAL;
        unsigned bytes=s->buffered;
        /* Linux datagrams report the first message. Winsock reports the queue. */
        if (current->abi==LINUX && message_socket(s) && s->head) bytes=s->head->len;
        return copyout(ptr,&bytes,sizeof(bytes))?0:-E_FAULT;
    }
    return interface_ioctl(request,ptr);
}
static Socket *local_bindings,*datagrams;
static void discard_rights(Rights *rights) {
    if (!rights) return;
    for (unsigned i=0;i<rights->count;i++) object_put(rights->files[i]);
    kfree(rights);
}
static Addr address(u32 ip,u16 port) { return (Addr){2,lwip_htons(port),ip,0}; }
static void queue_packet(Socket *s,Packet *m) {
    if (s->tail) s->tail->next=m; else s->head=m;
    s->tail=m; s->buffered+=m->len;
    if (message_socket(s)) s->queued++;
}
static bool enqueue(Socket *s,struct pbuf *p,const void *src,size_t n,Addr from) {
    if (s->buffered+n>131072 || s->queued>=128) return false;
    Packet *m=kmalloc(sizeof(*m)+n); if (!m) return false;
    m->len=n; m->from=from;
    if (p) pbuf_copy_partial(p,m->data,n,0); else memcpy(m->data,src,n);
    queue_packet(s,m); return true;
}
static err_t received(void *arg,struct tcp_pcb *pcb,struct pbuf *p,err_t err) {
    (void)pcb; (void)err; Socket *s=arg;
    if (!p) { s->eof=true; return ERR_OK; }
    if (!enqueue(s,p,NULL,p->tot_len,s->dst)) return ERR_MEM;
    pbuf_free(p); return ERR_OK;
}
static void datagram(void *arg,struct udp_pcb *pcb,struct pbuf *p,const ip_addr_t *ip,u16 port) {
    (void)pcb;
    enqueue(arg,p,NULL,p->tot_len,address(ip->addr,port)); pbuf_free(p);
}
static u8 raw_received(void *arg,struct raw_pcb *pcb,struct pbuf *p,const ip_addr_t *ip) {
    (void)pcb;
    enqueue(arg,p,NULL,p->tot_len,address(ip->addr,0)); return 0;
}
static void failure(void *arg,err_t err) {
    Socket *s=arg; s->error=err==ERR_RST?104:103; s->tcp=NULL; s->eof=true; s->pending=false;
}
static err_t connected(void *arg,struct tcp_pcb *pcb,err_t err) {
    (void)pcb; Socket *s=arg; s->pending=false; s->connected=err==ERR_OK; return err;
}
static void attach(Socket *s,struct tcp_pcb *pcb) {
    s->tcp=pcb; tcp_arg(pcb,s); tcp_recv(pcb,received); tcp_err(pcb,failure);
}
static err_t accepted(void *arg,struct tcp_pcb *pcb,err_t err) {
    if (err!=ERR_OK || !pcb) return ERR_MEM;
    Socket *s=kmalloc(sizeof(*s)); if (!s) return ERR_MEM;
    s->type=STREAM; s->connected=true; attach(s,pcb);
    s->dst=address(pcb->remote_ip.addr,pcb->remote_port);
    Socket **tail=&((Socket *)arg)->incoming;
    while (*tail) tail=&(*tail)->next;
    *tail=s; return ERR_OK;
}
void socket_free(void *ptr) {
    Socket *s=ptr; if (!s) return;
    if (s->local.len) for (Socket **p=&local_bindings;*p;p=&(*p)->bound) {
        if (*p==s) { *p=s->bound; break; }
    }
    if (s->local_dgram) {
        /* Several clients may be connected to a single datagram receiver. */
        for (Socket **p=&datagrams;*p;) {
            Socket *other=*p;
            if (other==s) { *p=s->next; continue; }
            if (other->peer==s) { other->peer=NULL; other->error=104; other->peer_pid=0; }
            p=&other->next;
        }
    } else if (s->peer) { s->peer->peer=NULL; s->peer->eof=true; }
    while (s->incoming) { Socket *next=s->incoming->next; socket_free(s->incoming); s->incoming=next; }
    if (s->tcp) {
        tcp_arg(s->tcp,NULL);
        if (!s->listen) { tcp_recv(s->tcp,NULL); tcp_err(s->tcp,NULL); }
        else tcp_accept(s->tcp,NULL);
        if (tcp_close(s->tcp)!=ERR_OK) tcp_abort(s->tcp);
    }
    if (s->udp) udp_remove(s->udp);
    if (s->raw) raw_remove(s->raw);
    while (s->head) {
        Packet *next=s->head->next;
        discard_rights(s->head->rights); kfree(s->head); s->head=next;
    }
    kfree(s);
}
static int store(Socket *s,int flags) {
    static u64 serial;
    int fd=install(SOCK_OBJ,0);
    if (fd<0) { socket_free(s); return fd; }
    Object *o=object(fd,SOCK_OBJ); o->private=s; o->flags=(flags&2048)|2;
    o->pos=++serial;
    if (flags&0x80000) current->files->cloexec|=1ull<<fd;
    return fd;
}
static int create_socket(int type,int flags,unsigned protocol) {
    Socket *s=kmalloc(sizeof(*s)); if (!s) return -E_NOMEM;
    memset(s,0,sizeof(*s));
    s->type=type;
    s->pid=current->pid;
    s->uid=current->cred.uid[0]; s->gid=current->cred.gid[0];
    if (type==LOCAL && (flags&15)==DGRAM) {
        s->local_dgram=true; s->next=datagrams; datagrams=s;
    }
    if (type==STREAM) {
        struct tcp_pcb *tcp=tcp_new();
        if (tcp) {
            if (current->abi==WINDOWS) ip_set_option(tcp,SOF_REUSE_TIMEWAIT);
            attach(s,tcp);
        }
    } else if (type==DGRAM) {
        s->udp=udp_new(); if (s->udp) udp_recv(s->udp,datagram,s);
    } else if (type==RAW) {
        s->raw=raw_new(protocol); if (s->raw) raw_recv(s->raw,raw_received,s);
    }
    if (type==ROUTE) s->portid=current->pid;
    else if (type!=LOCAL && !s->tcp && !s->udp && !s->raw) { kfree(s); return -E_NOMEM; }
    return store(s,flags);
}
static int put_name(u64 ptr,u64 length,const void *name,u32 len) {
    if (!ptr) return 0;
    u32 size;
    if (!copyin(&size,length,4) || !copyout(ptr,name,MIN(size,len))) return -E_FAULT;
    return copyout(length,&len,4)?0:-E_FAULT;
}
static int put_address(u64 ptr,u64 length,Addr addr) {
    return put_name(ptr,length,&addr,sizeof(addr));
}
static int netlink_address(u64 addr,u64 length,u32 pid) {
    NetlinkAddress name={.family=16,.pid=pid};
    return put_name(addr,length,&name,sizeof(name));
}
unsigned socket_events(Object *o) {
    Socket *s=o->private;
    if (s->listen) return s->incoming?1:0;
    unsigned ready=(s->head?1:0)|(s->eof?17:0)|(s->error?12:0);
    if (s->type==STREAM && (!s->connected || !s->tcp || !tcp_sndbuf(s->tcp))) return ready;
    if (s->type==LOCAL && s->peer && (s->peer->buffered>=131072 || s->peer->queued>=128)) return ready;
    return ready|(s->shutdown?0:4);
}
static i64 packet_io(Object *,bool,int,const SfIoVec *,unsigned,u64,u64,SfSocketMessage *,u64);
i64 socket_io(Object *o,u64 buf,size_t n,bool write,int flags,u64 addr,u64 len) {
    Socket *s=o->private;
    if (!allowed(s)) return -E_ACCES;
    unsigned nonblock=(flags&64)?2048:o->flags;
    if (message_socket(s)) return packet_io(o,write,flags,&(SfIoVec){buf,n},1,addr,len,NULL,0);
    if (!n) return 0;
    if (!vm_check(current->vm,buf,n,write?0:RW)) return -E_FAULT;
    if (!write) {
        Packet *p=s->head;
        if (!p) return s->error?-s->error:s->eof?0:io_wait(nonblock);
        int rc=put_address(addr,len,p->from); if (rc) return rc;
        size_t count=MIN(n,p->len-p->off);
        memcpy((void *)buf,p->data+p->off,count);
        if (!(flags&2)) {
            discard_rights(p->rights); p->rights=NULL;
            p->off+=count; s->buffered-=count;
            if (s->tcp) tcp_recved(s->tcp,count);
            if (p->off==p->len) {
                s->head=p->next;
                if (!s->head) s->tail=NULL;
                kfree(p);
            }
        }
        return count;
    }
    if (s->shutdown) return -32;
    if (s->type==LOCAL) {
        if (!s->peer) return -32;
        n=MIN(MIN(n,65536),131072-s->peer->buffered);
        if (!n) return io_wait(nonblock);
        if (!enqueue(s->peer,NULL,(void *)buf,n,(Addr){.family=1})) return -E_NOMEM;
        return n;
    }
    if (!s->tcp || !s->connected) return -107;
    n=MIN(n,tcp_sndbuf(s->tcp));
    if (!n || tcp_write(s->tcp,(void *)buf,n,TCP_WRITE_FLAG_COPY)==ERR_MEM) return io_wait(nonblock);
    tcp_output(s->tcp); return n;
}
/* Pathname and abstract Unix-domain addresses have distinct namespaces. */
static int local_address(const LocalName *name,u64 addr,u64 length) {
    if (!addr) return 0;
    u8 data[110]={1}; u32 size,len=name?2+name->len:0;
    if (name) memcpy(data+2,name->bytes,name->len);
    if (!copyin(&size,length,4) || !copyout(addr,data,MIN(size,len)) || !copyout(length,&len,4)) return -E_FAULT;
    return 0;
}
static int local_lookup(u64 ptr,u64 size,LocalName *name,Socket **found) {
    u8 addr[111]={0};
    if (size<=2 || size>110) return -E_INVAL;
    if (!copyin(addr,ptr,size)) return -E_FAULT;
    if (addr[0]!=1 || addr[1]) return -97;
    unsigned len=addr[2]?MIN(strlen((char *)addr+2)+1,108):size-2;
    name->len=len; memcpy(name->bytes,addr+2,len);
    Socket *p=local_bindings;
    while (p && (p->local.len!=len || memcmp(p->local.bytes,addr+2,len))) p=p->bound;
    *found=p;
    return 0;
}
static int local_connect(Socket *s,bool bind,u64 ptr,u64 size) {
    if (!bind && s->local_dgram && size>=2) {
        u16 family;
        if (!copyin(&family,ptr,2)) return -E_FAULT;
        if (!family) { s->peer=NULL; s->peer_pid=s->error=0; return 0; }
    }
    LocalName name={0}; Socket *listener;
    int rc=local_lookup(ptr,size,&name,&listener); if (rc) return rc;
    if (!s->local_dgram && (s->peer || s->listen || s->eof)) return -106;
    if (bind) {
        if (s->local.len) return -E_INVAL;
        if (listener) return -98;
        if (name.len && name.bytes[0]) {
            char src[110],path[PATH_MAX];
            size_t len=MIN(name.len,sizeof(src)-1);
            memcpy(src,name.bytes,len); src[len]=0;
            int error=resolve_path(current->cwd,src,path,true);
            if (error) return error;
            if (lookup(path,false)) return -98;
            error=vfs_change(CREATE_FILE,path,NULL,0777&~current->umask);
            if (error) return error;
            Node *node=lookup(path,false);
            if (node) node->mode=0140000|(0777&~current->umask);
        }
        s->local=name;
        s->bound=local_bindings; local_bindings=s; return 0;
    }
    if (listener && s->local_dgram!=listener->local_dgram) return -91;
    if (s->local_dgram) {
        if (!listener) return name.bytes[0]?-E_NOENT:-111;
        if (listener->peer && listener->peer!=s) return -E_PERM;
        s->peer=listener; s->peer_pid=listener->pid; s->error=0;
        return 0;
    }
    if (!listener || !listener->listen) return -111;
    unsigned n=0; Socket **tail=&listener->incoming;
    while (*tail) { tail=&(*tail)->next; n++; }
    if (n>=listener->backlog) return -E_AGAIN;
    Socket *other=kmalloc(sizeof(*other)); if (!other) return -E_NOMEM;
    memset(other,0,sizeof(*other));
    other->type=LOCAL; other->peer=s; s->peer=other;
    other->pid=s->peer_pid=listener->pid; other->peer_pid=current->pid;
    other->uid=listener->uid; other->gid=listener->gid;
    other->peer_uid=current->cred.uid[0]; other->peer_gid=current->cred.gid[0];
    s->peer_uid=listener->uid; s->peer_gid=listener->gid;
    *tail=other; return 0;
}
typedef struct { u64 length; int level,type,fd[8]; } Control;
static int send_rights(SfSocketMessage *msg,Rights **out) {
    Control cm;
    *out=NULL;
    if (msg->clen<16 || msg->clen>sizeof(cm)) return -E_INVAL;
    if (!copyin(&cm,msg->control,MIN(msg->clen,sizeof(cm)))) return -E_FAULT;
    if (cm.level!=1 || cm.length>msg->clen || cm.length<16) return -E_INVAL;
    if (cm.type==2) { /* SCM_CREDENTIALS */
        struct { int pid; u32 uid,gid; } cred;
        if (cm.length!=16+sizeof(cred) || msg->clen<cm.length ||
            !copyin(&cred,msg->control+16,sizeof(cred))) return -E_INVAL;
        if (cred.pid!=current->pid || cred.uid!=current->cred.uid[0] || cred.gid!=current->cred.gid[0])
            return -E_PERM;
        return 0;
    }
    if (cm.type!=1 || cm.length<20 || cm.length%4) return -E_INVAL;
    Rights *r=kmalloc(sizeof(*r)); if (!r) return -E_NOMEM;
    for (unsigned i=0;i<(cm.length-16)/4;i++) {
        /* Do not allow cycles of queued socket references. */
        Object *o=object(cm.fd[i],MEMFD_OBJ);
        if (!o) o=object(cm.fd[i],COUNTER_OBJ);
        if (!o) o=object(cm.fd[i],TIMER_OBJ);
        if (!o) o=object(cm.fd[i],FILE_OBJ);
        if (!o) o=object(cm.fd[i],PIPE_OBJ);
        /* glycin passes its D-Bus socket to the image loader over SCM_RIGHTS. */
        if (!o) o=object(cm.fd[i],SOCK_OBJ);
        if (!o) { discard_rights(r); return -E_BADF; }
        r->files[r->count++]=o; o->refs++;
    }
    *out=r; return 0;
}
static void receive_rights(SfSocketMessage *msg,Rights *r,bool cloexec) {
    Control cm={.level=1,.type=1,.length=16};
    unsigned n=0;
    if (r) for (;n<r->count && msg->control && cm.length+4<=msg->clen;n++) {
        int fd=share_object(r->files[n]); if (fd<0) break;
        if (cloexec) current->files->cloexec|=1ull<<fd;
        cm.fd[n]=fd; cm.length+=4;
    }
    msg->flags=r && n<r->count?8:0;
    msg->clen=n?MIN(msg->clen,ROUND(cm.length,8ull)):0;
    if (n) copyout(msg->control,&cm,msg->clen);
}
static i64 send_ip(Socket *s,const SfIoVec *iov,unsigned count,size_t size,u64 addr,u64 length) {
    Addr dst=s->dst;
    if (addr && (length<sizeof(dst) || !copyin(&dst,addr,sizeof(dst)))) return -E_FAULT;
    if (dst.family!=2) return -97;
    if (size>(s->raw?1480u:1472u)) return -90;
    ip_addr_t ip={dst.addr};
    struct pbuf *p=pbuf_alloc(PBUF_TRANSPORT,size,PBUF_RAM); if (!p) return -E_NOMEM;
    size_t pos=0;
    for (unsigned i=0;i<count;i++) if (iov[i].len) {
        if (pbuf_take_at(p,(void *)iov[i].base,iov[i].len,pos)!=ERR_OK) { pbuf_free(p); return -E_IO; }
        pos+=iov[i].len;
    }
    err_t err=s->udp?udp_sendto(s->udp,p,&ip,lwip_ntohs(dst.port)):raw_sendto(s->raw,p,&ip);
    pbuf_free(p); return err?-101:(i64)size;
}
static i64 send_route(Socket *s,const SfIoVec *v,unsigned count,size_t size,u64 addr,u64 length) {
    if (addr) {
        NetlinkAddress dest;
        if (length<sizeof(dest) || !copyin(&dest,addr,sizeof(dest))) return -E_FAULT;
        if (dest.family!=16 || dest.pid || dest.groups) return -E_OPNOTSUPP;
    }
    if (!size || size>4096) return -E_INVAL;
    if (s->queued>=32) return -E_AGAIN;
    u8 *req=kmalloc(size);
    Packet *reply=kmalloc(sizeof(*reply)+2048);
    if (!req || !reply) { kfree(req); kfree(reply); return -E_NOMEM; }
    size_t pos=0;
    for (unsigned i=0;i<count;i++) {
        memcpy(req+pos,(void *)v[i].base,v[i].len); pos+=v[i].len;
    }
    int rc=route_request(req,size,s->portid,reply->data,2048);
    kfree(req);
    if (rc<0) { kfree(reply); return rc; }
    reply->len=rc; queue_packet(s,reply);
    return size;
}
/* A single datagram spans the entire iovec, including zero-length messages. */
static i64 packet_io(Object *o,bool write,int flags,const SfIoVec *iov,unsigned count,u64 addr,u64 length,SfSocketMessage *msg,u64 ptr) {
    Socket *s=o->private,*dst=s->peer;
    if (!write && (flags&0x2000)) return -E_AGAIN; /* no queued ICMP errors */
    unsigned nonblock=(flags&64)?2048:o->flags;
    size_t size=0;
    for (unsigned i=0;i<count;i++) {
        if (iov[i].len>SIZE_MAX-size) return -E_INVAL;
        if (iov[i].len && !vm_check(current->vm,iov[i].base,iov[i].len,write?0:RW)) return -E_FAULT;
        size+=iov[i].len;
    }
    Packet *p;
    if (write) {
        if (s->shutdown) return -32;
        if (s->type==ROUTE) return send_route(s,iov,count,size,addr,length);
        if (!s->local_dgram) {
            if (msg && msg->clen) return -E_OPNOTSUPP;
            return send_ip(s,iov,count,size,addr,length);
        }
        if (size>65536) return -90;
        if (addr) {
            LocalName name;
            int rc=local_lookup(addr,length,&name,&dst); if (rc) return rc;
            if (!dst) return name.bytes[0]?-E_NOENT:-111;
        }
        if (!dst) return -107;
        if (!dst->local_dgram) return -91;
        if (dst->peer && dst->peer!=s) return -E_PERM;
        if (dst->eof) return -32;
        if (dst->queued>=128 || size>131072-dst->buffered) return io_wait(nonblock);
        p=kmalloc(sizeof(*p)+size); if (!p) return -E_NOMEM;
        /* Keep the address even if the sender exits before recvfrom. */
        p->len=size; p->sender=s->local;
        if (msg && msg->clen) {
            int rc=send_rights(msg,&p->rights);
            if (rc) { kfree(p); return rc; }
        }
    } else {
        p=s->head;
        if (!p) {
            if (s->error) { int err=s->error; s->error=0; return -err; }
            return s->eof?0:io_wait(nonblock);
        }
        int rc=s->type==ROUTE?netlink_address(addr,length,0):
               s->local_dgram?local_address(p->sender.len?&p->sender:NULL,addr,length):put_address(addr,length,p->from);
        if (rc) return rc;
    }
    size_t copied=0;
    for (unsigned i=0;i<count && copied<p->len;i++) {
        size_t n=MIN(iov[i].len,p->len-copied);
        if (write) memcpy(p->data+copied,(void *)iov[i].base,n);
        else memcpy((void *)iov[i].base,p->data+copied,n);
        copied+=n;
    }
    if (write) { queue_packet(dst,p); return copied; }
    bool truncated=copied<p->len;
    if (msg) {
        receive_rights(msg,p->rights,flags&0x40000000);
        if (truncated) msg->flags|=32; /* MSG_TRUNC */
        copyout(ptr+offsetof(SfSocketMessage,clen),&msg->clen,12);
    }
    if (flags&32) copied=p->len;
    if (!(flags&2)) {
        s->head=p->next; if (!s->head) s->tail=NULL;
        s->buffered-=p->len; s->queued--;
        discard_rights(p->rights); kfree(p);
    }
    return truncated && !msg && current->abi==WINDOWS?-90:(i64)copied;
}
static i64 message_io(Object *o,bool write,SfSocketMessage msg,u64 ptr,int flags) {
    Socket *s=o->private;
    u64 length=write?msg.namelen:ptr+offsetof(SfSocketMessage,namelen);
    if (message_socket(s)) {
        SfIoVec *v=msg.count?kmalloc(msg.count*sizeof(*v)):NULL;
        if (msg.count && !v) return -E_NOMEM;
        if (msg.count && !copyin(v,msg.iov,msg.count*sizeof(*v))) { kfree(v); return -E_FAULT; }
        i64 rc=packet_io(o,write,flags,v,msg.count,msg.name,length,ptr?&msg:NULL,ptr);
        kfree(v); return rc;
    }
    Rights *rights=NULL;
    if (write && msg.clen) {
        if (s->type!=LOCAL) return -E_OPNOTSUPP;
        int rc=send_rights(&msg,&rights); if (rc) return rc;
    }
    i64 total=0;
    for (unsigned i=0;i<msg.count;i++) {
        SfIoVec v;
        if (!copyin(&v,msg.iov+i*sizeof(v),sizeof(v))) { if (!total) total=-E_FAULT; break; }
        if (!v.len) continue;
        Packet *p=!write?s->head:NULL;
        if (p && p->rights && total) break;
        if (p && !(flags&2)) { rights=p->rights; p->rights=NULL; }
        i64 rc=socket_io(o,v.base,v.len,write,flags|(total?64:0),msg.name,length);
        if (rc<=0 || current->state==IO_WAIT) {
            if (p && rights) { p->rights=rights; rights=NULL; }
            if (!total) total=rc;
            break;
        }
        if (write && rights) { s->peer->tail->rights=rights; rights=NULL; }
        total+=rc;
        if ((u64)rc<v.len || rights || (flags&2)) break;
    }
    if (ptr && !write && total>=0 && current->state!=IO_WAIT) {
        receive_rights(&msg,rights,flags&0x40000000);
        copyout(ptr+offsetof(SfSocketMessage,clen),&msg.clen,12);
    }
    discard_rights(rights);
    return total;
}
i64 socket_vector(Object *o,u64 vec,unsigned count,bool write) {
    if (!count) return 0;
    if (!allowed(o->private)) return -E_ACCES;
    return message_io(o,write,(SfSocketMessage){.iov=vec,.count=count},0,0);
}
i64 socket_call(Syscall *f) {
    int nr=f->rax; u64 a=f->rdi,b=f->rsi,c=f->rdx,d=f->r10,e=f->r8,g=f->r9;
    if (nr==41) {
        if (a==1 && ((b&15)==STREAM || (b&15)==DGRAM) && !c) return create_socket(LOCAL,b,0);
        if (a==16 && current->abi==LINUX && !c && ((b&15)==RAW || (b&15)==DGRAM))
            return permitted(NETWORK)?create_socket(ROUTE,b,0):-E_ACCES;
        if (a!=2) return -97;
        int type=b&15;
        if (!permitted(NETWORK) || (type==RAW && !permitted(RAW_SOCKET))) return -E_ACCES;
        if ((type!=STREAM && type!=DGRAM && type!=RAW) || (type==RAW && (!c || c>254)) ||
            (type==STREAM && c && c!=6) || (type==DGRAM && c && c!=17)) return -93;
        return create_socket(type,b,c);
    }
    if (nr==53) {
        int stype=b&15;
        if (a!=1 || (stype!=STREAM && stype!=DGRAM && stype!=5) || c) return -97;
        if (!vm_check(current->vm,d,8,RW)) return -E_FAULT;
        int pair[2]; pair[0]=create_socket(LOCAL,b,0); if (pair[0]<0) return pair[0];
        pair[1]=create_socket(LOCAL,b,0); if (pair[1]<0) { close_fd(pair[0]); return pair[1]; }
        Socket *left=object(pair[0],SOCK_OBJ)->private,*right=object(pair[1],SOCK_OBJ)->private;
        if (stype==5) left->local_seqpacket=right->local_seqpacket=true;
        left->peer=right; right->peer=left; left->peer_pid=right->peer_pid=current->pid;
        left->peer_uid=right->uid; left->peer_gid=right->gid;
        right->peer_uid=left->uid; right->peer_gid=left->gid;
        copyout(d,pair,8); return 0;
    }
    Object *o=object(a,SOCK_OBJ); if (!o) return -E_BADF;
    Socket *s=o->private;
    if (nr==44 || nr==45) return socket_io(o,b,c,nr==44,d,e,g);
    if (!allowed(s)) return -E_ACCES;
    if (nr==46 || nr==47) {
        SfSocketMessage msg;
        if (!copyin(&msg,b,sizeof(msg)) || msg.count>1024) return -E_FAULT;
        if (nr==47 && (!vm_check(current->vm,b,sizeof(msg),RW) ||
            (msg.control && !vm_check(current->vm,msg.control,MIN(msg.clen,sizeof(Control)),RW)))) return -E_FAULT;
        return message_io(o,nr==46,msg,b,c);
    }
    if (s->type==ROUTE) {
        if (nr==51 || nr==52) return netlink_address(b,c,nr==51?s->portid:0);
        if (nr==42 || nr==49) {
            NetlinkAddress name;
            if (c<sizeof(name) || !copyin(&name,b,sizeof(name))) return -E_FAULT;
            if (name.family!=16 || name.groups || (name.pid && (nr==42 || name.pid!=s->portid))) return -E_OPNOTSUPP;
            return 0;
        }
        if (nr!=54 && nr!=55) return -E_OPNOTSUPP;
    }
    if (s->type==LOCAL) {
        if (nr==42 || nr==49) return local_connect(s,nr==49,b,c);
        if (s->local_dgram && (nr==50 || nr==43 || nr==288)) return -E_OPNOTSUPP;
        if (nr==50) {
            if (!s->local.len || s->peer) return -E_INVAL;
            s->backlog=MIN(b,32)+1; s->listen=true; return 0;
        }
        if (nr==52 && !s->peer) return -107;
        if (nr==51 || nr==52) return local_address(nr==51?&s->local:&s->peer->local,b,c);
        if (nr==55 && b==1 && c==17) {
            int cred[]={s->peer_pid,s->peer_uid,s->peer_gid}; u32 len;
            if (!copyin(&len,e,4)) return -E_FAULT;
            len=MIN(len,sizeof(cred));
            return copyout(d,cred,len) && copyout(e,&len,4)?0:-E_FAULT;
        }
    }
    if (nr==48) {
        if (b>2) return -E_INVAL;
        if (b!=1) s->eof=true;
        if (b) { s->shutdown=true; if (s->peer && !s->local_dgram) s->peer->eof=true; }
        if (s->tcp && s->connected) {
            if (b==2) {
                tcp_arg(s->tcp,NULL); tcp_recv(s->tcp,NULL); tcp_err(s->tcp,NULL);
                if (tcp_close(s->tcp)!=ERR_OK) tcp_abort(s->tcp);
                s->tcp=NULL; s->connected=false;
            } else if (tcp_shutdown(s->tcp,b!=1,b!=0)!=ERR_OK) return -E_IO;
        }
        return 0;
    }
    if (nr==51 || nr==52) {
        Addr out=s->dst;
        if (nr==51 && s->tcp) out=address(s->tcp->local_ip.addr,s->tcp->local_port);
        if (nr==51 && s->udp) out=address(s->udp->local_ip.addr,s->udp->local_port);
        if (nr==51 && s->raw) out=address(s->raw->local_ip.addr,0);
        if (s->type==LOCAL) out.family=1;
        return put_address(b,c,out);
    }
    if (nr==54 || nr==55) {
        int val=0; u32 size=4;
        if (b==1 && (c==20 || c==21)) {
            /* SO_RCVTIMEO/SO_SNDTIMEO carry a timeval, not an int. The
             * runtime does not implement timeouts, so they read as zero and
             * any requested value is accepted without effect. */
            struct { i64 sec, usec; } tv = {0, 0};
            if (!copyin(&size,e,4)) return -E_FAULT;
            if (nr==55) return copyout(d,&tv,sizeof(tv)) && copyout(e,&(u32){sizeof(tv)},4) ? 0 : -E_FAULT;
            if (size<8) return -E_INVAL;
            return 0;
        }
        if (nr==55) {
            if (b==0 && c==11 && s->udp) val=s->recverr;
            else if (b==0 && c==2 && s->raw) val=s->raw->ttl;
            else if (b==1 && c==2 && s->tcp) val=!!ip_get_option(s->tcp,SOF_REUSEADDR);
            else if (b==1 && c==2 && s->udp) val=!!ip_get_option(s->udp,SOF_REUSEADDR);
            else if (b==1 && c==4) { val=s->error; s->error=0; }
            else if (b==1 && c==3) val=s->type==LOCAL?(s->local_seqpacket?5:s->local_dgram?DGRAM:STREAM):s->type;
            else if (b==1 && (c==7 || c==8)) val=32768;
            else if (b==1 && c==9 && s->tcp) val=!!ip_get_option(s->tcp,SOF_KEEPALIVE);
            else return -92;
            return copyout(d,&val,4) && copyout(e,&size,4)?0:-E_FAULT;
        }
        if (e<4 || !copyin(&val,d,4)) return -E_FAULT;
        if (b==0 && c==11 && s->udp) s->recverr=val!=0;
        else if (b==1 && c==2) {
            if (s->tcp) { if (val) ip_set_option(s->tcp,SOF_REUSEADDR); else ip_reset_option(s->tcp,SOF_REUSEADDR); }
            if (s->udp) { if (val) ip_set_option(s->udp,SOF_REUSEADDR); else ip_reset_option(s->udp,SOF_REUSEADDR); }
        } else if (b==6 && c==1 && s->tcp && !s->listen) {
            if (val) tcp_nagle_disable(s->tcp); else tcp_nagle_enable(s->tcp);
        } else if (b==1 && c==9 && s->tcp) {
            if (val) ip_set_option(s->tcp,SOF_KEEPALIVE); else ip_reset_option(s->tcp,SOF_KEEPALIVE);
        } else if (b==0 && c==2 && s->raw) {
            if (val<1 || val>255) return -E_INVAL;
            s->raw->ttl=val;
        }
        else if (b==1 && c==6 && s->raw) ip_set_option(s->raw,SOF_BROADCAST);
        else if (!(b==1 && (c==7 || c==8))) return -92;
        return 0;
    }
    if (nr==50) {
        if (!s->tcp || s->listen) return -E_INVAL;
        err_t err;
        struct tcp_pcb *l=tcp_listen_with_backlog_and_err(s->tcp,MIN(b,32),&err);
        if (!l) return err==ERR_USE?-98:-E_NOMEM;
        s->tcp=l; s->listen=true; tcp_arg(l,s); tcp_accept(l,accepted); return 0;
    }
    if (nr==43 || nr==288) {
        if (!s->listen) return -E_INVAL;
        Socket *conn=s->incoming; if (!conn) return io_wait(o->flags);
        int rc=s->type==LOCAL?local_address(conn->peer?&conn->peer->local:NULL,b,c):put_address(b,c,conn->dst); if (rc) return rc;
        s->incoming=conn->next; conn->next=NULL; return store(conn,nr==288?d:0);
    }
    Addr dst; if (c<sizeof(dst) || !copyin(&dst,b,sizeof(dst))) return -E_FAULT;
    if (dst.family!=2) return -97;
    ip_addr_t ip={dst.addr}; u16 port=lwip_ntohs(dst.port);
    if (nr==49) {
        if (s->tcp && (s->tcp->local_port || s->listen)) return -E_INVAL;
        err_t err=s->udp?udp_bind(s->udp,&ip,port):s->tcp?tcp_bind(s->tcp,&ip,port):s->raw?raw_bind(s->raw,&ip):ERR_ARG;
        return err?-98:0;
    }
    if (s->error) return -s->error;
    s->dst=dst;
    if (s->udp) return udp_connect(s->udp,&ip,port)?-101:0;
    if (s->raw) return raw_connect(s->raw,&ip)?-101:0;
    if (!s->tcp || s->listen) return -E_INVAL;
    if (s->connected) return 0;
    if (!s->pending) {
        err_t err=tcp_connect(s->tcp,&ip,port,connected);
        if (err!=ERR_OK) return err==ERR_USE?-98:-101;
        s->pending=true;
        if (o->flags&2048) return -115;
    }
    return io_wait(o->flags);
}
