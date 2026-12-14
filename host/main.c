#define _GNU_SOURCE
#include "run.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char work[PATH_MAX];
static int remove_file(const char *p,const struct stat *s,int type,struct FTW *f) {
    (void)s; (void)type; (void)f; return remove(p);
}
static int writable_dir(const char *p,const struct stat *s,int type,struct FTW *f) {
    (void)f;
    if (type==FTW_D || type==FTW_DNR) chmod(p,s->st_mode|0700);
    return 0;
}
static void cleanup(void) {
    if (!*work) return;
    /* Restore owner access before removing archives containing read-only directories. */
    nftw(work,writable_dir,32,FTW_PHYS);
    if (nftw(work,remove_file,32,FTW_DEPTH|FTW_PHYS)) perror("sfrun: cleanup");
}
static void die(const char *msg) { perror(msg); exit(125); }
static void usage(void) {
    fputs("sfrun [-r ROOT | --image EXT] [-b HOST:GUEST] [-w DIR] [-0] [--backend ptrace|trap] -- PROGRAM [ARG...]\n",stderr);
    exit(2);
}
static void bind_path(const char *host,const char *guest) {
    if (config.count>=MAX_BINDINGS || *guest!='/' || strlen(guest)>=PATH_MAX) usage();
    struct Binding *b=config.mounts+config.count++;
    if (!realpath(host,b->host)) die(host);
    strcpy(b->guest,guest);
    size_t n=strlen(guest); while (n>1 && b->guest[n-1]=='/') b->guest[--n]=0;
}
static int wait_child(pid_t pid) {
    int status;
    while (waitpid(pid,&status,0)<0) if (errno!=EINTR) return 125;
    return WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
}
static char *prepare(const char *src,bool *image) {
    struct stat st;
    if (stat(src,&st)) die(src);
    if (S_ISDIR(st.st_mode)) { if (*image) usage(); return (char *)src; }
    int fd=open(src,O_RDONLY); if (fd<0) die(src);
    uint16_t magic=0;
    if (pread(fd,&magic,2,1080)==2 && magic==0xef53) *image=true;
    close(fd);
    const char *tmp=getenv("TMPDIR"); if (!tmp) tmp="/tmp";
    if (snprintf(work,sizeof(work),"%s/sfrun-XXXXXX",tmp)>=(int)sizeof(work) || !mkdtemp(work)) die("sfrun: mkdtemp");
    atexit(cleanup);
    if (*image) {
        if (image_open(src,work)) { fprintf(stderr,"sfrun: cannot import ext image %s\n",src); exit(125); }
        return work;
    }
    pid_t pid=fork(); if (pid<0) die("fork");
    if (!pid) {
        execlp("tar","tar","--no-same-owner","--delay-directory-restore","--exclude=dev/*","--exclude=./dev/*","-xf",src,"-C",work,NULL);
        _exit(125);
    }
    if (wait_child(pid)) { fprintf(stderr,"sfrun: failed to unpack %s\n",src); exit(125); }
    DIR *dir=opendir(work); if (!dir) die(work);
    static char nested[PATH_MAX]; unsigned dirs=0;
    for (struct dirent *d;(d=readdir(dir));) {
        if (!strcmp(d->d_name,".") || !strcmp(d->d_name,"..")) continue;
        if (fstatat(dirfd(dir),d->d_name,&st,AT_SYMLINK_NOFOLLOW) || !S_ISDIR(st.st_mode)) continue;
        dirs++;
        if (snprintf(nested,sizeof(nested),"%s/%s",work,d->d_name)>=PATH_MAX) die("sfrun: path");
    }
    closedir(dir);
    if (dirs==1 && strcmp(strrchr(nested,'/'),"/usr") && strcmp(strrchr(nested,'/'),"/bin")) {
        int sub=open(nested,O_DIRECTORY|O_RDONLY|O_NOFOLLOW);
        bool wrapped=sub>=0 && (!fstatat(sub,"bin",&st,AT_SYMLINK_NOFOLLOW) ||
                                !fstatat(sub,"usr",&st,AT_SYMLINK_NOFOLLOW) ||
                                !fstatat(sub,"init",&st,AT_SYMLINK_NOFOLLOW));
        if (sub>=0) close(sub);
        if (wrapped) return nested;
    }
    return work;
}
static void enter(const char *exe,char **args,char **env) {
    int err=load_guest(exe,args,env,0);
    fprintf(stderr,"sfrun: %s: %s\n",exe,strerror(err)); _exit(err==ENOENT?127:126);
}
int main(int argc,char **argv,char **env) {
    if (argc>=4 && !strcmp(argv[1],"--sf-child")) {
        if (pread(CONFIG_FD,&config,sizeof(config),0)!=sizeof(config) || config.count>MAX_BINDINGS || !config.count) return 125;
        enter(argv[2],argv+3,env);
    }
    bool image=false; char *source=NULL,*cwd="/",*bindings[MAX_BINDINGS]; int count=0,i=1;
    for (;i<argc;i++) {
        char *a=argv[i];
        if (!strcmp(a,"--")) { i++; break; }
        if (!strcmp(a,"-0")) { config.fake_root=true; continue; }
        if (++i>=argc) usage();
        if (!strcmp(a,"-r") || !strcmp(a,"--image")) { source=argv[i]; image=!strcmp(a,"--image"); }
        else if (!strcmp(a,"-b") && count<MAX_BINDINGS) bindings[count++]=argv[i];
        else if (!strcmp(a,"-w")) cwd=argv[i];
        else if (!strcmp(a,"--backend")) {
            if (!strcmp(argv[i],"trap")) config.trap=true;
            else if (strcmp(argv[i],"ptrace")) usage();
        } else usage();
    }
    if (!source || i>=argc || *cwd!='/') usage();
    char *root=prepare(source,&image);
    bind_path(root,"/");
    const char *defaults[]={"/dev","/proc","/sys","/tmp","/etc/resolv.conf",NULL};
    for (int j=0;defaults[j];j++) if (!access(defaults[j],F_OK)) bind_path(defaults[j],defaults[j]);
    for (int j=0;j<count;j++) {
        char *guest=strchr(bindings[j],':'); if (!guest) usage();
        *guest++=0; bind_path(bindings[j],guest);
    }
    int fd=memfd_create("sf-root",MFD_ALLOW_SEALING);
    if (fd<0 || write(fd,&config,sizeof(config))!=sizeof(config) ||
        fcntl(fd,F_ADD_SEALS,F_SEAL_WRITE|F_SEAL_SHRINK|F_SEAL_GROW|F_SEAL_SEAL) || dup2(fd,CONFIG_FD)<0) die("sfrun: config");
    if (fd!=CONFIG_FD) close(fd);
    if (prctl(PR_SET_CHILD_SUBREAPER,1,0,0,0)) die("sfrun: subreaper");
    pid_t pid=fork(); if (pid<0) die("fork");
    if (!pid) {
        char dir[PATH_MAX]; int rc=convert_path(0,AT_FDCWD,cwd,dir,true);
        if (rc || chdir(dir)) { fprintf(stderr,"sfrun: invalid cwd %s\n",cwd); _exit(125); }
        if (!config.trap) {
            if (ptrace(PTRACE_TRACEME,0,0,0)) { perror("sfrun: ptrace"); _exit(125); }
            raise(SIGSTOP);
        }
        install_filter();
        char *environment[]={"PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin","HOME=/root","TERM=dumb","LANG=C",NULL};
        enter(argv[i],argv+i,environment);
    }
    int status=config.trap?wait_child(pid):supervise(pid);
    /* An orphaned background command may still use the extracted tree. */
    if (config.trap) while (waitpid(-1,NULL,0)>0 || errno==EINTR) {}
    if (image && image_close(root)) { fprintf(stderr,"sfrun: image sync failed\n"); return 125; }
    return status;
}
