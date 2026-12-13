#define _GNU_SOURCE
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/file.h>
#include <sys/vfs.h>
#include <sys/prctl.h>
#include <sys/mount.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <dirent.h>
#include <errno.h>
#define CHECK(x) do { if (!(x)) { perror(#x); return 1; } } while (0)
static char data[65536],copy[sizeof(data)];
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
    CHECK(rmdir("scratch/b")==-1 && errno==ENOTEMPTY);
    CHECK(rename("scratch/b/item","elsewhere")==-1 && errno==EXDEV);
    CHECK(!unlink("scratch/b/item") && pread(fd,copy,3,0)==3 && !memcmp(copy,"ram",3));
    CHECK(umount("scratch")==-1 && errno==EBUSY && !close(fd));
    CHECK(!umount("scratch") && access("scratch/b",F_OK)==-1 && errno==ENOENT);
    fd=open("scratch/file",O_RDONLY);
    CHECK(fd>=0 && read(fd,copy,4)==4 && !memcmp(copy,"disk",4) && !close(fd));
    CHECK(!unlink("scratch/file") && !rmdir("scratch"));
    puts("[pass] tmpfs nested directories, open unlink, unmount restores disk");
    return 0;
}
int main(int argc,char **argv) {
    struct stat st;
    CHECK(argc==2);
    for (unsigned i=0;i<sizeof(data);i++) data[i]=i*17+i/512;
    CHECK(chdir("/vol")==0);
    if (!strcmp(argv[1],"write")) {
        CHECK(!temporary());
        CHECK(mkdir("test",0750)==0);
        CHECK(chdir("test")==0);
        int fd=open("a",O_CREAT|O_RDWR|O_EXCL,0600);
        CHECK(fd>=0);
        CHECK(write(fd,data,sizeof(data))==sizeof(data));
        CHECK(ftruncate(fd,sizeof(data)-5)==0);
        CHECK(fsync(fd)==0 && close(fd)==0);
        CHECK(rename("a","saved")==0);
        CHECK(link("saved","b")==0);
        int first=open("saved",O_RDONLY),other=open("b",O_RDONLY),shared=dup(first);
        CHECK(first>=0 && other>=0 && shared>=0 && !flock(first,LOCK_EX) && !close(first));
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
