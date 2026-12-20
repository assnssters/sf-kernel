#include "sf.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/ptrace.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static char temp[PATH_MAX],work[PATH_MAX];
static pid_t owner;
static int discard(const char *path,const struct stat *st,int type,struct FTW *ftw) {
    (void)st; (void)type; (void)ftw;
    return remove(path);
}
static int writable_dir(const char *path,const struct stat *st,int type,struct FTW *ftw) {
    (void)ftw;
    if ((type==FTW_D || type==FTW_DNR) && (st->st_mode&0700)!=0700)
        return chmod(path,0700);
    return 0;
}
static void cleanup(void) {
    if (getpid()!=owner) return;
    if (*work) nftw(work,discard,32,FTW_DEPTH|FTW_PHYS);
    if (!*temp) return;
    /* A tar may have restored read-only directory modes, including on / itself. */
    if (nftw(temp,discard,32,FTW_DEPTH|FTW_PHYS) &&
        (nftw(temp,writable_dir,32,FTW_PHYS) || nftw(temp,discard,32,FTW_DEPTH|FTW_PHYS)))
        fprintf(stderr,"sfrun: cannot remove %s\n",temp);
}
void die(const char *what) {
    int err=errno;
    fprintf(stderr,"sfrun: %s: %s\n",what,strerror(err));
    exit(err==ENOENT?127:126);
}
static void usage(int status) {
    fprintf(status?stderr:stdout,"Usage: sfrun (-r DIR_OR_TAR_OR_IMAGE | --image EXT4_OR_RAW) [options] [-- PROGRAM [ARG ...]]\n"
        "  --init                  start guest init as PID 1 on the current terminal\n"
        "  --plasma                start KDE in a nested X11 window\n"
        "  --vnc IP:PORT           use a private X display with passwordless VNC (defaults to Plasma)\n"
        "  --resolution WxH        session geometry (default 1280x800)\n"
        "  --boot FILE.cpio        supply SF init and desktop programs for a separate root\n"
        "  --wine DIR              use the wine-runtime bundle for EXE, MSI and Plasma\n"
        "  --snapshot              discard image changes at exit\n"
        "  --backend sigsys|native trap with seccomp or use host calls (default ptrace)\n"
        "  -b HOST:GUEST           mount HOST from the host at GUEST in the guest\n"
        "  -w DIR                  set the guest working directory\n"
        "  -0                      use HOME=/root and USER=root instead of the host identity\n");
    exit(status);
}
static int wait_child(pid_t pid) {
    int status;
    while (waitpid(pid,&status,0)<0) if (errno!=EINTR) die("waitpid");
    return WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
}
static bool directory(const char *path) {
    struct stat st;
    return !lstat(path,&st) && S_ISDIR(st.st_mode);
}
static void temporary_dir(char *path) {
    const char *dir=getenv("TMPDIR");
    if (!dir || *dir!='/') dir="/tmp";
    if (snprintf(path,PATH_MAX,"%s/sfrun-XXXXXX",dir)>=PATH_MAX || !mkdtemp(path)) die("temporary directory");
    if (!owner) { owner=getpid(); atexit(cleanup); }
}
/* Some bootstrap tarballs contain a wrapper directory next to metadata. */
static void unpack(const char *src,char *root) {
    pid_t pid=fork();
    if (pid<0) die("fork");
    if (!pid) {
        execlp("tar","tar","--no-same-owner","--delay-directory-restore",
               "--exclude=dev/*","--exclude=./dev/*","--exclude=*/dev/console",
               "-xf",src,"-C",temp,(char *)NULL);
        die("tar");
    }
    if (wait_child(pid)) exit(126);
    DIR *d=opendir(root); if (!d) die(root);
    struct dirent *e;
    char path[PATH_MAX],only[PATH_MAX]={0};
    while ((e=readdir(d))) {
        if (!strcmp(e->d_name,".") || !strcmp(e->d_name,"..")) continue;
        if (snprintf(path,sizeof(path),"%s/%s",root,e->d_name)>=(int)sizeof(path)) continue;
        if (!directory(path)) continue;
        if (*only || !strcmp(e->d_name,"bin") || !strcmp(e->d_name,"usr")) { *only=0; break; }
        strcpy(only,path);
    }
    closedir(d);
    if (*only && strlen(only)+5<=sizeof(path) &&
        (directory(strcat(strcpy(path,only),"/usr")) || directory(strcat(strcpy(path,only),"/bin"))))
        strcpy(root,only);
}

/* execve re-enters this static binary. Pass the resolved binds separately from
 * the guest argv so that changes to argv[0], cwd and environ survive exec. */
static void prefix(void) {
    unsigned n=0;
    config.prefix[n++]="/proc/self/exe";
    config.prefix[n++]="--sf-exec";
    config.prefix[n++]=config.trap?(config.fake?"T":"t"):(config.fake?"P":"p");
    for (int i=0;i<config.count;i++) {
        config.prefix[n++]=config.binds[i].host;
        config.prefix[n++]=config.binds[i].guest;
    }
    config.prefix[n++]="--";
    config.prefix_len=n;
}
static void resume(int argc,char **argv) {
    if (argc<8) usage(2);
    config.trap=*argv[2]=='t' || *argv[2]=='T';
    config.fake=*argv[2]=='P' || *argv[2]=='T';
    int i=3;
    for (;i+1<argc && strcmp(argv[i],"--");i+=2) add_bind(argv[i],argv[i+1]);
    if (!config.count || i+2>=argc || strlen(argv[i+1])>=PATH_MAX) usage(2);
    strcpy(config.exe,argv[i+1]);
    prefix(); launch(argv+i+2,false);
}
static int traced_session(char **cmd,const char *wd,bool image) {
    char guest[PATH_MAX],host[PATH_MAX];
    int rc=resolve(getpid(),AT_FDCWD,wd,true,guest,host);
    if (rc) { errno=-rc; die(wd); }
    if (chdir(host)) die(wd);
    setenv("PWD",guest,1);
    setenv("PATH","/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin",1);
    if (config.fake) { setenv("HOME","/root",1); setenv("USER","root",1); }
    rc=resolve(getpid(),AT_FDCWD,*cmd,true,config.exe,host);
    if (rc) { errno=-rc; die(*cmd); }
    prefix();
    if (config.trap && prctl(PR_SET_CHILD_SUBREAPER,1,0,0,0)) die("subreaper");
    pid_t pid=fork(); if (pid<0) die("fork");
    if (!pid) {
        if (image) image_detach();
        if (!config.trap) {
            if (ptrace(PTRACE_TRACEME,0,0,0)) die("ptrace");
            raise(SIGSTOP);
        }
        launch(cmd,true);
    }
    signal(SIGINT,SIG_IGN); signal(SIGQUIT,SIG_IGN);
    int result=config.trap?wait_child(pid):supervise(pid);
    if (config.trap) while (waitpid(-1,NULL,0)>0 || errno==EINTR) {}
    return result;
}
int main(int argc,char **argv) {
    if (argc>1 && !strcmp(argv[1],"--sf-exec")) resume(argc,argv);
    char *src=NULL,*wd="/",*binds[BIND_MAX]; unsigned count=0;
    bool image=false,snapshot=false,native=false,backend=false;
    Session session={.work=work};
    char *boot=NULL;
    int i=1;
    while (i<argc) {
        const char *opt=argv[i++];
        if (!strcmp(opt,"--")) break;
        if (!strcmp(opt,"--help") || !strcmp(opt,"-h")) usage(0);
        if (!strcmp(opt,"-0")) { config.fake=true; continue; }
        if (!strcmp(opt,"--snapshot")) { snapshot=true; continue; }
        if (!strcmp(opt,"--init")) { session.init=true; continue; }
        if (!strcmp(opt,"--plasma")) { session.plasma=true; continue; }
        if (i==argc) usage(2);
        char *value=argv[i++];
        if (!src && (!strcmp(opt,"-r") || !strcmp(opt,"--image"))) {
            src=value; image=!strcmp(opt,"--image");
        }
        else if (!strcmp(opt,"-b") && count<BIND_MAX) binds[count++]=value;
        else if (!strcmp(opt,"-w")) wd=value;
        else if (!strcmp(opt,"--boot")) boot=value;
        else if (!strcmp(opt,"--wine")) session.wine=value;
        else if (!strcmp(opt,"--vnc")) session.vnc=value;
        else if (!strcmp(opt,"--resolution")) session.geometry=value;
        else if (!strcmp(opt,"--backend") && !backend) {
            backend=true;
            if (!strcmp(value,"native")) native=true;
            else if (!strcmp(value,"sigsys") || !strcmp(value,"trap")) config.trap=true;
            else if (strcmp(value,"ptrace")) usage(2);
        }
        else usage(2);
    }
    if (!src || *wd!='/') usage(2);
    if (session.vnc && !session.init && i==argc) session.plasma=true;
    if (i==argc && !session.plasma) session.init=true;
    if (session.init || session.plasma || boot || session.vnc || session.wine) {
        if (backend && !native) usage(2);
        native=true;
    }
    if (session.geometry && !session.vnc && !session.plasma) usage(2);
    if (native) temporary_dir(work);
    char root[PATH_MAX],host[PATH_MAX],input[PATH_MAX];
    char wine[PATH_MAX];
    if (session.wine) {
        if (!realpath(session.wine,wine)) die(session.wine);
        if (snprintf(host,sizeof(host),"%s/bin/sfwine",wine)>=PATH_MAX || access(host,X_OK)) {
            fputs("sfrun: --wine requires a bundle from make wine-runtime\n",stderr);
            return 2;
        }
        session.wine=wine;
    }
    if (!realpath(src,input)) die(src);
    if (directory(input) && !image) strcpy(root,input);
    else {
        int fd=open(input,O_RDONLY|O_CLOEXEC);
        if (fd<0) die(input);
        uint16_t magic;
        char marker[4];
        image=image || (pread(fd,&magic,2,1080)==2 && magic==0xef53) ||
              (pread(fd,marker,4,440)==4 && !memcmp(marker,"SFR1",4));
        close(fd);
        temporary_dir(temp);
        if (!realpath(temp,root)) die(temp);
        if (image) {
            int err=image_unpack(input,root,snapshot,native && !boot?work:NULL);
            if (err) { errno=err; die(input); }
        } else unpack(input,root);
    }
    if (snapshot && !image) { fputs("sfrun: --snapshot requires an image\n",stderr); return 2; }
    if (boot) {
        int err=boot_load(boot,work);
        if (err) { errno=err; die(boot); }
    }
    add_bind(root,"/");
    const char *defaults[]={"/dev","/proc","/sys","/tmp","/etc/resolv.conf"};
    for (unsigned j=0;!native && j<COUNT(defaults);j++)
        if (realpath(defaults[j],host)) add_bind(host,defaults[j]);
    for (unsigned j=0;j<count;j++) {
        char *sep=strchr(binds[j],':');
        if (!sep) usage(2);
        *sep++=0;
        if (!realpath(binds[j],host)) die(binds[j]);
        add_bind(host,sep);
    }
    session.root=root;
    session.cwd=wd;
    int result=native?native_session(&session,argv+i):traced_session(argv+i,wd,image);
    if (image && !snapshot) {
        int err=image_save();
        if (err) {
            fprintf(stderr,"sfrun: failed to save %s (%s). Working tree retained at %s\n",input,strerror(err),temp);
            *temp=0; return 125;
        }
    }
    return result;
}
