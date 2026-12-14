#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#include "pty.h"

#define CHECK(x) do { if (!(x)) { dprintf(2,"FAIL %d %s errno=%d\n",__LINE__,#x,errno); _exit(1); } } while (0)
#include "child_signal.h"
static __thread int local=17;
static volatile sig_atomic_t received;
static void signal_handler(int sig) { received=sig; }
static void *worker(void *p) {
    if (local!=17) return NULL;
    local=41;
    usleep(30000);
    return local==41?p:NULL;
}
int main(int argc,char **argv) {
    struct utsname system;
    CHECK(argc==2 && !strcmp(argv[1],"probe"));
    CHECK(uname(&system)==0 && !strcmp(system.machine,"aarch64"));
    char buf[64];
    CHECK(getrandom(buf,sizeof(buf),0)==sizeof(buf));
    CHECK(signal(SIGUSR1,signal_handler)!=SIG_ERR && raise(SIGUSR1)==0 && received==SIGUSR1);
    puts("[pass] AArch64 args, uname, random, signal and rt_sigreturn");
    int *page=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    CHECK(page!=MAP_FAILED);
    *page=7;
    pid_t child=fork();
    CHECK(child>=0);
    if (!child) {
        *page=13;
        if (mprotect(page,4096,PROT_READ)) _exit(99);
        *(volatile int *)page=0;
        _exit(98);
    }
    int status;
    CHECK(waitpid(child,&status,0)==child && WIFSIGNALED(status) && WTERMSIG(status)==SIGSEGV);
    CHECK(*page==7 && !munmap(page,4096));
    puts("[pass] fork, read-only fault, waitpid and private memory");
    child_signal_check();
    pthread_t thread;
    local=27;
    void *result;
    CHECK(!pthread_create(&thread,NULL,worker,buf));
    CHECK(!pthread_join(thread,&result) && result==buf && local==27);
    puts("[pass] glibc pthread, TLS, timer, futex and join");
    CHECK(!pty_check());
    puts("[pass] PTY isolation, canonical and raw I/O, resize, interrupt and hangup");
    int fd=open("/vol/arm.txt",O_CREAT|O_RDWR|O_TRUNC,0644);
    CHECK(fd>=0 && write(fd,"SF arm64",8)==8 && !fsync(fd));
    CHECK(pread(fd,buf,8,0)==8 && !memcmp(buf,"SF arm64",8));
    close(fd);
    puts("[pass] virtio-mmio ext4 write, sync and read");
    fd=socket(AF_INET,SOCK_DGRAM,0);
    struct ifreq req={.ifr_name="sf0"};
    CHECK(fd>=0 && !ioctl(fd,SIOCGIFMTU,&req) && req.ifr_mtu==1500);
    CHECK(!ioctl(fd,SIOCGIFADDR,&req));
    struct sockaddr_in ip;
    memcpy(&ip,&req.ifr_addr,sizeof(ip));
    CHECK(ip.sin_family==AF_INET && ip.sin_addr.s_addr==inet_addr("10.0.2.15"));
    puts("[pass] ARM64 sf0 MTU and DHCP address via ioctl");
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(4321),.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    CHECK(fd>=0 && !bind(fd,(void *)&addr,sizeof(addr)));
    struct iovec out[]={{"pack",4},{"et",2}},in[]={{buf,3},{buf+3,3}};
    struct msghdr msg={.msg_name=&addr,.msg_namelen=sizeof(addr),.msg_iov=out,.msg_iovlen=2};
    CHECK(sendmsg(fd,&msg,0)==6);
    msg.msg_iov=in;
    CHECK(recvmsg(fd,&msg,0)==6 && !memcmp(buf,"packet",6) && !msg.msg_flags);
    close(fd);
    puts("[pass] lwIP UDP loopback, sendmsg and recvmsg");
    return 0;
}
