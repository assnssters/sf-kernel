#include "io.h"
#include "virtio.h"
#include "nt_files.h"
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
static SfNic counters;
unsigned short sf_dns_port=53;
bool net_info(u64 out) {
    if (!active) return false;
    counters.address=nic.ip_addr.addr; counters.mask=nic.netmask.addr; counters.gateway=nic.gw.addr;
    counters.dns=dns_getserver(0)->addr; memcpy(counters.mac,nic.hwaddr,6);
    return copyout(out,&counters,sizeof(counters));
}
u32 sys_now(void) { return ticks*(1000/HZ); }
u32 net_random(void) {
    u32 value;
    __asm__ volatile("rdtsc":"=a"(value)::"rdx"); return value;
}
/* With no offloads negotiated, the legacy virtio-net header is ten zero bytes. */
static err_t transmit(struct netif *dev,struct pbuf *p) {
    (void)dev;
    if (p->tot_len>1518) return ERR_BUF;
    counters.tx+=p->tot_len;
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
            counters.rx+=u.len-10;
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
typedef struct Packet { struct Packet *next; Addr from; size_t len,off; u8 data[]; } Packet;
typedef struct Socket {
    int type,error;
    bool connected,pending,eof,listen,shutdown,recverr;
    struct tcp_pcb *tcp;
    struct udp_pcb *udp;
    struct raw_pcb *raw;
    struct Socket *peer,*incoming,*next;
    Packet *head,*tail;
    size_t buffered;
    Addr dst;
} Socket;
enum { STREAM=1,DGRAM=2,RAW=3,LOCAL=4 };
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
    static u64 serial;
    int fd=install(SOCK_OBJ,0);
    if (fd<0) { socket_free(s); return fd; }
    Object *o=object(fd,SOCK_OBJ); o->private=s; o->flags=(flags&2048)|2;
    o->pos=++serial;
    if (flags&0x80000) current->files->cloexec|=1u<<fd;
    return fd;
}
static int create_socket(int type,int flags,unsigned protocol) {
    Socket *s=kmalloc(sizeof(*s)); if (!s) return -E_NOMEM;
    s->type=type;
    if (type==STREAM) {
        struct tcp_pcb *tcp=tcp_new(); if (tcp) attach(s,tcp);
    } else if (type==DGRAM) {
        s->udp=udp_new(); if (s->udp) udp_recv(s->udp,datagram,s);
    } else if (type==RAW) {
        s->raw=raw_new(protocol); if (s->raw) raw_recv(s->raw,raw_received,s);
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
    return ready|(s->shutdown?0:4);
}
i64 socket_io(Object *o,u64 buf,size_t n,bool write,int flags,u64 addr,u64 len) {
    Socket *s=o->private;
    if (s->type!=LOCAL && (!permitted(NETWORK) || (s->raw && !permitted(RAW_SOCKET)))) return -E_ACCES;
    unsigned nonblock=(flags&64)?2048:o->flags;
    if (!write && (flags&0x2000)) return -E_AGAIN; /* no queued ICMP errors */
    if (!n) return 0;
    if (!vm_check(current->vm,buf,n,write?0:RW)) return -E_FAULT;
    if (!write) {
        Packet *p=s->head;
        if (!p) return s->error?-s->error:s->eof?0:io_wait(nonblock);
        int rc=put_address(addr,len,p->from); if (rc) return rc;
        size_t count=MIN(n,p->len-p->off);
        memcpy((void *)buf,p->data+p->off,count);
        if (!(flags&2)) {
            p->off+=count; s->buffered-=count;
            if (s->tcp) tcp_recved(s->tcp,count);
            if (p->off==p->len || s->udp || s->raw) {
                s->buffered-=p->len-p->off; s->head=p->next;
                if (!s->head) s->tail=NULL;
                kfree(p);
            }
        }
        return count;
    }
    if (s->shutdown) return -32;
    if (s->type==LOCAL) {
        if (!s->peer) return -32;
        n=MIN(n,65536);
        if (!enqueue(s->peer,NULL,(void *)buf,n,(Addr){.family=1})) return io_wait(nonblock);
        return n;
    }
    if (s->type==STREAM) {
        if (!s->tcp || !s->connected) return -107;
        n=MIN(n,tcp_sndbuf(s->tcp));
        if (!n || tcp_write(s->tcp,(void *)buf,n,TCP_WRITE_FLAG_COPY)==ERR_MEM) return io_wait(nonblock);
        tcp_output(s->tcp); return n;
    }
    Addr dst=s->dst;
    if (addr && (len<sizeof(dst) || !copyin(&dst,addr,sizeof(dst)))) return -E_FAULT;
    if (dst.family!=2) return -97;
    if (n>(s->raw?1480u:1472u)) return -90;
    ip_addr_t ip={dst.addr};
    struct pbuf *p=pbuf_alloc(PBUF_TRANSPORT,n,PBUF_RAM); if (!p) return -E_NOMEM;
    pbuf_take(p,(void *)buf,n);
    err_t err=s->udp?udp_sendto(s->udp,p,&ip,lwip_ntohs(dst.port)):raw_sendto(s->raw,p,&ip);
    pbuf_free(p); return err?-101:(i64)n;
}
i64 socket_call(Frame *f) {
    int nr=f->rax; u64 a=f->rdi,b=f->rsi,c=f->rdx,d=f->r10,e=f->r8,g=f->r9;
    if (nr==41) {
        if (a!=2) return -97;
        int type=b&15;
        if (!permitted(NETWORK) || (type==RAW && !permitted(RAW_SOCKET))) return -E_ACCES;
        if ((type!=STREAM && type!=DGRAM && type!=RAW) || (type==RAW && (!c || c>254)) ||
            (type==STREAM && c && c!=6) || (type==DGRAM && c && c!=17)) return -93;
        return create_socket(type,b,c);
    }
    if (nr==53) {
        if (a!=1 || (b&15)!=1) return -97;
        if (!vm_check(current->vm,d,8,RW)) return -E_FAULT;
        int pair[2]; pair[0]=create_socket(LOCAL,b,0); if (pair[0]<0) return pair[0];
        pair[1]=create_socket(LOCAL,b,0); if (pair[1]<0) { close_fd(pair[0]); return pair[1]; }
        Socket *left=object(pair[0],SOCK_OBJ)->private,*right=object(pair[1],SOCK_OBJ)->private;
        left->peer=right; right->peer=left; copyout(d,pair,8); return 0;
    }
    Object *o=object(a,SOCK_OBJ); if (!o) return -E_BADF;
    Socket *s=o->private;
    if (nr==44 || nr==45) return socket_io(o,b,c,nr==44,d,e,g);
    if (s->type!=LOCAL && (!permitted(NETWORK) || (s->raw && !permitted(RAW_SOCKET)))) return -E_ACCES;
    if (nr==46 || nr==47) {
        struct { u64 name,namelen,iov,count,control,clen,flags; } msg;
        if (!copyin(&msg,b,sizeof(msg)) || msg.count>1024) return -E_FAULT;
        i64 total=0;
        for (unsigned i=0;i<msg.count;i++) {
            u64 v[2]; if (!copyin(v,msg.iov+i*16,16)) return -E_FAULT;
            i64 rc=socket_io(o,v[0],v[1],nr==46,c|(total?64:0),msg.name,nr==46?(u32)msg.namelen:b+8);
            if (rc<0) return total?total:rc;
            total+=rc; if ((u64)rc<v[1] || s->udp) break;
        }
        return total;
    }
    if (nr==48) {
        if (b>2) return -E_INVAL;
        if (b!=1) s->eof=true;
        if (b) { s->shutdown=true; if (s->peer) s->peer->eof=true; }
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
        if (nr==55) {
            if (b==0 && c==11 && s->udp) val=s->recverr;
            else if (b==0 && c==2 && s->raw) val=s->raw->ttl;
            else if (b==1 && c==4) { val=s->error; s->error=0; }
            else if (b==1 && c==3) val=s->type;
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
        struct tcp_pcb *l=tcp_listen_with_backlog(s->tcp,MIN(b,32)); if (!l) return -E_NOMEM;
        s->tcp=l; s->listen=true; tcp_arg(l,s); tcp_accept(l,accepted); return 0;
    }
    if (nr==43 || nr==288) {
        if (!s->listen) return -E_INVAL;
        Socket *conn=s->incoming; if (!conn) return io_wait(o->flags);
        int rc=put_address(b,c,conn->dst); if (rc) return rc;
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
