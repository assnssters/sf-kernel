#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { perror(#expr); return 1; } } while (0)
static struct sockaddr_in loopback(int port) {
    return (struct sockaddr_in){.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK),.sin_port=htons(port)};
}
static unsigned ipv4(struct sockaddr *sa) {
    struct sockaddr_in addr;
    memcpy(&addr,sa,sizeof(addr));
    return addr.sin_family==AF_INET?addr.sin_addr.s_addr:0;
}
static int interfaces(void) {
    int fd=socket(AF_INET,SOCK_DGRAM,0);
    struct ifreq entries[2]={0};
    struct ifconf list={0};
    CHECK(fd>=0 && !ioctl(fd,SIOCGIFCONF,&list) && list.ifc_len==(int)sizeof(entries));
    list.ifc_req=entries; list.ifc_len--;
    CHECK(!ioctl(fd,SIOCGIFCONF,&list) && list.ifc_len==(int)sizeof(entries[0]) && !entries[1].ifr_name[0]);
    list.ifc_len=sizeof(entries);
    CHECK(!ioctl(fd,SIOCGIFCONF,&list) && list.ifc_len==(int)sizeof(entries));
    CHECK(!strcmp(entries[0].ifr_name,"lo") && ipv4(&entries[0].ifr_addr)==htonl(INADDR_LOOPBACK));
    CHECK(!strcmp(entries[1].ifr_name,"sf0") && ipv4(&entries[1].ifr_addr)==inet_addr("10.0.2.15"));
    struct ifreq req=entries[0];
    CHECK(!ioctl(fd,SIOCGIFFLAGS,&req) && (req.ifr_flags&IFF_LOOPBACK));
    CHECK(!ioctl(fd,SIOCGIFINDEX,&req) && req.ifr_ifindex==1);
    char name[IF_NAMESIZE];
    unsigned index=if_nametoindex("sf0");
    CHECK(index==2 && if_indextoname(index,name) && !strcmp(name,"sf0"));
    req=entries[1];
    CHECK(!ioctl(fd,SIOCGIFMTU,&req) && req.ifr_mtu==1500);
    int flags=IFF_UP|IFF_BROADCAST|IFF_RUNNING;
    CHECK(!ioctl(fd,SIOCGIFFLAGS,&req) && (req.ifr_flags&flags)==flags);
    CHECK(!ioctl(fd,SIOCGIFHWADDR,&req) && req.ifr_hwaddr.sa_family==1);
    CHECK(!memcmp(req.ifr_hwaddr.sa_data,"\x52\x54\x00\x12\x34\x56",6));
    CHECK(!ioctl(fd,SIOCGIFNETMASK,&req) && ipv4(&req.ifr_netmask)==inet_addr("255.255.255.0"));
    CHECK(!ioctl(fd,SIOCGIFBRDADDR,&req) && ipv4(&req.ifr_broadaddr)==inet_addr("10.0.2.255"));
    strcpy(req.ifr_name,"absent");
    CHECK(ioctl(fd,SIOCGIFADDR,&req)==-1 && errno==ENODEV);
    close(fd);
    return 0;
}
static int local_transfer(void) {
    int server=socket(AF_UNIX,SOCK_STREAM,0);
    struct sockaddr_un addr={.sun_family=AF_UNIX,.sun_path="/tmp/sf-ipc"};
    CHECK(server>=0 && !bind(server,(void *)&addr,sizeof(addr)) && !listen(server,4));
    int fd=memfd_create("pixels",MFD_CLOEXEC);
    CHECK(fd>=0 && !ftruncate(fd,8192));
    unsigned *pixels=mmap(NULL,8192,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    CHECK(pixels!=MAP_FAILED);
    pixels[1024]=42;
    close(fd);
    int signal=eventfd(0,EFD_CLOEXEC|EFD_NONBLOCK);
    CHECK(signal>=0);
    char control[CMSG_SPACE(sizeof(int))]={0},ch='p';
    struct iovec v={&ch,1};
    struct msghdr msg={.msg_iov=&v,.msg_iovlen=1,.msg_control=control,.msg_controllen=sizeof(control)};
    struct cmsghdr *c=CMSG_FIRSTHDR(&msg);
    pid_t child=fork();
    CHECK(child>=0);
    if (!child) {
        close(server); close(signal);
        int client=socket(AF_UNIX,SOCK_STREAM,0);
        CHECK(client>=0 && !connect(client,(void *)&addr,sizeof(addr)));
        CHECK(pixels[1024]==42);
        pixels[1024]=43;
        int mem=memfd_create("shm",0);
        CHECK(mem>=0 && !ftruncate(mem,4096) && pwrite(mem,"ok",2,0)==2);
        c->cmsg_level=SOL_SOCKET; c->cmsg_type=SCM_RIGHTS; c->cmsg_len=CMSG_LEN(sizeof(mem));
        memcpy(CMSG_DATA(c),&mem,sizeof(mem));
        CHECK(sendmsg(client,&msg,0)==1);
        close(mem); close(client); _exit(0);
    }
    int peer=accept4(server,NULL,NULL,SOCK_CLOEXEC),status;
    struct ucred id; socklen_t length=sizeof(id);
    CHECK(peer>=0 && getsockopt(peer,SOL_SOCKET,SO_PEERCRED,&id,&length)==0 && id.pid==child);
    CHECK(waitpid(child,&status,0)==child && status==0 && pixels[1024]==43);
    CHECK(recvmsg(peer,&msg,MSG_CMSG_CLOEXEC)==1 && ch=='p' && !msg.msg_flags);
    CHECK(c->cmsg_level==SOL_SOCKET && c->cmsg_type==SCM_RIGHTS && c->cmsg_len==CMSG_LEN(sizeof(int)));
    memcpy(&fd,CMSG_DATA(c),sizeof(fd));
    CHECK(fcntl(fd,F_GETFD)==FD_CLOEXEC);
    char *view=mmap(NULL,4096,PROT_READ,MAP_SHARED,fd,0);
    close(fd);
    CHECK(view!=MAP_FAILED && !memcmp(view,"ok",2));
    eventfd_t value;
    CHECK(eventfd_read(signal,&value)<0 && errno==EAGAIN);
    CHECK(!eventfd_write(signal,7) && !eventfd_read(signal,&value) && value==7);
    munmap(pixels,8192); munmap(view,4096);
    close(signal); close(server); close(peer);
    return 0;
}
static int local_datagrams(void) {
    struct sockaddr_un server={.sun_family=AF_UNIX,.sun_path="/tmp/events"};
    struct sockaddr_un client={.sun_family=AF_UNIX,.sun_path="\0app\0test"},source;
    socklen_t len=sizeof(source),client_size=sizeof(client.sun_family)+9;
    int fd=socket(AF_UNIX,SOCK_DGRAM,0);
    CHECK(fd>=0 && !bind(fd,(void *)&server,sizeof(server)));
    pid_t child=fork();
    CHECK(child>=0);
    if (!child) {
        close(fd);
        int sender=socket(AF_UNIX,SOCK_DGRAM,0);
        CHECK(sender>=0 && !bind(sender,(void *)&client,client_size));
        CHECK(sendto(sender,"one",3,0,(void *)&server,sizeof(server))==3);
        CHECK(!connect(sender,(void *)&server,sizeof(server)));
        CHECK(send(sender,"",0,0)==0);
        int event=eventfd(17,0);
        CHECK(event>=0);
        char control[CMSG_SPACE(sizeof(event))]={0};
        struct iovec v[]={{"two",3},{" parts",6}};
        struct msghdr msg={.msg_iov=v,.msg_iovlen=2,.msg_control=control,.msg_controllen=sizeof(control)};
        struct cmsghdr *c=CMSG_FIRSTHDR(&msg);
        c->cmsg_level=SOL_SOCKET; c->cmsg_type=SCM_RIGHTS; c->cmsg_len=CMSG_LEN(sizeof(event));
        memcpy(CMSG_DATA(c),&event,sizeof(event));
        CHECK(sendmsg(sender,&msg,0)==9);
        _exit(0);
    }
    int status,available;
    CHECK(waitpid(child,&status,0)==child && status==0);
    CHECK(!ioctl(fd,FIONREAD,&available) && available==3);
    char buf[16];
    CHECK(recvfrom(fd,buf,2,MSG_PEEK|MSG_TRUNC,(void *)&source,&len)==3);
    CHECK(len==client_size && !memcmp(&client,&source,len) && !memcmp(buf,"on",2));
    CHECK(recv(fd,buf,1,0)==1 && buf[0]=='o');
    CHECK(!recv(fd,buf,sizeof(buf),0));
    char control[CMSG_SPACE(sizeof(int))];
    struct iovec v[]={{buf,4},{buf+4,4}};
    struct msghdr msg={.msg_iov=v,.msg_iovlen=2,.msg_control=control,.msg_controllen=sizeof(control)};
    CHECK(recvmsg(fd,&msg,MSG_CMSG_CLOEXEC)==8 && (msg.msg_flags&MSG_TRUNC) && !memcmp(buf,"two part",8));
    struct cmsghdr *c=CMSG_FIRSTHDR(&msg);
    CHECK(c && c->cmsg_level==SOL_SOCKET && c->cmsg_type==SCM_RIGHTS);
    int event; eventfd_t value;
    memcpy(&event,CMSG_DATA(c),sizeof(event));
    CHECK(fcntl(event,F_GETFD)==FD_CLOEXEC && !eventfd_read(event,&value) && value==17);
    close(event); close(fd);
    int pair[2];
    CHECK(!socketpair(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK,0,pair));
    CHECK(writev(pair[0],v,2)==8 && recv(pair[1],buf,sizeof(buf),0)==8);
    CHECK(recv(pair[1],buf,sizeof(buf),0)<0 && errno==EAGAIN);
    CHECK(send(pair[1],"12345",5,0)==5 && readv(pair[0],v,2)==5 && !memcmp(buf,"12345",5));
    close(pair[0]); close(pair[1]);
    return 0;
}
static int epoll_rearm(void) {
    int ep=epoll_create1(EPOLL_CLOEXEC),fd=eventfd(1,EFD_NONBLOCK);
    int other=fcntl(fd,F_DUPFD_CLOEXEC,45);
    CHECK(ep>=0 && fd>=0 && other>=45 && fcntl(other,F_GETFD)==FD_CLOEXEC);
    struct epoll_event ev={.events=EPOLLIN|EPOLLET,.data.u64=7},out;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&ev));
    CHECK(!close(fd) && eventfd(0,EFD_NONBLOCK)==fd);
    CHECK(epoll_wait(ep,&out,1,0)==1 && out.data.u64==7 && out.events==EPOLLIN);
    CHECK(!epoll_wait(ep,&out,1,0));
    eventfd_t count;
    CHECK(!eventfd_read(other,&count) && count==1 && !eventfd_write(other,1));
    CHECK(epoll_wait(ep,&out,1,0)==1 && out.data.u64==7);
    CHECK(!close(other) && !eventfd_write(fd,1) && !epoll_wait(ep,&out,1,0));
    ev.events=EPOLLIN|EPOLLONESHOT;
    CHECK(!epoll_ctl(ep,EPOLL_CTL_ADD,fd,&ev));
    CHECK(epoll_wait(ep,&out,1,0)==1 && !epoll_wait(ep,&out,1,0));
    CHECK(!epoll_ctl(ep,EPOLL_CTL_MOD,fd,&ev) && epoll_wait(ep,&out,1,0)==1);
    close(ep); close(fd);
    return 0;
}

static int timers(void) {
    int fd=timerfd_create(CLOCK_REALTIME,TFD_NONBLOCK|TFD_CLOEXEC);
    struct pollfd p={.fd=fd,.events=POLLIN};
    struct itimerspec periodic={{60,0},{60,0}},out,off={0};
    uint64_t count;
    CHECK(fd>=0 && read(fd,&count,8)==-1 && errno==EAGAIN);
    CHECK(!timerfd_settime(fd,TFD_TIMER_ABSTIME|TFD_TIMER_CANCEL_ON_SET,&periodic,NULL));
    CHECK(poll(&p,1,0)==1 && read(fd,&count,8)==8 && count>1);
    CHECK(!timerfd_gettime(fd,&out) && out.it_interval.tv_sec==60 && out.it_value.tv_sec<=60);
    CHECK(!timerfd_settime(fd,0,&off,&out) && out.it_interval.tv_sec==60);
    CHECK(!poll(&p,1,0));
    off.it_value.tv_nsec=30000000;
    CHECK(!timerfd_settime(fd,0,&off,NULL) && poll(&p,1,250)==1);
    CHECK(read(fd,&count,8)==8 && count==1 && !poll(&p,1,0));
    close(fd);
    return 0;
}

int main(void) {
    CHECK(!timers());
    puts("[pass] timerfd absolute periods, disarm and one-shot readiness");
    CHECK(!epoll_rearm());
    puts("[pass] epoll edge, one-shot, high descriptors, duplicate and reuse");
    CHECK(!interfaces());
    puts("[pass] Linux lo and sf0 enumeration, index, flags, MAC, MTU and IPv4");
    CHECK(!local_transfer());
    puts("[pass] Unix listener, peer credentials, SCM_RIGHTS, shared memfd, fork and eventfd");
    CHECK(!local_datagrams());
    puts("[pass] Unix datagrams, abstract sender, zero length, truncation, scatter/gather and SCM_RIGHTS");
    int pair[2];
    char buf[80];
    CHECK(!socketpair(AF_UNIX,SOCK_STREAM,0,pair));
    struct stat st;
    CHECK(!fstat(pair[0],&st) && S_ISSOCK(st.st_mode));
    CHECK(lseek(pair[0],0,SEEK_SET)==-1 && errno==ESPIPE);
    int ep=epoll_create1(EPOLL_CLOEXEC);
    struct epoll_event ev={.events=EPOLLIN,.data.u64=42};
    CHECK(ep>=0 && !epoll_ctl(ep,EPOLL_CTL_ADD,pair[0],&ev));
    CHECK(!epoll_wait(ep,&ev,1,15));
    CHECK(send(pair[1],"local",5,0)==5);
    int available;
    CHECK(!ioctl(pair[0],FIONREAD,&available) && available==5);
    CHECK(epoll_wait(ep,&ev,1,200)==1 && ev.data.u64==42 && ev.events==EPOLLIN);
    CHECK(read(pair[0],buf,6)==5 && !memcmp(buf,"local",5));
    CHECK(!shutdown(pair[1],SHUT_WR) && !read(pair[0],buf,1));
    close(pair[0]); close(pair[1]); close(ep);
    puts("[pass] AF_UNIX socketpair epoll timeout shutdown");

    struct sockaddr_in addr=loopback(0),peer;
    socklen_t len=sizeof(addr);
    int udp=socket(AF_INET,SOCK_DGRAM,0),sender=socket(AF_INET,SOCK_DGRAM,0);
    int errors=1; socklen_t size=sizeof(errors);
    CHECK(!setsockopt(udp,IPPROTO_IP,IP_RECVERR,&errors,size));
    errors=0;
    CHECK(!getsockopt(udp,IPPROTO_IP,IP_RECVERR,&errors,&size) && errors==1);
    CHECK(!bind(udp,(void *)&addr,len) && !getsockname(udp,(void *)&addr,&len) && addr.sin_port);
    CHECK(sendto(sender,"ping",4,0,(void *)&addr,len)==4);
    CHECK(sendto(sender,"more data",9,0,(void *)&addr,len)==9);
    fd_set set; FD_ZERO(&set); FD_SET(udp,&set);
    struct timeval delay={1,0};
    CHECK(select(udp+1,&set,NULL,NULL,&delay)==1 && FD_ISSET(udp,&set));
    CHECK(!ioctl(udp,FIONREAD,&available) && available==4);
    CHECK(recv(udp,buf,sizeof(buf),MSG_ERRQUEUE)==-1 && errno==EAGAIN);
    CHECK(recvfrom(udp,buf,sizeof(buf),0,(void *)&peer,&len)==4 && !memcmp(buf,"ping",4) && peer.sin_port);
    CHECK(recv(udp,buf,sizeof(buf),0)==9 && !memcmp(buf,"more data",9));
    struct iovec out[]={{"hello",5},{NULL,0},{" UDP",4}},in[]={{buf,2},{buf+2,5}};
    struct msghdr msg={.msg_name=&addr,.msg_namelen=len,.msg_iov=out,.msg_iovlen=3};
    CHECK(sendmsg(sender,&msg,0)==9);
    CHECK(!connect(sender,(void *)&addr,len) && writev(sender,out,3)==9);
    CHECK(!send(sender,"",0,0));
    msg=(struct msghdr){.msg_name=&peer,.msg_namelen=len,.msg_iov=in,.msg_iovlen=2};
    CHECK(recvmsg(udp,&msg,MSG_PEEK|MSG_TRUNC)==9 && (msg.msg_flags&MSG_TRUNC));
    CHECK(msg.msg_namelen==len && peer.sin_port && !memcmp(buf,"hello U",7));
    CHECK(recvmsg(udp,&msg,0)==7 && (msg.msg_flags&MSG_TRUNC));
    in[1].iov_len=sizeof(buf)-2;
    CHECK(readv(udp,in,2)==9 && !memcmp(buf,"hello UDP",9));
    CHECK(recv(udp,buf,sizeof(buf),0)==0);
    int enabled=1;
    CHECK(!ioctl(udp,FIONBIO,&enabled) && (fcntl(udp,F_GETFL)&O_NONBLOCK));
    CHECK(recv(udp,buf,sizeof(buf),0)<0 && errno==EAGAIN);
    enabled=0;
    CHECK(!ioctl(udp,FIONBIO,&enabled) && !(fcntl(udp,F_GETFL)&O_NONBLOCK));
    close(udp); close(sender);
    puts("[pass] UDP loopback, select, FIONREAD, scatter/gather, truncation and empty packet");

    addr=loopback(0);
    int listen_fd=socket(AF_INET,SOCK_STREAM,0),client=socket(AF_INET,SOCK_STREAM,0),yes=1;
    CHECK(!setsockopt(listen_fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof(yes)));
    CHECK(!bind(listen_fd,(void *)&addr,len) && !listen(listen_fd,4));
    CHECK(!getsockname(listen_fd,(void *)&addr,&len));
    CHECK(!connect(client,(void *)&addr,len));
    int fd=accept4(listen_fd,(void *)&peer,&len,SOCK_CLOEXEC);
    CHECK(fd>=0 && !getpeername(client,(void *)&peer,&len) && peer.sin_port==addr.sin_port);
    CHECK(send(client,"hi",2,0)==2);
    struct pollfd item={.fd=fd,.events=POLLIN};
    CHECK(poll(&item,1,2000)==1 && (item.revents&POLLIN));
    CHECK(recv(fd,buf,sizeof(buf),0)==2 && !memcmp(buf,"hi",2));
    CHECK(!shutdown(client,SHUT_WR) && read(fd,buf,1)==0);
    close(client); close(fd); close(listen_fd);
    puts("[pass] TCP bind listen connect accept4 getpeername poll FIN");
    return 0;
}
