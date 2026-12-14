/* Shared Linux ABI regression, built with x86-64 musl and AArch64 glibc. */
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <termios.h>

static volatile sig_atomic_t resized;
static void resized_handler(int sig) { resized=sig; }

#define PTY_CHECK(cond) do { if (!(cond)) { dprintf(2,"FAIL pty.h %d errno %d %s\n",__LINE__,errno,#cond); return 1; } } while (0)
static int pty_check(void) {
    int master=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
    PTY_CHECK(master>=0);
    char path[64],data[32];
    PTY_CHECK(!ptsname_r(master,path,sizeof(path)) && !strncmp(path,"/dev/pts/",9));
    PTY_CHECK(open(path,O_RDWR)<0 && errno==EIO);
    PTY_CHECK(!grantpt(master) && !unlockpt(master));
    int slave=open(path,O_RDWR|O_NOCTTY|O_NONBLOCK);
    PTY_CHECK(slave>=0 && isatty(slave) && ttyname(slave) && !strcmp(ttyname(slave),path));
    int second=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
    PTY_CHECK(second>=0 && !unlockpt(second));
    int peer=ioctl(second,TIOCGPTPEER,O_RDWR|O_NOCTTY|O_NONBLOCK|O_CLOEXEC);
    PTY_CHECK(peer>=0 && (fcntl(peer,F_GETFD)&FD_CLOEXEC));
    struct pollfd fds[]={{slave,POLLIN,0},{master,POLLIN,0},{peer,POLLIN,0},{second,POLLIN,0}};
    PTY_CHECK(write(master,"ab\177c",4)==4 && poll(fds,4,0)==1 && fds[1].revents==POLLIN);
    PTY_CHECK(read(slave,data,sizeof(data))<0 && errno==EAGAIN && write(master,"\r",1)==1);
    PTY_CHECK(read(slave,data,sizeof(data))==3 && !memcmp(data,"ac\n",3));
    PTY_CHECK(read(master,data,sizeof(data))==8 && !memcmp(data,"ab\b \bc\r\n",8));
    struct termios mode;
    PTY_CHECK(!tcgetattr(peer,&mode));
    cfmakeraw(&mode);
    PTY_CHECK(!tcsetattr(peer,TCSANOW,&mode) && write(second,"\0\3\r\n",4)==4);
    PTY_CHECK(poll(fds,4,0)==1 && fds[2].revents==POLLIN);
    PTY_CHECK(read(peer,data,sizeof(data))==4 && !memcmp(data,"\0\3\r\n",4));
    struct iovec iov[]={{data,4},{data+4,4}};
    PTY_CHECK(!fcntl(peer,F_SETFL,0) && write(second,"test",4)==4);
    PTY_CHECK(readv(peer,iov,2)==4 && !memcmp(data,"test",4));
    PTY_CHECK(write(peer,"\n",1)==1 && !close(peer));
    PTY_CHECK(poll(fds+3,1,0)==1 && (fds[3].revents&POLLHUP));
    PTY_CHECK(read(second,data,1)==1 && data[0]=='\n' && read(second,data,1)<0 && errno==EIO);
    PTY_CHECK(!close(second));
    pid_t child=fork();
    PTY_CHECK(child>=0);
    if (!child) {
        if (close(master) || setsid()!=getpid() || open("/dev/tty",O_RDWR)>=0 || errno!=ENXIO ||
            ioctl(slave,TIOCSCTTY,0) || tcsetpgrp(slave,getpgrp())) _exit(11);
        int tty=open("/dev/tty",O_RDWR);
        if (tty<0 || tcgetpgrp(tty)!=getpgrp() || tcgetsid(tty)!=getsid(0) ||
            signal(SIGWINCH,resized_handler)==SIG_ERR || write(tty,"R",1)!=1) _exit(12);
        struct winsize size;
        while (!resized) usleep(1000);
        if (resized!=SIGWINCH || ioctl(tty,TIOCGWINSZ,&size) || size.ws_col!=93 || size.ws_row!=27 ||
            write(tty,"W",1)!=1) _exit(13);
        for (;;) sleep(1);
    }
    struct winsize size={27,93,0,0};
    PTY_CHECK(poll(fds+1,1,2000)==1 && read(master,data,1)==1 && data[0]=='R');
    PTY_CHECK(tcgetpgrp(master)==child && tcgetsid(master)==child);
    PTY_CHECK(tcsetpgrp(slave,getpgrp())<0 && errno==ENOTTY);
    PTY_CHECK(setpgid(child,getpgrp())<0 && errno==EPERM);
    PTY_CHECK(!ioctl(master,TIOCSWINSZ,&size));
    PTY_CHECK(poll(fds+1,1,2000)==1 && read(master,data,1)==1 && data[0]=='W');
    int status;
    PTY_CHECK(write(master,"\3",1)==1 && waitpid(child,&status,0)==child);
    PTY_CHECK(WIFSIGNALED(status) && WTERMSIG(status)==SIGINT);
    PTY_CHECK(read(master,data,sizeof(data))==2 && !memcmp(data,"^C",2));
    PTY_CHECK(tcgetsid(master)<0 && errno==ENOTTY);
    int duplicate=dup(master);
    PTY_CHECK(duplicate>=0 && !close(master) && !access(path,F_OK) && !close(duplicate));
    PTY_CHECK(access(path,F_OK)<0 && errno==ENOENT && !read(slave,data,1));
    PTY_CHECK(write(slave,"x",1)<0 && errno==EIO && !close(slave));
    return 0;
}
#undef PTY_CHECK
