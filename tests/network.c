#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define CHECK(expr) do { if (!(expr)) { perror(#expr); return 1; } } while (0)
static struct sockaddr_in loopback(int port) {
    return (struct sockaddr_in){.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK),.sin_port=htons(port)};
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
int main(void) {
    CHECK(!local_transfer());
    puts("[pass] Unix listener, peer credentials, SCM_RIGHTS, shared memfd, fork and eventfd");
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
    fd_set set; FD_ZERO(&set); FD_SET(udp,&set);
    struct timeval delay={1,0};
    CHECK(select(udp+1,&set,NULL,NULL,&delay)==1 && FD_ISSET(udp,&set));
    CHECK(recv(udp,buf,sizeof(buf),MSG_ERRQUEUE)==-1 && errno==EAGAIN);
    CHECK(recvfrom(udp,buf,sizeof(buf),0,(void *)&peer,&len)==4 && !memcmp(buf,"ping",4) && peer.sin_port);
    close(udp); close(sender);
    puts("[pass] UDP loopback sendto recvfrom select");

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
