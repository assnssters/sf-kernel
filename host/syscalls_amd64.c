#include "sf.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/uio.h>
#include <unistd.h>

/* One table drives both seccomp selection and path argument decoding. */
#define FILE_CALLS(X) \
    X(open,0,0) X(creat,0,0) X(stat,0,0) X(lstat,0,1) X(access,0,0) X(readlink,0,1) \
    X(unlink,0,1) X(mkdir,0,1) X(rmdir,0,1) X(mknod,0,1) X(chdir,0,0) X(truncate,0,0) \
    X(chmod,0,0) X(chown,0,0) X(lchown,0,1) X(utime,0,0) X(utimes,0,0) X(statfs,0,0) \
    X(getxattr,0,0) X(lgetxattr,0,1) X(listxattr,0,0) X(llistxattr,0,1) X(setxattr,0,0) \
    X(lsetxattr,0,1) X(removexattr,0,0) X(lremovexattr,0,1) X(execve,0,0) X(execveat,1,0) \
    X(openat,1,0) X(openat2,1,0) X(newfstatat,1,0) X(statx,1,0) X(faccessat,1,0) \
    X(faccessat2,1,0) X(readlinkat,1,1) X(unlinkat,1,1) X(mkdirat,1,1) X(mknodat,1,1) \
    X(fchmodat,1,0) X(fchownat,1,0) X(utimensat,1,0) X(futimesat,1,0) \
    X(rename,0,1) X(renameat,1,1) X(renameat2,1,1) X(link,0,1) X(linkat,1,1) X(symlink,1,1) X(symlinkat,2,1)
#define NUMBER(n,i,s) SYS_##n,
const int intercepted[]={FILE_CALLS(NUMBER) SYS_getcwd,SYS_getuid,SYS_geteuid,SYS_getgid,SYS_getegid,
    SYS_getresuid,SYS_getresgid,SYS_setuid,SYS_setgid,SYS_setgroups,SYS_setresuid,SYS_setresgid,
    SYS_setreuid,SYS_setregid,SYS_fchown};
const size_t intercepted_count=COUNT(intercepted);

/* Only addresses in the process running this guest are accessed. */
static long transfer(Request *r,void *buf,uintptr_t addr,size_t n,bool write) {
    struct iovec local={buf,n},remote={(void *)addr,n};
    return host_call(write?SYS_process_vm_writev:SYS_process_vm_readv,r->pid,(long)&local,1,(long)&remote,1,0);
}
static int string(Request *r,uintptr_t ptr,char *out) {
    long n=transfer(r,out,ptr,PATH_MAX,false);
    if (n<=0) return -EFAULT;
    return memchr(out,0,n)?0:n<PATH_MAX?-EFAULT:-ENAMETOOLONG;
}
/* For ptrace the temporary argument area is below the guest's red zone. For
 * SIGSYS the caller supplies a local scratch area with the same convention. */
static uintptr_t push(Request *r,const void *buf,size_t len) {
    r->sp=(r->sp-len)&~7ul;
    return transfer(r,(void *)buf,r->sp,len,true)==(long)len?r->sp:0;
}
static long relaunch(Request *r,int index,const char *guest,const char *path) {
    long rc=CALL(access,path,X_OK,0,0,0,0);
    if (rc<0) return rc;
    uintptr_t argv[ARG_MAX_SF+2*BIND_MAX+10];
    unsigned n=0;
    for (unsigned i=0;i<config.prefix_len;i++) {
        char *p=config.prefix[i];
        argv[n++]=push(r,p,strlen(p)+1);
        if (!argv[n-1]) return -EFAULT;
    }
    argv[n++]=push(r,guest,strlen(guest)+1);
    if (!argv[n-1]) return -EFAULT;
    for (int j=0;;j++) {
        if (j==ARG_MAX_SF) return -E2BIG;
        if (transfer(r,&argv[n],r->args[index+1]+8*j,8,false)!=8) return -EFAULT;
        if (!argv[n++]) break;
    }
    uintptr_t vector=push(r,argv,n*8);
    if (!vector) return -EFAULT;
    strcpy(r->next,guest);
    r->nr=SYS_execve;
    r->args[2]=r->args[index+2]; r->args[1]=vector; r->args[0]=argv[0];
    return 0;
}
static int rewrite(Request *r,int index,bool follow,bool second,long *value) {
    long *a=r->args;
    int nr=r->nr,fd=index?(int)a[index-1]:AT_FDCWD;
    if (nr==SYS_symlink) fd=AT_FDCWD;
    if (second && index==1) fd=AT_FDCWD;
    char src[PATH_MAX],guest[PATH_MAX],path[PATH_MAX];
    if (!a[index] && (nr==SYS_utimensat || nr==SYS_newfstatat)) return 0;
    int rc=string(r,a[index],src);
    if (rc || !*src) return rc;
    if (nr==SYS_open || nr==SYS_openat) {
        int flags=a[index+1];
        if ((flags&O_NOFOLLOW) || (flags&(O_CREAT|O_EXCL))==(O_CREAT|O_EXCL)) follow=false;
    }
    if ((nr==SYS_newfstatat || nr==SYS_utimensat || nr==SYS_faccessat2) && (a[3]&AT_SYMLINK_NOFOLLOW)) follow=false;
    if (nr==SYS_statx && (a[2]&AT_SYMLINK_NOFOLLOW)) follow=false;
    if (nr==SYS_fchownat && (a[4]&AT_SYMLINK_NOFOLLOW)) follow=false;
    rc=resolve(r->pid,fd,src,follow,guest,path);
    if (rc) return rc;
    bool self=!strcmp(guest,"/proc/self/exe"),cwd=!strcmp(guest,"/proc/self/cwd");
    if ((nr==SYS_readlink || nr==SYS_readlinkat) && (self || cwd)) {
        if (self) strcpy(path,r->exe);
        else if ((rc=guest_cwd(r->pid,AT_FDCWD,path))) return rc;
        size_t len=strlen(path);
        if ((size_t)a[index+2]<len) len=a[index+2];
        if (!len) return -EINVAL;
        *value=transfer(r,path,a[index+1],len,true)==(long)len?(long)len:-EFAULT;
        return 1;
    }
    if (self && follow) {
        rc=resolve(r->pid,AT_FDCWD,r->exe,true,guest,path);
        if (rc) return rc;
    }
    if (nr==SYS_execve || nr==SYS_execveat) return relaunch(r,index,guest,path);
    a[index]=push(r,path,strlen(path)+1);
    return a[index]?0:-EFAULT;
}
/* true means the ABI layer supplied the result itself. */
bool translate(Request *r,long *value) {
    long *a=r->args;
    int nr=r->nr,idx=0; bool follow=true;
    *value=0;
    switch (nr) {
#define PATH_CASE(n,i,s) case SYS_##n: idx=i; follow=!(s); break;
        FILE_CALLS(PATH_CASE)
    case SYS_getcwd: {
        char path[PATH_MAX];
        int rc=guest_cwd(r->pid,AT_FDCWD,path);
        if (rc) { *value=rc; return true; }
        long len=strlen(path)+1;
        *value=a[1]<len?-ERANGE:transfer(r,path,a[0],len,true)==len?len:-EFAULT;
        return true;
    }
    case SYS_getresuid: case SYS_getresgid: {
        if (!config.fake) return false;
        unsigned zero=0;
        for (int i=0;i<3;i++) if (transfer(r,&zero,a[i],4,true)!=4) *value=-EFAULT;
        return true;
    }
    default: return config.fake;
    }
    if (config.fake && (nr==SYS_chown || nr==SYS_lchown || nr==SYS_fchownat)) return true;
    int rc=rewrite(r,idx,follow,false,value);
    if (!rc && (nr==SYS_link || nr==SYS_linkat || nr==SYS_rename || nr==SYS_renameat || nr==SYS_renameat2))
        rc=rewrite(r,idx?3:1,false,true,value);
    if (rc<0) *value=rc;
    return rc!=0;
}
