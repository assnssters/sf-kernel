#include "sf.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

Context config;

void add_bind(const char *host,const char *guest) {
    if (config.count==BIND_MAX || *guest!='/' || strlen(guest)>=PATH_MAX ||
        *host!='/' || strlen(host)>=PATH_MAX) {
        fprintf(stderr,"sfrun: invalid bind %s -> %s\n",host,guest); exit(2);
    }
    Bind *b=config.binds+config.count++;
    strcpy(b->host,host); strcpy(b->guest,guest);
    size_t n=strlen(guest);
    while (n>1 && b->guest[n-1]=='/') b->guest[--n]=0;
}

static bool prefix(const char *path,const char *dir) {
    size_t n=strlen(dir);
    return !strncmp(path,dir,n) && (!path[n] || path[n]=='/' || n==1);
}
static int map_path(const char *src,char *dst,bool reverse) {
    const char *match=NULL,*to=NULL;
    for (int i=0;i<config.count;i++) {
        Bind *b=&config.binds[i];
        const char *base=reverse?b->host:b->guest;
        if (prefix(src,base) && (!match || strlen(base)>=strlen(match))) {
            match=base; to=reverse?b->guest:b->host;
        }
    }
    if (!match) return -ENOENT;
    const char *rest=src+(match[1]?strlen(match):0);
    if (!strcmp(rest,"/")) rest="";
    if (!to[1] && *rest) to="";
    if (strlen(to)+strlen(rest)>=PATH_MAX) return -ENAMETOOLONG;
    strcpy(dst,to); strcat(dst,rest); return 0;
}
static char *decimal(char *p,unsigned value) {
    if (value>9) p=decimal(p,value/10);
    *p++='0'+value%10; *p=0; return p;
}
int guest_cwd(pid_t pid,int fd,char *out) {
    char proc[80]="/proc/",real[PATH_MAX];
    char *p=decimal(proc+6,pid);
    if (fd==AT_FDCWD) strcpy(p,"/cwd");
    else {
        if (fd<0) return -EBADF;
        strcpy(p,"/fd/"); decimal(p+4,fd);
    }
    long n=CALL(readlink,proc,real,sizeof(real)-1,0,0,0);
    if (n<0) return fd==AT_FDCWD?(int)n:-EBADF;
    real[n]=0;
    return map_path(real,out,true);
}

/* Follow symlinks in guest coordinates, including absolute targets and .. after a link. */
int resolve(pid_t pid,int fd,const char *src,bool follow,char *guest,char *host) {
    if (!*src) return -ENOENT;
    if (strlen(src)>=PATH_MAX) return -ENAMETOOLONG;
    if (*src=='/') strcpy(guest,"/");
    else { int rc=guest_cwd(pid,fd,guest); if (rc) return rc; }
    char pending[PATH_MAX],link[PATH_MAX];
    char *p=strcpy(pending,src);
    int hops=0;
    while (*p) {
        while (*p=='/') ++p;
        char *start=p;
        while (*p && *p!='/') ++p;
        size_t len=p-start,base=strlen(guest),at=base;
        if (!len || (len==1 && *start=='.')) continue;
        if (len==2 && !memcmp(start,"..",2)) {
            while (at>1 && guest[--at]!='/') {}
            guest[at]=0; continue;
        }
        if (base+len+1>=PATH_MAX) return -ENAMETOOLONG;
        if (at>1) guest[at++]='/';
        memcpy(guest+at,start,len); guest[at+len]=0;
        if ((!*p && !follow) || prefix(guest,"/proc")) continue;
        int rc=map_path(guest,host,false); if (rc) return rc;
        long n=CALL(readlink,host,link,sizeof(link),0,0,0);
        if (n==-EINVAL || n==-ENOENT) continue;
        if (n<0) return n;
        if (++hops>40) return -ELOOP;
        if (n+strlen(p)>=PATH_MAX) return -ENAMETOOLONG;
        strcpy(link+n,p); p=strcpy(pending,link);
        guest[*p=='/'?1:base]=0;
    }
    return map_path(guest,host,false);
}
