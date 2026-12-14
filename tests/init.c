#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "pty.h"

#define CHECK(cond) do { if (!(cond)) { dprintf(2,"FAIL init.c line %d errno %d %s\n",__LINE__,errno,#cond); _exit(1); } } while (0)
#include "child_signal.h"
#define SAY(text) write(1,text "\n",sizeof(text))
static volatile sig_atomic_t caught;
static void handler(int sig) { caught = sig; }
static void info_handler(int sig, siginfo_t *info, void *ctx) {
    ucontext_t *uc = ctx;
    if (sig == SIGUSR2 && info->si_signo == sig && info->si_pid == 1 &&
        uc->uc_mcontext.gregs[REG_RIP] && uc->uc_mcontext.gregs[REG_RSP] &&
        uc->uc_mcontext.fpregs && !sigismember(&uc->uc_sigmask,sig)) caught = sig;
}
static void expect(const char *path, const char *data) {
    int fd = openat(AT_FDCWD,path,O_RDONLY);
    CHECK(fd >= 3);
    char buf[64] = {0};
    CHECK(read(fd,buf,sizeof(buf)) == (int)strlen(data));
    CHECK(!strcmp(buf,data));
    CHECK(!close(fd));
}
static void files(void) {
    expect("/disk/probe.txt","ext2 on IDE\n");
    int chain = open("/fat/CHAIN.TXT",O_RDONLY);
    char tail[9] = {0};
    CHECK(chain >= 3 && pread(chain,tail,8,512) == 8 && !strcmp(tail,"cluster5"));
    CHECK(close(chain) == 0);
    SAY("[pass] FAT32 fragmented cluster chain");
    expect("/proc/self/comm","init\n");
    expect("/sys/kernel/arch","x86_64\n");
    int fd = open("/dev/zero",O_RDONLY);
    int word = 99;
    CHECK(fd >= 3 && read(fd,&word,4) == 4 && word == 0);
    CHECK(!close(fd) && read(fd,&word,4) == -1 && errno == EBADF);
    fd = open("/tmp/data",O_RDWR|O_CREAT,0600);
    CHECK(fd >= 3 && write(fd,"test",4) == 4 && lseek(fd,0,SEEK_SET) == 0);
    struct stat st;
    CHECK(!fstat(fd,&st) && st.st_size == 4);
    char buf[5] = {0};
    int second = dup(fd);
    CHECK(read(second,buf,2) == 2 && read(fd,buf+2,2) == 2 && !strcmp(buf,"test"));
    close(second); close(fd);
    DIR *dir = opendir("/bin");
    CHECK(dir);
    int names = 0;
    for (struct dirent *d; (d = readdir(dir));) names += !strcmp(d->d_name,"native.exe") || !strcmp(d->d_name,"check");
    CHECK(names == 2 && !closedir(dir));
    SAY("[pass] VFS ext2 dev proc sys tmp FD getdents64");
}
static void child(int pid, int status) {
    int result = -1;
    CHECK(pid > 0 && waitpid(pid,&result,0) == pid && result == status);
}
static void memory(void) {
    volatile int *p = mmap(NULL,8192,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    CHECK(p != MAP_FAILED && p[1024] == 0);
    p[1024] = 31;
    int pid = fork();
    if (!pid) { p[1024] = 42; _exit(5); }
    child(pid,5 << 8);
    CHECK(p[1024] == 31 && !mprotect((void *)p,4096,PROT_READ));
    pid = fork();
    if (!pid) { *p = 1; _exit(2); }
    child(pid,SIGSEGV);
    CHECK(!mprotect((void *)p,8192,PROT_NONE));
    CHECK(syscall(SYS_write,1,p,4) == -1 && errno == EFAULT);
    CHECK(!mprotect((void *)p,8192,PROT_READ) && p[1024] == 31);
    CHECK(!munmap((void *)p,8192));
    CHECK(syscall(SYS_write,1,(void *)0x100000,4) == -1 && errno == EFAULT);
    SAY("[pass] fork wait mmap mprotect fault containment");
}
static int pages_free(void) {
    char text[24] = {0};
    int fd = open("/sys/kernel/free_pages",O_RDONLY);
    CHECK(fd >= 3 && read(fd,text,sizeof(text)-1) > 0 && !close(fd));
    return atoi(text);
}
static void lifecycle(void) {
    char *argv[] = {"bad",NULL};
    int before = pages_free();
    CHECK(before > 0);
    size_t length = 5*1024*1024;
    char *region = mmap(NULL,length,PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_PRIVATE,-1,0);
    CHECK(region != MAP_FAILED && pages_free() <= before - (int)(length/4096));
    region[0] = 5;
    region[length-1] = 9;
    CHECK(!mprotect(region+4096,length-8192,PROT_NONE));
    CHECK(!munmap(region+4096,length-8192) && region[0] == 5 && region[length-1] == 9);
    CHECK(!munmap(region,length) && pages_free() == before);
    SAY("[pass] munmap reclaims data and empty page tables before exit");
    CHECK(execve("/bin/incomplete.elf",argv,NULL) == -1 && errno == ENOEXEC);
    CHECK(execve("/bin/incomplete.exe",argv,NULL) == -1 && errno == ENOEXEC);
    CHECK(execve("/bin/missing",argv,NULL) == -1 && errno == ENOENT);
    CHECK(getpid() == 1 && before == pages_free());
    SAY("[pass] failed ELF and PE execve preserve process");
    for (int i = 0; i < 32; i++) {
        int pid = fork();
        if (!pid) {
            void *p = mmap(NULL,512*1024,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
            if (p == MAP_FAILED || open("/dev/null",O_WRONLY) < 0) _exit(1);
            /* Keep one child alive across the 500 ms lwIP timer renewal. */
            if (!i && usleep(550000)) _exit(1);
            _exit(0);
        }
        child(pid,0);
        if (!i) CHECK(before == pages_free());
    }
    CHECK(before == pages_free());
    SAY("[pass] 32 fork exit wait cycles reclaim all pages");
}
static int shared;
static _Alignas(16) unsigned char stack[32768];
static int worker(void *arg) {
    int *word = arg;
    __atomic_store_n(word,12,__ATOMIC_RELEASE);
    syscall(SYS_futex,word,1,1,0,0,0);
    return 9;
}
static void *sleeper(void *arg) {
    sleep(2);
    return arg;
}
static void tasks(void) {
    struct sigaction action = {.sa_handler=handler};
    CHECK(!sigaction(SIGUSR1,&action,NULL));
    CHECK(!kill(1,SIGUSR1) && caught == SIGUSR1);
    struct sigaction detailed = {.sa_sigaction=info_handler,.sa_flags=SA_SIGINFO};
    sigset_t set;
    sigemptyset(&set);
    sigaddset(&set,SIGUSR2);
    CHECK(!sigaction(SIGUSR2,&detailed,NULL) && !sigprocmask(SIG_BLOCK,&set,NULL));
    CHECK(!kill(1,SIGUSR2) && caught == SIGUSR1);
    CHECK(!sigprocmask(SIG_UNBLOCK,&set,NULL) && caught == SIGUSR2);
    SAY("[pass] Linux SA_SIGINFO ucontext signal mask");
    int id = clone(worker,stack+sizeof(stack),CLONE_VM|SIGCHLD,&shared);
    CHECK(id > 0);
    long rc = syscall(SYS_futex,&shared,0,0,0,0,0);
    CHECK(!rc || errno == EAGAIN);
    child(id,9 << 8);
    CHECK(shared == 12);
    int group=fork();
    if (!group) {
        pthread_t thread;
        CHECK(!pthread_create(&thread,NULL,sleeper,NULL));
        kill(getpid(),SIGTERM);
        _exit(1);
    }
    child(group,SIGTERM);
    /* A launcher exits after its child. Init must wake for the adopted
     * zombie even while the launcher's own parent is still running. */
    int parent=fork();
    CHECK(parent>=0);
    if (!parent) {
        int launcher=fork();
        if (!launcher) {
            int pipefd[2];
            CHECK(!pipe(pipefd));
            int app=fork();
            CHECK(app>=0);
            if (!app) _exit(42);
            close(pipefd[1]);
            char ch;
            CHECK(!read(pipefd[0],&ch,1));
            _exit(0);
        }
        child(launcher,0);
        usleep(250000);
        _exit(0);
    }
    int result;
    CHECK(wait(&result)>0 && result==(42<<8));
    child(parent,0);
    /* Qt uses FUTEX_WAKE_OP_PRIVATE to release a semaphore and notify its waiter. */
    int semaphore=-2;
    CHECK(!syscall(SYS_futex,&shared,5|128,1,1,&semaphore,(1u<<28)|(2u<<24)|(1u<<12)));
    CHECK(semaphore==-1);
    CHECK(!syscall(SYS_futex,&shared,5|128,1,1,&semaphore,(8u<<28)|(5u<<12)));
    CHECK(semaphore==32);
    const struct timespec timeout = {0,10000000};
    CHECK(syscall(SYS_futex,&shared,0,12,&timeout,0,0) == -1 && errno == ETIMEDOUT);
    SAY("[pass] signals rt_sigreturn clone futex wake timeout");
    int pid = fork();
    struct timespec a, b;
    CHECK(!clock_gettime(CLOCK_MONOTONIC,&a));
    do {
        for (volatile int i = 0; i < 50000; ++i) {}
        CHECK(!clock_gettime(CLOCK_MONOTONIC,&b));
    } while ((b.tv_sec-a.tv_sec)*1000000000+b.tv_nsec-a.tv_nsec < 60000000);
    if (!pid) _exit(0);
    child(pid,0);
    SAY("[pass] timer concurrent processes");
}
static void pty_receive(int master,void *data,size_t len) {
    struct pollfd p={master,POLLIN,0};
    size_t done=0;
    while (done<len) {
        CHECK(poll(&p,1,3000)==1 && (p.revents&POLLIN));
        ssize_t n=read(master,(char *)data+done,len-done);
        CHECK(n>0);
        done+=n;
    }
}
static void windows_console(void) {
    int master=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
    CHECK(master>=0 && !grantpt(master) && !unlockpt(master));
    int other=posix_openpt(O_RDWR|O_NOCTTY|O_NONBLOCK);
    CHECK(other>=0 && !grantpt(other) && !unlockpt(other));
    int slave=ioctl(master,TIOCGPTPEER,O_RDWR|O_NOCTTY);
    int own_number,other_number;
    CHECK(slave>=0 && !ioctl(master,TIOCGPTN,&own_number) && !ioctl(other,TIOCGPTN,&other_number));
    struct winsize size={27,93,0,0};
    CHECK(!ioctl(master,TIOCSWINSZ,&size));
    char data[9000];
    CHECK(write(master,"old\n",4)==4);
    pty_receive(master,data,5);
    CHECK(!memcmp(data,"old\r\n",5));
    int pid=fork();
    if (!pid) {
        int file=open("/tmp/redirected",O_CREAT|O_WRONLY|O_TRUNC,0600);
        CHECK(file>=0 && !close(master) && setsid()==getpid() && !ioctl(slave,TIOCSCTTY,0));
        CHECK(dup2(slave,0)==0 && dup2(file,1)==1 && dup2(slave,2)==2 && !close(file) && !close(slave));
        char own[48],other_path[48],own_env[64],other_env[64];
        snprintf(own,sizeof(own),"SF_OWN_PTS=/dev/pts/%d",own_number);
        snprintf(other_path,sizeof(other_path),"SF_OTHER_PTS=/dev/pts/%d",other_number);
        snprintf(own_env,sizeof(own_env),"%s",own);
        snprintf(other_env,sizeof(other_env),"%s",other_path);
        char *args[]={"/bin/native.exe",NULL},*env[]={"SF_PTY_TEST=1",own_env,other_env,NULL};
        execve(args[0],args,env);
        _exit(127);
    }
    CHECK(pid>0 && !close(slave));
    pty_receive(master,data,1);
    CHECK(data[0]=='R');
    size=(struct winsize){30,107,0,0};
    CHECK(!ioctl(master,TIOCSWINSZ,&size));
    const char text[]="Việt 🌏\nabc\n",expected[]="Việt 🌏\r\nabc\r\n";
    CHECK(write(master,text,sizeof(text)-1)==sizeof(text)-1);
    pty_receive(master,data,sizeof(expected)-1);
    CHECK(!memcmp(data,expected,sizeof(expected)-1));
    pty_receive(master,data,sizeof(data));
    for (unsigned i=0;i<sizeof(data);i++) CHECK(data[i]=='a'+(int)(i%26));
    pty_receive(master,data,2);
    CHECK(data[0]=='A' && data[1]=='C');
    /* Let the worker block in ReadFile while the main thread waits on the event. */
    usleep(50000);
    CHECK(write(master,"\3",1)==1);
    pty_receive(master,data,1);
    CHECK(data[0]=='D' && waitpid(pid,NULL,WNOHANG)==0);
    CHECK(write(master,"\3",1)==1);
    child(pid,0);
    CHECK(!close(other) && !close(master));
    expect("/tmp/redirected","redirected");
    SAY("[pass] Win32 CONIN$ CONOUT$ PTY Unicode, redirection, inherited rights, resize, short writes and Ctrl+C");
    SAY("[pass] Win32 AttachConsole, FreeConsole, process list, pipe preservation and shared Ctrl+C");
}
static void run(char *file, int expected) {
    int pid = fork();
    if (!pid) {
        char *args[] = {file,"exec",NULL};
        char *env[] = {"ABI=linux",NULL};
        execve(file,args,env);
        dprintf(2,"FAIL execve %s errno %d\n",file,errno);
        _exit(127);
    }
    child(pid,expected << 8);
}
int main(void) {
    unsigned short cs;
    __asm__ volatile("mov %%cs,%0" : "=r"(cs));
    CHECK((cs & 3) == 3 && getpid() == 1);
    SAY("[pass] PID 1 musl user space");
    files();
    memory();
    lifecycle();
    tasks();
    child_signal_check();
    CHECK(!pty_check());
    SAY("[pass] PTY isolation, canonical and raw I/O, resize, interrupt and hangup");
    windows_console();
    run("/bin/check",42);
    run("/bin/dynamic",0);
    run("/bin/glibc",0);
    run("/bin/hello.exe",0);
    run("/bin/window.exe",0);
    run("/bin/client.exe",0);
    run("/bin/native.exe",23);
    expect("/tmp/shared.txt","win32");
    SAY("[pass] Windows to Linux shared VFS");
    SAY("ALL TESTS PASSED");
    return 0;
}
