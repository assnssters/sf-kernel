#define _GNU_SOURCE
#include "run.h"
#include "amd64.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/uio.h>

struct Config config;
char guest_exe[PATH_MAX];

/* The signal backend runs with the guest's FS base. Avoid libc calls that use errno or TLS. */
long host_call(long nr,long a,long b,long c,long d,long e,long f) {
    register long r10 asm("r10")=d,r8 asm("r8")=e,r9 asm("r9")=f;
    asm volatile("syscall":"+a"(nr):"D"(a),"S"(b),"d"(c),"r"(r10),"r"(r8),"r"(r9):"rcx","r11","memory");
    return nr;
}
static long transfer(pid_t pid,void *local,long remote,size_t n,bool write) {
    struct iovec a={local,n},b={(void *)remote,n};
    if (!pid) pid=host_call(SYS_getpid,0,0,0,0,0,0);
    return host_call(write?SYS_process_vm_writev:SYS_process_vm_readv,pid,(long)&a,1,(long)&b,1,0);
}
static int readstr(pid_t pid,long ptr,char *s) {
    long n=transfer(pid,s,ptr,PATH_MAX,false);
    return n<=0?-EFAULT:memchr(s,0,n)?0:-ENAMETOOLONG;
}
static long save(struct Request *r,const void *data,size_t n) {
    r->scratch=(r->scratch-n)&~15ul;
    return transfer(r->pid,(void *)data,r->scratch,n,true)==(long)n?(long)r->scratch:0;
}
static bool prefix(const char *path,const char *base) {
    size_t n=strlen(base);
    return !strncmp(path,base,n) && (n==1 || !path[n] || path[n]=='/');
}
static int replace(char *out,const char *base,const char *tail) {
    size_t a=strlen(base),b=strlen(tail);
    if (a==1 && *tail=='/') a=0;
    if (a+b>=PATH_MAX) return -ENAMETOOLONG;
    memcpy(out,base,a); memcpy(out+a,tail,b+1); return 0;
}
int guest_path(const char *host,char *out) {
    const struct Binding *best=NULL;
    for (unsigned i=0;i<config.count;i++) {
        const struct Binding *m=config.mounts+i;
        if (prefix(host,m->host) && (!best || strlen(m->host)>strlen(best->host))) best=m;
    }
    if (!best) return -ENOENT;
    return replace(out,best->guest,host+(strlen(best->host)==1?0:strlen(best->host)));
}
static int host_path(const char *guest,char *out) {
    const struct Binding *best=config.mounts;
    for (unsigned i=1;i<config.count;i++) {
        const struct Binding *m=config.mounts+i;
        if (prefix(guest,m->guest) && strlen(m->guest)>=strlen(best->guest)) best=m;
    }
    return replace(out,best->host,guest+(strlen(best->guest)==1?0:strlen(best->guest)));
}
static char *decimal(char *p,unsigned id) {
    if (id>=10) p=decimal(p,id/10);
    *p++='0'+id%10; *p=0; return p;
}
static int base_dir(pid_t pid,int fd,char *guest) {
    char proc[80]="/proc/",host[PATH_MAX];
    if (!pid) pid=host_call(SYS_getpid,0,0,0,0,0,0);
    char *p=decimal(proc+6,pid);
    if (fd==AT_FDCWD) strcpy(p,"/cwd");
    else { strcpy(p,"/fd/"); decimal(p+4,fd); }
    long n=host_call(SYS_readlink,(long)proc,(long)host,PATH_MAX-1,0,0,0);
    if (n<0) return -EBADF;
    host[n]=0; return guest_path(host,guest);
}
int convert_path(pid_t pid,int dir,const char *name,char *out,bool follow) {
    char guest[PATH_MAX]="/",pending[PATH_MAX],link[PATH_MAX];
    if (strlen(name)>=sizeof(pending)) return -ENAMETOOLONG;
    if (!*name) return -ENOENT;
    if (*name!='/') { int rc=base_dir(pid,dir,guest); if (rc) return rc; }
    strcpy(pending,name); char *p=pending;
    unsigned depth=0;
    while (*p) {
        while (*p=='/') ++p;
        char *part=p; while (*p && *p!='/') ++p;
        size_t len=p-part,n=strlen(guest),old=n;
        if (!len || (len==1 && *part=='.')) continue;
        if (len==2 && !memcmp(part,"..",2)) {
            while (n>1 && guest[--n]!='/') {}
            guest[n]=0; continue;
        }
        if (n+len+1>=PATH_MAX) return -ENAMETOOLONG;
        if (n>1) guest[n++]='/';
        memcpy(guest+n,part,len); guest[n+len]=0;
        if (!*p && !follow) break;
        int rc=host_path(guest,out); if (rc) return rc;
        if (!strcmp(guest,"/proc/self/exe")) {
            if (!pid) strcpy(link,guest_exe);
            else if (readstr(pid,(long)guest_exe,link)) return -EFAULT;
        } else {
            if (prefix(guest,"/proc") || prefix(guest,"/dev") || prefix(guest,"/sys")) continue;
            long size=host_call(SYS_readlink,(long)out,(long)link,PATH_MAX-1,0,0,0);
            if (size<0) continue;
            link[size]=0;
        }
        if (++depth>40) return -ELOOP;
        if (strlen(link)+strlen(p)>=PATH_MAX) return -ENAMETOOLONG;
        strcat(link,p); strcpy(pending,link); p=pending;
        guest[*p=='/'?1:old]=0;
    }
    return host_path(guest,out);
}
static bool follow_final(const struct PathOp *op,struct Request *r) {
    if (op->follow!=2) return op->follow;
    long *a=r->a,flags=0;
    switch (op->nr) {
    case SYS_open: flags=a[1]; break;
    case SYS_openat: flags=a[2]; break;
    case SYS_openat2: transfer(r->pid,&flags,a[2],8,false); break;
    case SYS_statx: return !(a[2]&AT_SYMLINK_NOFOLLOW);
    case SYS_linkat: return a[4]&AT_SYMLINK_FOLLOW;
    case SYS_execveat: case SYS_fchownat: return !(a[4]&AT_SYMLINK_NOFOLLOW);
    default: return !(a[3]&AT_SYMLINK_NOFOLLOW);
    }
    return !(flags&O_NOFOLLOW) && (flags&(O_CREAT|O_EXCL))!=(O_CREAT|O_EXCL);
}
static long reexec(struct Request *r,const char *host) {
    long words[1028]; char guest[PATH_MAX];
    int arg=r->nr==SYS_execve?1:2;
    int rc=guest_path(host,guest); if (rc) return rc;
    long access=host_call(SYS_access,(long)host,X_OK,0,0,0,0);
    if (access<0) return access;
    long bytes=transfer(r->pid,words+3,r->a[arg],1025*8,false);
    if (bytes<8) return -EFAULT;
    int i=0; while (i<bytes/8 && words[i+3]) i++;
    if (i==bytes/8) return -E2BIG;
    words[0]=save(r,"/proc/self/exe",15); words[1]=save(r,"--sf-child",11);
    words[2]=save(r,guest,strlen(guest)+1);
    if (!words[0] || !words[1] || !words[2]) return -EFAULT;
    long env=r->a[arg+1];
    r->nr=SYS_execve; r->a[0]=words[0]; r->a[1]=save(r,words,(i+4)*8); r->a[2]=env;
    return r->a[1]?0:-EFAULT;
}
/* True means the syscall was completed by the compatibility layer. */
bool translate(struct Request *r,long *result) {
    long *a=r->a; *result=0;
    if (config.fake_root) {
        for (unsigned i=0;i<sizeof(fake_ids)/sizeof(*fake_ids);i++) if (r->nr==fake_ids[i]) {
            if (r->nr==SYS_getresuid || r->nr==SYS_getresgid) {
                int id=0; for (int j=0;j<3;j++) if (transfer(r->pid,&id,a[j],4,true)!=4) *result=-EFAULT;
            }
            return true;
        }
        if (r->nr==SYS_chown || r->nr==SYS_lchown || r->nr==SYS_fchownat) return true;
    }
    char path[PATH_MAX],host[PATH_MAX];
    if (r->nr==SYS_getcwd) {
        int rc=base_dir(r->pid,AT_FDCWD,path); if (rc) { *result=rc; return true; }
        long n=strlen(path)+1;
        *result=n>a[1]?-ERANGE:transfer(r->pid,path,a[0],n,true)==n?n:-EFAULT; return true;
    }
    if (config.trap && r->nr==SYS_rt_sigaction && a[0]==SIGSYS) {
        if (a[2]) { long action[4]={0}; if (transfer(0,action,a[2],32,true)!=32) *result=-EFAULT; }
        return true;
    }
    if (config.trap && r->nr==SYS_rt_sigprocmask && a[1] && a[3]==8) {
        unsigned long mask;
        if (transfer(0,&mask,a[1],8,false)!=8) { *result=-EFAULT; return true; }
        mask&=~(1ul<<(SIGSYS-1)); a[1]=save(r,&mask,8); return false;
    }
    for (unsigned i=0;i<sizeof(paths)/sizeof(*paths);i++) {
        const struct PathOp *op=paths+i;
        if (op->nr!=r->nr) continue;
        for (int j=0;j<2;j++) {
            int idx=j?op->second:op->first,dir=j?op->dir2:op->dir;
            if (idx<0 || !a[idx]) continue;
            int rc=readstr(r->pid,a[idx],path);
            if (rc) { *result=rc; return true; }
            if (!*path) continue;
            if ((r->nr==SYS_readlink || r->nr==SYS_readlinkat) && !strcmp(path,"/proc/self/exe")) {
                if (r->pid) rc=readstr(r->pid,(long)guest_exe,host); else strcpy(host,guest_exe);
                if (rc) { *result=rc; return true; }
                long len=strlen(host); if (len>a[idx+2]) len=a[idx+2];
                *result=len<0 || transfer(r->pid,host,a[idx+1],len,true)!=len?-EFAULT:len;
                return true;
            }
            rc=convert_path(r->pid,dir<0?AT_FDCWD:(int)a[dir],path,host,!j && follow_final(op,r));
            if (rc) { *result=rc; return true; }
            if (r->nr==SYS_execve || r->nr==SYS_execveat) {
                *result=reexec(r,host); return *result!=0;
            }
            a[idx]=save(r,host,strlen(host)+1);
            if (!a[idx]) { *result=-EFAULT; return true; }
        }
        break;
    }
    return false;
}
