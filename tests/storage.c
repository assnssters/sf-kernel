#define _GNU_SOURCE
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <string.h>
#include <dirent.h>
#include <errno.h>
#define CHECK(x) do { if (!(x)) { perror(#x); return 1; } } while (0)
static char data[65536],copy[sizeof(data)];
int main(int argc,char **argv) {
    struct stat st;
    CHECK(argc==2);
    for (unsigned i=0;i<sizeof(data);i++) data[i]=i*17+i/512;
    CHECK(chdir("/vol")==0);
    if (!strcmp(argv[1],"write")) {
        CHECK(mkdir("test",0750)==0);
        CHECK(chdir("test")==0);
        int fd=open("a",O_CREAT|O_RDWR|O_EXCL,0600);
        CHECK(fd>=0);
        CHECK(write(fd,data,sizeof(data))==sizeof(data));
        CHECK(ftruncate(fd,sizeof(data)-5)==0);
        CHECK(fsync(fd)==0 && close(fd)==0);
        CHECK(rename("a","saved")==0);
        CHECK(link("saved","b")==0 && unlink("b")==0);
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
