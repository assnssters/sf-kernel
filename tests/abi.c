#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { perror(#x); return 1; } } while (0)
static pthread_mutex_t lock;
static volatile sig_atomic_t alarms;
static void on_alarm(int sig) { if (sig==SIGALRM) alarms++; }
static void *leave_locked(void *unused) {
    (void)unused;
    return (void *)(long)pthread_mutex_lock(&lock);
}
int main(int argc,char **argv) {
    CHECK(getpid()==1);
    if (argc==2 && !strcmp(argv[1],"metadata")) {
        struct stat tool,alias,private;
        CHECK(!stat("/etc/tool",&tool) && !stat("/etc/alias",&alias) && !stat("/etc/private",&private));
        CHECK(tool.st_ino==alias.st_ino && tool.st_nlink==2 && (tool.st_mode&07777)==04110);
        CHECK(tool.st_uid==123 && tool.st_gid==234 && private.st_uid==123 && private.st_gid==234);
        CHECK((private.st_mode&07777)==0 && private.st_size==4 && access("/manifest",F_OK)<0);
        puts("[pass] archive permissions, owners and hardlinks");
        return 0;
    }
    if (argc==2 && !strcmp(argv[1],"reopen")) {
        char data[16]={0}; int fd=open("/saved",O_RDONLY);
        CHECK(fd>=0 && read(fd,data,sizeof(data))==9 && !strcmp(data,"persisted"));
        CHECK(access("/tmp/volatile",F_OK)<0 && errno==ENOENT);
        CHECK(access("/tmp/dir",F_OK)<0 && errno==ENOENT);
        puts("[pass] persisted disk and fresh tmpfs");
        return 0;
    }
    CHECK(argc==3 && !strcmp(argv[1],"from script") && !strcmp(argv[2],"/init"));
    char path[64]={0};
    CHECK(readlink("/proc/self/exe",path,sizeof(path))==14 && !strcmp(path,"/usr/bin/probe"));
    puts("[pass] init, shebang argument and usr-merge");
    DIR *dir=opendir("/"); CHECK(dir);
    const char *expected[]={"dev","proc","sys","tmp"};
    unsigned seen=0;
    for (struct dirent *de;(de=readdir(dir));) {
        for (unsigned i=0;i<4;i++) if (!strcmp(de->d_name,expected[i])) {
            CHECK(!(seen&(1u<<i)) && de->d_type==DT_DIR);
            seen|=1u<<i;
        }
    }
    CHECK(!closedir(dir) && seen==15 && !access("/proc/self/maps",R_OK));
    CHECK(!access("/dev/null",F_OK) && !access("/sys/kernel/arch",F_OK));
    puts("[pass] virtual root entries without duplicate mount points");
    CHECK(!mkdir("/tmp/dir",0700) && !mkdir("/tmp/dir/sub",0700));
    int tmp=open("/tmp/dir/sub/data",O_RDWR|O_CREAT|O_EXCL,0600);
    CHECK(tmp>=0 && write(tmp,"tmp",3)==3 && !symlink("sub/data","/tmp/dir/link"));
    CHECK(!rename("/tmp/dir","/tmp/work") && !access("/tmp/work/link",F_OK));
    CHECK(rmdir("/tmp/work/sub")==-1 && errno==ENOTEMPTY);
    CHECK(!unlink("/tmp/work/sub/data") && pread(tmp,path,3,0)==3 && !memcmp(path,"tmp",3));
    CHECK(!close(tmp) && !rmdir("/tmp/work/sub") && !unlink("/tmp/work/link"));
    CHECK(!rename("/tmp/work","/tmp/dir"));
    CHECK(!mount("none","/mnt","tmpfs",0,NULL) && access("/mnt/disk",F_OK)<0);
    CHECK(!mkdir("/mnt/sub",0700) && !umount("/mnt") && access("/mnt/sub",F_OK)<0 && !access("/mnt/disk",F_OK));
    puts("[pass] nested tmpfs, rename, unlink while open and mount overlay");
    int fd=open("/via-link",O_RDONLY|O_CLOEXEC);
    CHECK(fd>=0 && fcntl(fd,F_GETFD)==FD_CLOEXEC);
    char *data=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE,fd,4096);
    CHECK(data!=MAP_FAILED && !memcmp(data,"SF-data",7));
    data[0]='X'; char c;
    CHECK(pread(fd,&c,1,4096)==1 && c=='S');
    CHECK(mmap(NULL,4096,PROT_NONE,MAP_ANONYMOUS|MAP_PRIVATE,-1,0)!=MAP_FAILED);
    char *moved=mremap(data,4096,8192,MREMAP_MAYMOVE);
    CHECK(moved!=MAP_FAILED && moved!=data && moved[0]=='X' && moved[4096]==0);
    CHECK(munmap(moved,8192)==0);
    puts("[pass] private file offset, mremap move and zero fill");
    struct statfs fs;
    CHECK(fstatfs(fd,&fs)==0 && fs.f_type==0xef53 && fs.f_bfree>0 && fs.f_bfree<fs.f_blocks);
    CHECK(statfs("/proc/self",&fs)==0 && fs.f_type==0x9fa0);
    unsigned long st[32];
    CHECK(syscall(SYS_statx,fd,"",AT_EMPTY_PATH,0x7ff,st)==0 && st[5]==4103);
    int other=open("/file",O_RDONLY),copy=dup(fd);
    CHECK(other>=0 && copy>=0 && flock(fd,LOCK_SH)==0 && close(fd)==0);
    CHECK(flock(other,LOCK_EX|LOCK_NB)<0 && errno==EWOULDBLOCK);
    CHECK(close(copy)==0 && flock(other,LOCK_EX|LOCK_NB)==0 && close(other)==0);
    puts("[pass] statfs, statx and flock lifetime across dup");
    struct rlimit limits,old;
    CHECK(getrlimit(RLIMIT_NOFILE,&limits)==0 && limits.rlim_cur>3);
    limits.rlim_cur=3;
    CHECK(syscall(SYS_prlimit64,0,RLIMIT_NOFILE,&limits,&old)==0);
    CHECK(open("/file",O_RDONLY)<0 && errno==EMFILE && setrlimit(RLIMIT_NOFILE,&old)==0);
    CHECK(prctl(PR_SET_NAME,"abi-probe")==0 && prctl(PR_GET_NAME,path)==0 && !strcmp(path,"abi-probe"));
    CHECK(getrandom(path,32,0)==32 && memcmp(path,path+16,16));
    CHECK(syscall(334,0,0,0,0)<0 && errno==ENOSYS);
    puts("[pass] prlimit64, process name, getrandom and rseq fallback");
    pthread_mutexattr_t attr; pthread_t worker; void *ret;
    CHECK(!pthread_mutexattr_init(&attr) && !pthread_mutexattr_setrobust(&attr,PTHREAD_MUTEX_ROBUST));
    CHECK(!pthread_mutex_init(&lock,&attr) && !pthread_create(&worker,NULL,leave_locked,NULL));
    CHECK(!pthread_join(worker,&ret) && !ret);
    CHECK(pthread_mutex_trylock(&lock)==EOWNERDEAD && !pthread_mutex_consistent(&lock));
    CHECK(!pthread_mutex_unlock(&lock));
    puts("[pass] robust mutex owner death and recovery");
    struct sigaction action={.sa_handler=on_alarm};
    struct itimerval timer={.it_interval={0,50000},.it_value={0,50000}},old_timer;
    CHECK(!sigaction(SIGALRM,&action,NULL) && syscall(SYS_alarm,3)==0);
    CHECK(!getitimer(ITIMER_REAL,&old_timer) && old_timer.it_value.tv_sec>=2);
    CHECK(!setitimer(ITIMER_REAL,&timer,&old_timer) && old_timer.it_value.tv_sec>=2);
    for (int i=1;i<=2;i++) CHECK(poll(NULL,0,1500)<0 && errno==EINTR && alarms==i);
    CHECK(syscall(SYS_alarm,0)==1 && poll(NULL,0,100)==0 && alarms==2);
    puts("[pass] alarm, periodic SIGALRM, poll interruption and disarm");
    fd=open("/saved",O_CREAT|O_EXCL|O_WRONLY,0600);
    CHECK(fd>=0 && write(fd,"persisted",9)==9 && fsync(fd)==0 && close(fd)==0);
    CHECK(open("/tmp/volatile",O_CREAT|O_WRONLY,0600)>=0);
    return 0;
}
