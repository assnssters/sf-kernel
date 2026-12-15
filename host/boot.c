/* Linux sessions use the same init and X11 programs as the SF boot archive.
 * Unpack only the flat, private SF directories outside the writable root. */
#include "sf.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static size_t field(const char *s) {
    size_t n=0;
    for (int i=0;i<8;i++) {
        unsigned digit;
        if (s[i]>='0' && s[i]<='9') digit=s[i]-'0';
        else if ((s[i]|32)>='a' && (s[i]|32)<='f') digit=(s[i]|32)-'a'+10;
        else return SIZE_MAX;
        n=n*16+digit;
    }
    return n;
}
static int install(int dir,const char *name,unsigned mode,const char *data,size_t len) {
    if (S_ISLNK(mode)) {
        if (len!=strlen("/.sfbin/busybox") || memcmp(data,"/.sfbin/busybox",len)) return 0;
        return symlinkat("busybox",dir,name)<0?errno:0;
    }
    if (!S_ISREG(mode)) return EINVAL;
    int fd=openat(dir,name,O_WRONLY|O_CREAT|O_EXCL|O_NOFOLLOW|O_CLOEXEC,mode&0755);
    if (fd<0) return errno;
    int rc=write(fd,data,len)==(ssize_t)len?0:EIO;
    if (close(fd) && !rc) rc=errno;
    return rc;
}
int boot_extract(const void *archive,size_t size,const char *work) {
    const char *p=archive;
    int dir=open(work,O_DIRECTORY|O_CLOEXEC);
    if (dir<0) return errno;
    int rc=EINVAL;
    while (size>=110 && !memcmp(p,"070701",6)) {
        size_t mode=field(p+14),len=field(p+54),n=field(p+94);
        if (!n || n>=PATH_MAX || mode>UINT16_MAX || len>size) break;
        size_t off=(110+n+3)&~(size_t)3,total=off+((len+3)&~(size_t)3);
        const char *name=p+110;
        if (total>size || name[n-1] || strlen(name)+1!=n) break;
        if (!strcmp(name,"TRAILER!!!")) { rc=0; break; }
        if (!strcmp(name,".sfgui") || !strcmp(name,".sfbin")) {
            if (mkdirat(dir,name,0700)) { rc=errno; break; }
        } else if (!strcmp(name,".sfinit") || !strncmp(name,".sfgui/",7) || !strncmp(name,".sfbin/",7)) {
            const char *leaf=strchr(name,'/');
            if (leaf && (strchr(leaf+1,'/') || !leaf[1] || !strcmp(leaf,"/..") || !strcmp(leaf,"/."))) break;
            int err=install(dir,name,mode,p+off,len);
            if (err) { rc=err; break; }
        }
        p+=total; size-=total;
    }
    close(dir);
    return rc;
}
int boot_load(const char *path,const char *work) {
    int fd=open(path,O_RDONLY|O_CLOEXEC);
    if (fd<0) return errno;
    struct stat st;
    if (fstat(fd,&st) || st.st_size<=0 || st.st_size>64*1024*1024) { close(fd); return EINVAL; }
    void *data=mmap(NULL,st.st_size,PROT_READ,MAP_PRIVATE,fd,0);
    close(fd);
    if (data==MAP_FAILED) return errno;
    int rc=boot_extract(data,st.st_size,work);
    munmap(data,st.st_size);
    return rc;
}
