#define _GNU_SOURCE
#include <sys/epoll.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <netinet/in.h>
#include <poll.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#define CHECK(x) do { if (!(x)) { perror(#x); return 1; } } while (0)
int main(void) {
    int fd[2]; char text[32];
    CHECK(socketpair(AF_UNIX,SOCK_STREAM|SOCK_CLOEXEC,0,fd)==0);
    struct pollfd p={fd[0],POLLIN,0};
    CHECK(poll(&p,1,20)==0);
    int ep=epoll_create1(0); CHECK(ep>=0);
    struct epoll_event ev={.events=EPOLLIN,.data.u64=123};
    CHECK(epoll_ctl(ep,EPOLL_CTL_ADD,fd[0],&ev)==0);
    CHECK(send(fd[1],"pair",4,0)==4);
    CHECK(epoll_wait(ep,&ev,1,500)==1 && ev.data.u64==123 && ev.events==EPOLLIN);
    CHECK(poll(&p,1,0)==1 && p.revents==POLLIN);
    fd_set r; FD_ZERO(&r); FD_SET(fd[0],&r);
    CHECK(select(fd[0]+1,&r,NULL,NULL,NULL)==1 && FD_ISSET(fd[0],&r));
    CHECK(recv(fd[0],text,sizeof(text),0)==4 && !memcmp(text,"pair",4));
    CHECK(shutdown(fd[1],SHUT_WR)==0 && read(fd[0],text,1)==0);
    close(fd[0]); close(fd[1]); close(ep);
    puts("[pass] socketpair poll select epoll shutdown");
    struct sockaddr_un un={.sun_family=AF_UNIX,.sun_path="/tmp/sf.sock"},peer;
    struct sockaddr *local=(struct sockaddr *)&un;
    int listener=socket(AF_UNIX,SOCK_STREAM,0),client=socket(AF_UNIX,SOCK_STREAM,0);
    CHECK(listener>=0 && client>=0 && bind(listener,local,sizeof(un))==0 && listen(listener,2)==0);
    struct stat st;
    CHECK(stat(un.sun_path,&st)==0 && S_ISSOCK(st.st_mode));
    CHECK(connect(client,local,sizeof(un))==0 && write(client,"local",5)==5);
    int accepted=accept(listener,NULL,NULL);
    socklen_t length=sizeof(peer);
    CHECK(accepted>=0 && getpeername(client,(struct sockaddr *)&peer,&length)==0);
    CHECK(!strcmp(peer.sun_path,un.sun_path) && unlink(un.sun_path)==0 && access(un.sun_path,F_OK)<0);
    CHECK(read(accepted,text,sizeof(text))==5 && !memcmp(text,"local",5));
    close(listener); close(client); close(accepted);
    puts("[pass] AF_UNIX pathname bind listen connect accept unlink");
    un.sun_path[0]=0;
    int dg=socket(AF_UNIX,SOCK_DGRAM,0);
    CHECK(dg>=0 && bind(dg,local,sizeof(un))==0);
    CHECK(sendto(dg,"first",5,0,local,sizeof(un))==5 && sendto(dg,"second",6,0,local,sizeof(un))==6);
    length=sizeof(peer);
    CHECK(recvfrom(dg,text,2,0,(struct sockaddr *)&peer,&length)==2 && !memcmp(text,"fi",2));
    CHECK(length==sizeof(un) && !memcmp(&peer,&un,sizeof(un)));
    CHECK(read(dg,text,sizeof(text))==6 && !memcmp(text,"second",6)); close(dg);
    puts("[pass] AF_UNIX abstract datagrams and truncation");
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK),.sin_port=htons(19010)};
    struct sockaddr *sa=(struct sockaddr *)&addr;
    socklen_t len=sizeof(addr);
    int udp=socket(AF_INET,SOCK_DGRAM,0); CHECK(udp>=0);
    CHECK(bind(udp,sa,len)==0 && sendto(udp,"udp",3,0,sa,len)==3);
    CHECK(recvfrom(udp,text,sizeof(text),0,sa,&len)==3 && !memcmp(text,"udp",3)); close(udp);
    puts("[pass] AF_INET UDP loopback");
    int server=socket(AF_INET,SOCK_STREAM,0),one=1;
    CHECK(server>=0 && setsockopt(server,SOL_SOCKET,SO_REUSEADDR,&one,4)==0);
    CHECK(bind(server,sa,len)==0 && listen(server,4)==0);
    int child=fork(); CHECK(child>=0);
    if (!child) {
        close(server);
        int client=socket(AF_INET,SOCK_STREAM,0);
        CHECK(client>=0 && connect(client,sa,len)==0);
        CHECK(write(client,"client",6)==6 && read(client,text,16)==6 && !memcmp(text,"server",6));
        close(client); _exit(0);
    }
    int conn=accept4(server,sa,&len,SOCK_CLOEXEC); CHECK(conn>=0);
    CHECK(getpeername(conn,sa,&len)==0 && getsockname(conn,sa,&len)==0 && addr.sin_port==htons(19010));
    CHECK(read(conn,text,16)==6 && !memcmp(text,"client",6));
    CHECK(write(conn,"server",6)==6); close(conn); close(server);
    int code; CHECK(waitpid(child,&code,0)==child && !code);
    puts("[pass] TCP bind listen accept4 connect peer local");
    return 0;
}
