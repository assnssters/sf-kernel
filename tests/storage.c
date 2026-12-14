#define _GNU_SOURCE
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/file.h>
#include <sys/vfs.h>
#include <sys/prctl.h>
#include <sys/mount.h>
#include <sys/mman.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <dirent.h>
#include <errno.h>
#define CHECK(x) do { if (!(x)) { perror(#x); return 1; } } while (0)
static char data[65536],copy[sizeof(data)];
static int discovery(void) {
    int fd=open("/dev/vda",O_RDONLY);
    unsigned long long bytes;
    unsigned sector;
    CHECK(fd>=0 && !ioctl(fd,0x80081272,&bytes) && bytes==8192*4096);
    CHECK(!ioctl(fd,0x1268,&sector) && sector==512);
    CHECK(pread(fd,copy,2,1024+56)==2 && !memcmp(copy,"\x53\xef",2));
    char path[80]; snprintf(path,sizeof(path),"/proc/self/fd/%d",fd);
    CHECK(readlink(path,copy,sizeof(copy))==8 && !memcmp(copy,"/dev/vda",8));
    CHECK(!close(fd) && readlink(path,copy,sizeof(copy))==-1 && errno==ENOENT);
    CHECK(open("/dev/vda",O_WRONLY)==-1);
    fd=open("/dev/fb0",O_RDONLY);
    unsigned v[40],f[20];
    CHECK(fd>=0 && !ioctl(fd,0x4600,v) && !ioctl(fd,0x4602,f));
    CHECK(v[0]>=480 && v[1]>=320 && v[6]==32 && f[12]==4*v[2] && f[6]==f[12]*v[1]);
    CHECK(read(fd,copy,16)==16 && !close(fd) && open("/dev/fb0",O_RDWR)==-1);
    int channel[2]; CHECK(!pipe(channel));
    int child=fork(); CHECK(child>=0);
    if (!child) { close(channel[1]); _exit(read(channel[0],copy,1)!=0); }
    snprintf(path,sizeof(path),"/proc/%d/task/%d/status",child,child);
    fd=open(path,O_RDONLY); CHECK(fd>=0 && read(fd,copy,16)==16);
    int status; CHECK(!close(channel[1]) && waitpid(child,&status,0)==child && !status);
    CHECK(access(path,F_OK)<0 && errno==ENOENT && read(fd,copy,16)<0);
    CHECK(!close(fd) && !close(channel[0]));
    return 0;
}
static int mappings(void) {
    int fd=open("pages",O_CREAT|O_RDWR,0600);
    CHECK(fd>=0 && !ftruncate(fd,16384));
    char *p=mmap(NULL,12288,PROT_READ|PROT_WRITE,MAP_SHARED,fd,4096);
    CHECK(p!=MAP_FAILED && !munmap(p+4096,4096));
    p[0]='A'; p[8192]='B';
    CHECK(!munmap(p,4096) && !msync(p+8192,4096,MS_SYNC));
    CHECK(pread(fd,copy,1,4096)==1 && copy[0]=='A');
    CHECK(pread(fd,copy,1,12288)==1 && copy[0]=='B' && !close(fd));
    fd=open("pages.new",O_CREAT|O_RDWR,0600);
    CHECK(fd>=0 && write(fd,"new",3)==3 && !rename("pages.new","pages"));
    p[8192]='C'; CHECK(!munmap(p+8192,4096));
    CHECK(pread(fd,copy,3,0)==3 && !memcmp(copy,"new",3) && !close(fd) && !unlink("pages"));
    p=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED|MAP_ANONYMOUS,-1,0);
    CHECK(p!=MAP_FAILED && !p[0]);
    int status,child=fork(); CHECK(child>=0);
    if (!child) { p[0]='Z'; _exit(0); }
    CHECK(waitpid(child,&status,0)==child && !status && p[0]=='Z' && !munmap(p,4096));
    return 0;
}
static int temporary(void) {
    struct statfs fs;
    struct stat st;
    CHECK(!mkdir("scratch",0755));
    int fd=open("scratch/file",O_CREAT|O_WRONLY,0644);
    CHECK(fd>=0 && write(fd,"disk",4)==4 && !close(fd));
    CHECK(!mount("none","scratch","tmpfs",0,NULL));
    CHECK(!statfs("scratch",&fs) && fs.f_type==0x01021994);
    CHECK(access("scratch/file",F_OK)==-1 && errno==ENOENT);
    CHECK(!mkdir("scratch/a",0700));
    fd=open("scratch/a/item",O_CREAT|O_RDWR,0600);
    CHECK(fd>=0 && write(fd,"ram",3)==3 && !fchmod(fd,0640));
    CHECK(!symlink("item","scratch/a/link") && !rename("scratch/a","scratch/b"));
    CHECK(!stat("scratch/b/link",&st) && (st.st_mode&0777)==0640 && st.st_size==3);
    CHECK(pwrite(fd,"end",3,256*1024)==3);
    CHECK(pread(fd,copy,4,256*1024-1)==4 && !memcmp(copy,"\0end",4));
    CHECK(rmdir("scratch/b")==-1 && errno==ENOTEMPTY);
    CHECK(rename("scratch/b/item","elsewhere")==-1 && errno==EXDEV);
    CHECK(!unlink("scratch/b/item") && pread(fd,copy,3,0)==3 && !memcmp(copy,"ram",3));
    CHECK(!ftruncate(fd,2) && !ftruncate(fd,4) && pread(fd,copy,4,0)==4 && !memcmp(copy,"ra\0\0",4));
    CHECK(umount("scratch")==-1 && errno==EBUSY && !close(fd));
    CHECK(!umount("scratch") && access("scratch/b",F_OK)==-1 && errno==ENOENT);
    fd=open("scratch/file",O_RDONLY);
    CHECK(fd>=0 && read(fd,copy,4)==4 && !memcmp(copy,"disk",4) && !close(fd));
    CHECK(!unlink("scratch/file") && !rmdir("scratch"));
    puts("[pass] tmpfs nested directories, open unlink, unmount restores disk");
    return 0;
}
static int package_files(void) {
    int old=open("status",O_RDWR|O_CREAT,0600),next=open("status.new",O_RDWR|O_CREAT,0600);
    CHECK(old>=0 && next>=0 && write(old,"old",3)==3 && write(next,"new",3)==3);
    CHECK(!syscall(SYS_sync_file_range,next,0,3,7));
    CHECK(syscall(SYS_renameat2,AT_FDCWD,"status.new",AT_FDCWD,"status",1)==-1 && errno==EEXIST);
    CHECK(!rename("status.new","status") && pread(old,copy,3,0)==3 && !memcmp(copy,"old",3));
    CHECK(pread(next,copy,3,0)==3 && !memcmp(copy,"new",3));
    CHECK(!close(old) && !close(next));
    int removed=open("removed",O_RDWR|O_CREAT,0600);
    CHECK(removed>=0 && write(removed,"old",3)==3 && !unlink("removed"));
    struct stat detached;
    CHECK(!fstat(removed,&detached) && !detached.st_nlink && detached.st_size==3);
    int replacement=open("removed",O_RDWR|O_CREAT|O_EXCL,0600);
    CHECK(replacement>=0 && write(replacement,"new",3)==3 && pwrite(removed,"!",1,3)==1);
    CHECK(pread(removed,copy,4,0)==4 && !memcmp(copy,"old!",4) && !close(removed));
    CHECK(pread(replacement,copy,4,0)==3 && !memcmp(copy,"new",3) && !close(replacement) && !unlink("removed"));
    removed=open("primary",O_RDWR|O_CREAT|O_EXCL,0600);
    CHECK(removed>=0 && write(removed,"one",3)==3 && !link("primary","alias") && !unlink("primary"));
    int alias=open("alias",O_RDWR);
    CHECK(alias>=0 && pwrite(removed,"two",3,0)==3 && pread(alias,copy,3,0)==3 && !memcmp(copy,"two",3));
    CHECK(pwrite(alias,"!",1,3)==1 && pread(removed,copy,4,0)==4 && !memcmp(copy,"two!",4));
    CHECK(!fstat(removed,&detached) && detached.st_nlink==1 && detached.st_size==4);
    CHECK(!ftruncate(removed,3) && !fchmod(removed,0640) && !fchown(removed,123,234));
    CHECK(!stat("alias",&detached) && detached.st_size==3 && (detached.st_mode&0777)==0640);
    CHECK(detached.st_uid==123 && detached.st_gid==234);
    CHECK(!unlink("alias") && !fstat(removed,&detached) && !detached.st_nlink);
    CHECK(pwrite(removed,"?",1,3)==1 && pread(alias,copy,4,0)==4 && !memcmp(copy,"two?",4));
    CHECK(!ftruncate(alias,2) && !ftruncate(removed,5) && pread(alias,copy,5,0)==5 && !memcmp(copy,"tw\0\0\0",5));
    CHECK(!close(alias) && !close(removed));
    puts("[pass] unlink preserves the open file independently of its replacement");
    int fd=open("status",O_RDWR);
    CHECK(fd>=0 && read(fd,copy,3)==3 && !memcmp(copy,"new",3));
    off_t from=1,to=2;
    CHECK(syscall(SYS_copy_file_range,fd,&from,fd,&to,2,0)==-1 && errno==EINVAL);
    CHECK(from==1 && to==2 && lseek(fd,0,SEEK_CUR)==3);
    to=3;
    CHECK(syscall(SYS_copy_file_range,fd,&from,fd,&to,20,0)==2 && from==3 && to==5);
    CHECK(syscall(SYS_copy_file_range,fd,&from,fd,&to,2,0)==2 && from==5 && to==7);
    CHECK(lseek(fd,0,SEEK_CUR)==3 && pread(fd,copy,7,0)==7 && !memcmp(copy,"newewew",7));
    int ram=open("/tmp/status",O_RDWR|O_CREAT,0600);
    CHECK(ram>=0 && syscall(SYS_copy_file_range,fd,NULL,ram,NULL,100,0)==4);
    CHECK(syscall(SYS_copy_file_range,fd,NULL,ram,NULL,100,0)==0);
    CHECK(lseek(ram,0,SEEK_CUR)==4 && pread(ram,copy,4,0)==4 && !memcmp(copy,"ewew",4));
    CHECK(!close(ram) && !unlink("/tmp/status"));
    void *map=mmap(NULL,3,PROT_READ,MAP_SHARED,fd,0);
    CHECK(map!=MAP_FAILED && !memcmp(map,"new",3) && !munmap(map,3));
    char *shared=mmap(NULL,7,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);
    CHECK(shared!=MAP_FAILED);
    int writer=fork(); CHECK(writer>=0);
    if (!writer) { shared[1]='X'; _exit(0); }
    int status;
    CHECK(waitpid(writer,&status,0)==writer && !status && shared[1]=='X');
    shared[6]='Y';
    CHECK(!msync(shared,7,MS_SYNC) && !munmap(shared,7));
    CHECK(pread(fd,copy,7,0)==7 && !memcmp(copy,"nXweweY",7));
    struct flock lock={.l_type=F_WRLCK,.l_whence=SEEK_SET};
    CHECK(!fcntl(fd,F_SETLK,&lock));
    int pid=fork(); CHECK(pid>=0);
    if (!pid) {
        if (fcntl(fd,F_GETLK,&lock) || lock.l_type!=F_WRLCK || lock.l_pid!=getppid()) _exit(1);
        _exit(fcntl(fd,F_SETLK,&lock)==-1 && errno==EAGAIN?0:1);
    }
    int result;
    CHECK(waitpid(pid,&result,0)==pid && result==0);
    lock.l_type=F_UNLCK;
    lock.l_start=120; lock.l_len=8;
    CHECK(!fcntl(fd,F_SETLK,&lock));
    pid=fork(); CHECK(pid>=0);
    if (!pid) {
        lock.l_type=F_WRLCK;
        if (fcntl(fd,F_SETLK,&lock)) _exit(1);
        lock.l_start=119;
        if (fcntl(fd,F_GETLK,&lock) || lock.l_type!=F_WRLCK || lock.l_start || lock.l_len!=120) _exit(2);
        lock.l_start=127; lock.l_len=2;
        if (fcntl(fd,F_GETLK,&lock) || lock.l_type!=F_WRLCK || lock.l_start!=128 || lock.l_len) _exit(3);
        _exit(0);
    }
    CHECK(waitpid(pid,&result,0)==pid && !result);
    lock.l_start=lock.l_len=0;
    CHECK(!fcntl(fd,F_SETLK,&lock) && !close(fd) && !unlink("status"));
    int pipefd[2]; struct stat st;
    CHECK(!pipe(pipefd) && fstat(pipefd[0],&st)==0 && S_ISFIFO(st.st_mode));
    CHECK(lseek(pipefd[0],1,SEEK_CUR)==-1 && errno==ESPIPE);
    CHECK(!close(pipefd[0]) && !close(pipefd[1]));
    struct timespec wall,mono;
    CHECK(!clock_getres(CLOCK_REALTIME,&wall) && wall.tv_sec==0 && wall.tv_nsec==10000000);
    CHECK(!clock_gettime(CLOCK_REALTIME,&wall) && !clock_gettime(CLOCK_MONOTONIC,&mono));
    CHECK(wall.tv_sec>1700000000 && mono.tv_sec<wall.tv_sec && time(NULL)>=wall.tv_sec);
    puts("[pass] package locks, rename replacement, pipe, mmap, sync and RTC");
    return 0;
}
int main(int argc,char **argv) {
    struct stat st;
    CHECK(argc==2);
    for (unsigned i=0;i<sizeof(data);i++) data[i]=i*17+i/512;
    CHECK(chdir("/vol")==0);
    if (!strcmp(argv[1],"write")) {
        CHECK(!discovery() && !mappings());
        CHECK(!temporary());
        CHECK(mkdir("test",0750)==0);
        CHECK(chdir("test")==0);
        CHECK(!package_files());
        int fd=open("a",O_CREAT|O_RDWR|O_EXCL,0600);
        CHECK(fd>=0);
        CHECK(write(fd,data,sizeof(data))==sizeof(data));
        CHECK(ftruncate(fd,sizeof(data)-5)==0);
        CHECK(fsync(fd)==0 && close(fd)==0);
        CHECK(rename("a","saved")==0);
        CHECK(link("saved","b")==0);
        int first=open("saved",O_RDONLY),other=open("b",O_RDONLY),shared=dup(first);
        CHECK(first>=0 && other>=0 && shared>=0 && !flock(first,LOCK_EX) && !close(first));
        CHECK(ftruncate(shared,0)==-1 && errno==EINVAL);
        CHECK(flock(other,LOCK_NB|LOCK_SH)==-1 && errno==EAGAIN);
        CHECK(!close(shared) && !flock(other,LOCK_NB|LOCK_SH) && !close(other) && !unlink("b"));
        struct statfs fs;
        CHECK(!statfs(".",&fs) && fs.f_type==0xef53 && fs.f_bsize==4096 && fs.f_blocks==8192 && fs.f_bfree>0);
        CHECK(!statfs("/proc",&fs) && fs.f_type==0x9fa0);
        char comm[16];
        CHECK(!prctl(PR_SET_NAME,"volume") && !prctl(PR_GET_NAME,comm) && !strcmp(comm,"volume"));
        CHECK(!prctl(PR_CAPBSET_READ,40) && prctl(PR_CAPBSET_READ,41)==-1 && errno==EINVAL);
        puts("[pass] flock hardlink dup release, statfs and prctl");
        CHECK(symlink("saved","rel")==0 && symlink("/vol/test/rel","abs")==0);
        fd=open("abs",O_APPEND|O_WRONLY);
        CHECK(fd>=0 && write(fd,data+sizeof(data)-5,5)==5 && close(fd)==0);
        CHECK(chmod("saved",0640)==0 && chown("saved",123,234)==0);
        const struct timeval times[2]={{111,0},{222,0}};
        CHECK(utimes("saved",times)==0);
        CHECK(mkdir("temp",0700)==0 && rmdir("temp")==0);
        sync();
        puts("[pass] persistent write and sync");
    } else {
        CHECK(chdir("test")==0);
        CHECK(stat("abs",&st)==0 && st.st_size==sizeof(data));
        CHECK(st.st_uid==123 && st.st_gid==234 && (st.st_mode&0777)==0640 && st.st_mtime==222);
        CHECK(lstat("rel",&st)==0 && S_ISLNK(st.st_mode));
        CHECK(readlink("rel",copy,64)==5 && !memcmp(copy,"saved",5));
        CHECK(access("b",0)==-1 && errno==ENOENT);
        int fd=open("abs",O_RDONLY);
        CHECK(fd>=0 && read(fd,copy,sizeof(copy))==sizeof(copy) && !memcmp(data,copy,sizeof(data)));
        CHECK(close(fd)==0);
        DIR *dir=opendir("."); CHECK(dir);
        int found=0;
        for (struct dirent *d;(d=readdir(dir));) if (!strcmp(d->d_name,"saved")) found++;
        CHECK(found==1 && closedir(dir)==0);
        puts("[pass] 65536 bytes metadata links after reboot");
    }
    return 0;
}
