#include "io.h"
#include "virtio.h"
#include <lwip/init.h>
#include <lwip/netif.h>
#include <lwip/etharp.h>
#include <lwip/dhcp.h>
#include <lwip/dns.h>
#include <lwip/timeouts.h>
#include <lwip/tcp.h>
#include <lwip/raw.h>
#include <lwip/udp.h>
#include <netif/ethernet.h>

static struct netif nic;
static Ring rx,tx;
static u8 *frames;
static bool active;
u32 sys_now(void) { return ticks*(1000/HZ); }
u32 net_random(void) {
    u32 value;
    __asm__ volatile("rdtsc":"=a"(value)::"rdx"); return value;
}
/* With no offloads negotiated, the legacy virtio-net header is ten zero bytes. */
static err_t transmit(struct netif *dev,struct pbuf *p) {
    (void)dev;
    if (p->tot_len>1518) return ERR_BUF;
    u8 buf[1528]={0};
    pbuf_copy_partial(p,buf+10,p->tot_len,0);
    tx.desc[0]=(Desc){dma(buf),10u+p->tot_len,0,0};
    submit(&tx,0);
    Used u;
    while (!complete(&tx,&u)) __asm__ volatile("pause");
    return ERR_OK;
}
static err_t ethernet_init(struct netif *dev) {
    dev->name[0]='s'; dev->name[1]='f'; dev->mtu=1500; dev->hwaddr_len=6;
    for (int i=0;i<6;i++) dev->hwaddr[i]=inb(rx.port+20+i);
    dev->flags=NETIF_FLAG_BROADCAST|NETIF_FLAG_ETHARP|NETIF_FLAG_ETHERNET;
    dev->output=etharp_output; dev->linkoutput=transmit;
    return ERR_OK;
}
static void lease(struct netif *dev) {
    if (!dev->ip_addr.addr) return;
    logstr("[net] DHCP "); logstr(ip4addr_ntoa(&dev->ip_addr));
    logstr(" gateway "); logstr(ip4addr_ntoa(&dev->gw));
    static char config[40]="nameserver ";
    const char *addr=ip4addr_ntoa(dns_getserver(0));
    logstr(" DNS "); logstr(addr); putc('\n');
    strcopy(config+11,sizeof(config)-11,addr); config[11+strlen(addr)]='\n'; config[12+strlen(addr)]=0;
    set_dns(config);
}
void net_init(void) {
    lwip_init();
    u16 port=virtio_device(0x1000,1<<5);
    if (!port) return;
    ring_init(&rx,port,0); ring_init(&tx,port,1);
    frames=kmalloc(rx.size*2048); CHECK(frames);
    outb(port+18,7);
    for (unsigned i=0;i<rx.size;i++) {
        rx.desc[i]=(Desc){dma(frames+i*2048),2048,2,0}; submit(&rx,i);
    }
    CHECK(netif_add(&nic,NULL,NULL,NULL,NULL,ethernet_init,ethernet_input));
    netif_set_default(&nic); netif_set_status_callback(&nic,lease);
    netif_set_link_up(&nic); netif_set_up(&nic); active=true;
    CHECK(dhcp_start(&nic)==ERR_OK);
    for (int i=0;i<50000 && !nic.ip_addr.addr;i++) net_poll();
}
void net_poll(void) {
    Used u;
    for (int i=0;active && i<32 && complete(&rx,&u);i++) {
        CHECK(u.id<rx.size);
        if (u.len>=24 && u.len<=2048) {
            struct pbuf *p=pbuf_alloc(PBUF_RAW,u.len-10,PBUF_RAM);
            if (p) {
                pbuf_take(p,frames+u.id*2048+10,u.len-10);
                if (nic.input(p,&nic)!=ERR_OK) pbuf_free(p);
            }
        }
        submit(&rx,u.id);
    }
    netif_poll_all(); sys_check_timeouts();
}

typedef struct { u16 family,port; u32 addr; u64 pad; } Addr;
typedef struct { u16 family; char path[108]; } UnixAddr;
typedef struct { UnixAddr addr; unsigned size; } LocalName;
typedef struct Packet { struct Packet *next; Addr from; LocalName local; size_t len,off; u8 data[]; } Packet;
typedef struct Socket {
    int type,error;
    bool connected,pending,eof,listen,shutdown;
    struct tcp_pcb *tcp;
    struct udp_pcb *udp;
    struct raw_pcb *raw;
    struct Socket *peer,*incoming,*next;
    Packet *head,*tail;
    size_t buffered;
    Addr dst;
    LocalName local,remote;
    struct Socket *bound_next;
    Node *node;
    unsigned backlog;
    bool datagram;
} Socket;
enum { STREAM=1,DGRAM=2,ICMP=3,LOCAL=4 };
static Socket *bindings;
static void unbind(Socket *s) {
    for (Socket **link=&bindings;*link;link=&(*link)->bound_next) if (*link==s) {
        *link=s->bound_next; s->node=NULL; break;
    }
}
void socket_unlink(Node *node) {
    for (Socket *s=bindings;s;s=s->bound_next) if (s->node==node) { unbind(s); break; }
    node->path[0]=0;
}
static int local_name(u64 ptr,u64 len,LocalName *name) {
    if (len<=2 || len>sizeof(UnixAddr)) return -E_INVAL;
    *name=(LocalName){.size=len};
    if (!copyin(&name->addr,ptr,len)) return -E_FAULT;
    if (name->addr.family!=1) return -97;
    if (!name->addr.path[0]) return 0; /* Abstract names include all bytes, including NULs. */
    char path[PATH_MAX];
    if (name->addr.path[107]) return -36;
    int rc=resolve_path(current->cwd,name->addr.path,path,false);
    if (rc) return rc;
    if (!strcopy(name->addr.path,sizeof(name->addr.path),path)) return -36;
    name->size=3+strlen(path);
    return 0;
}
static Socket *bound_socket(const LocalName *name) {
    for (Socket *s=bindings;s;s=s->bound_next)
        if (s->local.size==name->size && !memcmp(&s->local.addr,&name->addr,name->size)) return s;
    return NULL;
}
static int put_local(u64 ptr,u64 length,const LocalName *name) {
    if (!ptr) return 0;
    u32 size;
    if (!copyin(&size,length,4) || !copyout(ptr,&name->addr,MIN(size,name->size))) return -E_FAULT;
    return copyout(length,&name->size,4)?0:-E_FAULT;
}
static int local_connect(Socket *s,u64 ptr,u64 len,bool bind) {
    LocalName name; int rc=local_name(ptr,len,&name); if (rc) return rc;
    Socket *server=bound_socket(&name);
    if (bind) {
        if (s->local.size>2) return -E_INVAL;
        if (server) return -98;
        if (*name.addr.path) {
            if (lookup(name.addr.path,false)) return -98;
            char parent[108]; strcopy(parent,sizeof(parent),name.addr.path);
            size_t n=strlen(parent);
            while (n>1 && parent[--n]!='/') {}
            parent[n]=0;
            Node *dir=lookup(parent,false);
            if (!dir || dir->kind!=DIRECTORY) return -E_NOENT;
            s->node=socket_node(name.addr.path); if (!s->node) return -E_NOMEM;
        }
        s->local=name; s->bound_next=bindings; bindings=s; return 0;
    }
    if (!server) return *name.addr.path && !lookup(name.addr.path,false)?-E_NOENT:-111;
    if (s->datagram!=server->datagram) return -91;
    if (s->datagram) { s->remote=name; s->connected=true; return 0; }
    if (s->connected) return -106;
    if (!server->listen || s->listen) return -111;
    Socket **tail=&server->incoming; unsigned queued=0;
    while (*tail) { queued++; tail=&(*tail)->next; }
    if (queued>server->backlog) return -E_AGAIN;
    Socket *child=kmalloc(sizeof(*child)); if (!child) return -E_NOMEM;
    child->type=LOCAL; child->local=name; child->remote=s->local;
    s->remote=name; child->peer=s; s->peer=child; child->connected=s->connected=true;
    *tail=child; return 0;
}
static Addr address(u32 ip,u16 port) { return (Addr){2,lwip_htons(port),ip,0}; }
static bool enqueue(Socket *s,struct pbuf *p,const void *src,size_t n,Addr from) {
    if (s->buffered+n>131072) return false;
    Packet *m=kmalloc(sizeof(*m)+n); if (!m) return false;
    m->len=n; m->from=from;
    if (p) pbuf_copy_partial(p,m->data,n,0); else memcpy(m->data,src,n);
    if (s->tail) s->tail->next=m; else s->head=m;
    s->tail=m; s->buffered+=n; return true;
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
static u8 icmp_recv(void *arg,struct raw_pcb *pcb,struct pbuf *p,const ip_addr_t *ip) {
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
    if (s->type==LOCAL) unbind(s);
    if (s->peer) { s->peer->peer=NULL; s->peer->eof=true; }
    while (s->incoming) { Socket *next=s->incoming->next; socket_free(s->incoming); s->incoming=next; }
    if (s->tcp) {
        tcp_arg(s->tcp,NULL);
        if (!s->listen) { tcp_recv(s->tcp,NULL); tcp_err(s->tcp,NULL); }
        else tcp_accept(s->tcp,NULL);
        if (tcp_close(s->tcp)!=ERR_OK) tcp_abort(s->tcp);
    }
    if (s->udp) udp_remove(s->udp);
    if (s->raw) raw_remove(s->raw);
    while (s->head) { Packet *next=s->head->next; kfree(s->head); s->head=next; }
    kfree(s);
}
static int store(Socket *s,int flags) {
    int fd=install(SOCK_OBJ,0);
    if (fd<0) { socket_free(s); return fd; }
    Object *o=object(fd,SOCK_OBJ); o->private=s; o->flags=(flags&2048)|2;
    if (flags&0x80000) current->files->cloexec|=1u<<fd;
    return fd;
}
static int create_socket(int type,int flags) {
    Socket *s=kmalloc(sizeof(*s)); if (!s) return -E_NOMEM;
    s->type=type;
    if (type==LOCAL) {
        s->datagram=(flags&15)==DGRAM;
        s->local=s->remote=(LocalName){.addr.family=1,.size=2};
    }
    if (type==STREAM) {
        struct tcp_pcb *tcp=tcp_new(); if (tcp) attach(s,tcp);
    } else if (type==DGRAM) {
        s->udp=udp_new(); if (s->udp) udp_recv(s->udp,datagram,s);
    } else if (type==ICMP) {
        s->raw=raw_new(1); if (s->raw) raw_recv(s->raw,icmp_recv,s);
    }
    if (type!=LOCAL && !s->tcp && !s->udp && !s->raw) { kfree(s); return -E_NOMEM; }
    return store(s,flags);
}
static int put_address(u64 ptr,u64 length,Addr addr) {
    if (!ptr) return 0;
    u32 size;
    if (!copyin(&size,length,4) || !copyout(ptr,&addr,MIN(size,sizeof(addr)))) return -E_FAULT;
    size=sizeof(addr); return copyout(length,&size,4)?0:-E_FAULT;
}
unsigned socket_events(Object *o) {
    Socket *s=o->private;
    if (s->listen) return s->incoming?1:0;
    unsigned ready=(s->head?1:0)|(s->eof?17:0)|(s->error?12:0);
    if (s->type==STREAM && (!s->connected || !s->tcp || !tcp_sndbuf(s->tcp))) return ready;
    if (s->type==LOCAL && s->peer && s->peer->buffered>=131072) return ready;
    return ready|(s->shutdown?0:4);
}
i64 socket_io(Object *o,u64 buf,size_t n,bool write,int flags,u64 addr,u64 len) {
    Socket *s=o->private;
    unsigned nonblock=(flags&64)?2048:o->flags;
    if (!n) return 0;
    if (!vm_check(current->vm,buf,n,write?0:RW)) return -E_FAULT;
    if (!write) {
        Packet *p=s->head;
        if (!p) return s->error?-s->error:s->eof?0:io_wait(nonblock);
        int rc=s->type==LOCAL?put_local(addr,len,&p->local):put_address(addr,len,p->from);
        if (rc) return rc;
        size_t count=MIN(n,p->len-p->off);
        memcpy((void *)buf,p->data+p->off,count);
        if (!(flags&2)) {
            p->off+=count; s->buffered-=count;
            if (s->tcp) tcp_recved(s->tcp,count);
            if (p->off==p->len || s->udp || s->raw || s->datagram) {
                s->buffered-=p->len-p->off; s->head=p->next;
                if (!s->head) s->tail=NULL;
                kfree(p);
            }
        }
        return count;
    }
    if (s->shutdown) return -32;
    if (s->type==LOCAL) {
        Socket *peer=s->peer;
        if (s->datagram && (addr || !peer)) {
            LocalName name=s->remote;
            if (addr) { int rc=local_name(addr,len,&name); if (rc) return rc; }
            if (name.size==2) return -89;
            peer=bound_socket(&name);
            if (!peer || !peer->datagram) return -111;
        }
        if (!peer) return -32;
        if (s->datagram && n>131072) return -90;
        if (!s->datagram) n=MIN(n,131072-peer->buffered);
        if (!n || !enqueue(peer,NULL,(void *)buf,n,(Addr){.family=1})) return io_wait(nonblock);
        peer->tail->local=s->local;
        return n;
    }
    if (s->type==STREAM) {
        if (!s->tcp || !s->connected) return -107;
        n=MIN(n,tcp_sndbuf(s->tcp));
        if (!n) return io_wait(nonblock);
        err_t rc=tcp_write(s->tcp,(void *)buf,n,TCP_WRITE_FLAG_COPY);
        if (rc) return rc==ERR_MEM?io_wait(nonblock):-32;
        tcp_output(s->tcp); return n;
    }
    Addr dst=s->dst;
    if (addr && (len<sizeof(dst) || !copyin(&dst,addr,sizeof(dst)))) return -E_FAULT;
    if (n>1472) return -90;
    ip_addr_t ip={dst.addr};
    struct pbuf *p=pbuf_alloc(PBUF_TRANSPORT,n,PBUF_RAM); if (!p) return -E_NOMEM;
    pbuf_take(p,(void *)buf,n);
    err_t err=s->udp?udp_sendto(s->udp,p,&ip,lwip_ntohs(dst.port)):raw_sendto(s->raw,p,&ip);
    pbuf_free(p); return err?-101:(i64)n;
}
i64 socket_call(Frame *f) {
    int nr=f->rax; u64 a=f->rdi,b=f->rsi,c=f->rdx,d=f->r10,e=f->r8,g=f->r9;
    if (nr==41) {
        int type=b&15;
        if (a==1 && (type==STREAM || type==DGRAM)) return create_socket(LOCAL,b);
        if (a!=2) return -97;
        if (type!=1 && type!=2 && !(type==3 && c==1)) return -93;
        return create_socket(type,b);
    }
    if (nr==53) {
        if (a!=1 || ((b&15)!=STREAM && (b&15)!=DGRAM)) return -97;
        if (!vm_check(current->vm,d,8,RW)) return -E_FAULT;
        int pair[2]; pair[0]=create_socket(LOCAL,b); if (pair[0]<0) return pair[0];
        pair[1]=create_socket(LOCAL,b); if (pair[1]<0) { close_fd(pair[0]); return pair[1]; }
        Socket *left=object(pair[0],SOCK_OBJ)->private,*right=object(pair[1],SOCK_OBJ)->private;
        left->peer=right; right->peer=left; left->connected=right->connected=true;
        copyout(d,pair,8); return 0;
    }
    Object *o=object(a,SOCK_OBJ); if (!o) return -E_BADF;
    Socket *s=o->private;
    if (s->type==LOCAL && (nr==42 || nr==49)) return local_connect(s,b,c,nr==49);
    if (nr==44 || nr==45) return socket_io(o,b,c,nr==44,d,e,g);
    if (nr==46 || nr==47) {
        struct { u64 name,namelen,iov,count,control,clen,flags; } msg;
        if (!copyin(&msg,b,sizeof(msg)) || msg.count>1024) return -E_FAULT;
        i64 total=0;
        for (unsigned i=0;i<msg.count;i++) {
            u64 v[2]; if (!copyin(v,msg.iov+i*16,16)) return -E_FAULT;
            i64 rc=socket_io(o,v[0],v[1],nr==46,c|(total?64:0),msg.name,nr==46?(u32)msg.namelen:b+8);
            if (rc<0) return total?total:rc;
            total+=rc; if ((u64)rc<v[1] || s->udp || s->datagram) break;
        }
        return total;
    }
    if (nr==48) {
        if (b>2) return -E_INVAL;
        if (b!=1) s->eof=true;
        if (b) { s->shutdown=true; if (s->peer) s->peer->eof=true; }
        if (s->tcp && s->connected) tcp_shutdown(s->tcp,b!=1,b!=0);
        return 0;
    }
    if (nr==51 || nr==52) {
        if (s->type==LOCAL) {
            if (nr==52 && !s->connected) return -107;
            return put_local(b,c,nr==51?&s->local:&s->remote);
        }
        Addr out=s->dst;
        if (nr==51 && s->tcp) out=address(s->tcp->local_ip.addr,s->tcp->local_port);
        if (nr==51 && s->udp) out=address(s->udp->local_ip.addr,s->udp->local_port);
        return put_address(b,c,out);
    }
    if (nr==54 || nr==55) {
        int val=0; u32 size=4;
        if (nr==55) {
            if (c==4) { val=s->error; s->error=0; }
            else if (c==3) val=s->type==LOCAL?(s->datagram?DGRAM:STREAM):s->type;
            else if (c==7 || c==8) val=32768;
            else return -92;
            return copyout(d,&val,4) && copyout(e,&size,4)?0:-E_FAULT;
        }
        if (e<4 || !copyin(&val,d,4)) return -E_FAULT;
        if (b==1 && c==2) {
            if (s->tcp) { if (val) ip_set_option(s->tcp,SOF_REUSEADDR); else ip_reset_option(s->tcp,SOF_REUSEADDR); }
            if (s->udp) { if (val) ip_set_option(s->udp,SOF_REUSEADDR); else ip_reset_option(s->udp,SOF_REUSEADDR); }
        } else if (b==6 && c==1 && s->tcp) {
            if (val) tcp_nagle_disable(s->tcp); else tcp_nagle_enable(s->tcp);
        } else if (b==0 && c==2 && s->raw) s->raw->ttl=val;
        else if (b==1 && c==6 && s->raw) ip_set_option(s->raw,SOF_BROADCAST);
        else if (!(b==1 && (c==7 || c==8))) return -92;
        return 0;
    }
    if (nr==50) {
        if (s->type==LOCAL) {
            if (s->datagram || s->local.size==2 || s->connected) return -E_INVAL;
            s->listen=true; s->backlog=MIN(b,32); return 0;
        }
        if (!s->tcp || s->listen) return -E_INVAL;
        struct tcp_pcb *l=tcp_listen_with_backlog(s->tcp,MIN(b,32)); if (!l) return -E_NOMEM;
        s->tcp=l; s->listen=true; tcp_arg(l,s); tcp_accept(l,accepted); return 0;
    }
    if (nr==43 || nr==288) {
        if (!s->listen) return -E_INVAL;
        Socket *conn=s->incoming; if (!conn) return io_wait(o->flags);
        int rc=s->type==LOCAL?put_local(b,c,&conn->remote):put_address(b,c,conn->dst);
        if (rc) return rc;
        s->incoming=conn->next; conn->next=NULL; return store(conn,nr==288?d:0);
    }
    Addr dst; if (c<sizeof(dst) || !copyin(&dst,b,sizeof(dst))) return -E_FAULT;
    if (dst.family!=2) return -97;
    ip_addr_t ip={dst.addr}; u16 port=lwip_ntohs(dst.port);
    if (nr==49) {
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
        if (tcp_connect(s->tcp,&ip,port,connected)!=ERR_OK) return -101;
        s->pending=true;
        if (o->flags&2048) return -115;
    }
    return io_wait(o->flags);
}
