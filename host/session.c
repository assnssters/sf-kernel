/* The Linux kernel loads the guest's ELFs and implements its PTYs, sockets and
 * process tree. Only the nested X server lives outside the guest mount namespace. */
#include "sf.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t guest,server;
static const char *const mounts[]={"/.sfinit","/.sfgui","/.sfbin"};
static void terminate(int sig) {
    if (guest>0) kill(guest,sig);
    if (server>0) kill(server,SIGTERM);
}
static void child(void) {
    signal(SIGINT,SIG_DFL); signal(SIGQUIT,SIG_DFL);
    signal(SIGTERM,SIG_DFL); signal(SIGHUP,SIG_DFL);
    if (prctl(PR_SET_PDEATHSIG,SIGKILL)) _exit(126);
}
static void stop_server(void) {
    if (server<=0) return;
    kill(server,SIGTERM);
    while (waitpid(server,NULL,0)<0 && errno==EINTR) {}
    server=0;
}
static bool endpoint(char *spec,char **ip,char **port,bool *ipv6) {
    char *sep=strrchr(spec,':');
    if (!sep || !sep[1] || strspn(sep+1,"0123456789")!=strlen(sep+1)) return false;
    long n=strtol(sep+1,NULL,10);
    if (n<1 || n>65535) return false;
    *port=sep+1; *sep=0;
    if (*spec=='[' && sep>spec+1 && sep[-1]==']') { sep[-1]=0; spec++; }
    *ip=!strcmp(spec,"localhost")?"127.0.0.1":spec;
    unsigned char addr[16];
    *ipv6=inet_pton(AF_INET6,*ip,addr)==1;
    return *ipv6 || inet_pton(AF_INET,*ip,addr)==1;
}
static void write_cookie(int fd,const char *host,const unsigned char cookie[16]) {
    /* Some clients (including Python Xlib) require FamilyLocal and an
     * exact hostname. libXau also supports FamilyWild. -displayfd picks
     * the number later, so leave the display field empty in all records. */
    unsigned char record[320];
    size_t n=host?strlen(host):0;
    if (n>255) { errno=ENAMETOOLONG; die("Xauthority hostname"); }
    record[0]=host?1:255; record[1]=host?0:255;
    record[2]=0; record[3]=n;
    if (n) memcpy(record+4,host,n);
    memcpy(record+n+4,"\0\0\0\x12" "MIT-MAGIC-COOKIE-1\0\x10",24);
    memcpy(record+n+28,cookie,16);
    if (write(fd,record,n+44)!=(ssize_t)n+44) die("Xauthority");
}
static int start_server(Session *s,char *display,char *auth) {
    char *ip=NULL,*port=NULL;
    bool ipv6=false;
    if (s->vnc && !endpoint(s->vnc,&ip,&port,&ipv6)) {
        fputs("sfrun: expected --vnc IP:PORT or [IPv6]:PORT (1-65535)\n",stderr);
        return 2;
    }
    if (!s->vnc && !getenv("DISPLAY")) {
        fputs("sfrun: --plasma needs an X11 display or --vnc IP:PORT\n",stderr);
        return 2;
    }
    unsigned char cookie[16];
    if (getrandom(cookie,sizeof(cookie),0)!=sizeof(cookie)) die("X11 cookie");
    if (snprintf(auth,PATH_MAX,"%s/Xauthority",s->work)>=PATH_MAX) return 2;
    int fd=open(auth,O_CREAT|O_EXCL|O_WRONLY|O_CLOEXEC,0600);
    if (fd<0) die("Xauthority");
    char hostname[256];
    write_cookie(fd,NULL,cookie);
    write_cookie(fd,"sfos",cookie);
    if (!gethostname(hostname,sizeof(hostname)) && strcmp(hostname,"sfos")) write_cookie(fd,hostname,cookie);
    if (close(fd)) die("Xauthority");
    int ready[2];
    if (pipe(ready)) die("display pipe");
    server=fork();
    if (server<0) die("X server fork");
    if (!server) {
        child();
        close(ready[0]);
        char number[16];
        snprintf(number,sizeof(number),"%d",ready[1]);
        char *common[]={"-displayfd",number,"-auth",auth,"-nolisten","tcp","-noreset","-dpi","96",
                        "-extension","MIT-SHM"};
        char *vnc[]={"Xtigervnc","-geometry",s->geometry,"-depth","24","-SecurityTypes","None",
                     "-rfbport",port,"-interface",ip,ipv6?"-UseIPv4=0":"-UseIPv6=0","-desktop","SFOS Plasma"};
        char *nested[]={"Xephyr","-screen",s->geometry,"-title","SFOS Plasma"};
        char *argv[COUNT(vnc)+COUNT(common)+1]={0};
        size_t size=s->vnc?sizeof(vnc):sizeof(nested);
        memcpy(argv,s->vnc?vnc:nested,size);
        memcpy(argv+size/sizeof(char *),common,sizeof(common));
        execvp(argv[0],argv);
        perror(argv[0]); _exit(127);
    }
    close(ready[1]);
    struct pollfd p={.fd=ready[0],.events=POLLIN};
    /* Xorg can send the number and the line terminator in separate writes. */
    int n=0;
    while (n<12 && poll(&p,1,60000)>0) {
        char ch;
        if (read(ready[0],&ch,1)!=1 || (ch!='\n' && (ch<'0' || ch>'9'))) break;
        display[++n]=ch;
        if (ch=='\n') break;
    }
    close(ready[0]);
    if (n<2 || display[n]!='\n') {
        fputs("sfrun: X server startup failed\n",stderr);
        stop_server(); return 125;
    }
    display[0]=':'; display[n]=0;
    fprintf(stderr,"sfrun: X11 %s %s",display,s->geometry);
    if (s->vnc) fprintf(stderr," | VNC %s%s%s:%s",ipv6?"[":"",ip,ipv6?"]":"",port);
    fputc('\n',stderr);
    return 0;
}

static bool windows_command(const char *name) {
    const char *ext=strrchr(name,'.');
    return ext && (!strcasecmp(ext,".exe") || !strcasecmp(ext,".msi"));
}
static void run(Session *s,char **cmd,char *display,char *auth) {
    char *args[192+3*BIND_MAX+ARG_MAX_SF];
    size_t n=0;
#define APPEND(...) do { char *a[]={__VA_ARGS__}; memcpy(args+n,a,sizeof(a)); n+=COUNT(a); } while (0)
    APPEND("bwrap","--die-with-parent","--unshare-user","--uid","0","--gid","0",
           "--unshare-pid","--unshare-ipc","--unshare-uts","--hostname","sfos",
           "--bind",(char *)s->root,"/","--proc","/proc","--dev","/dev",
           "--dev-bind","/dev/pts","/dev/pts","--ro-bind","/sys","/sys",
           "--tmpfs","/tmp","--tmpfs","/run","--ro-bind-try","/etc/resolv.conf","/etc/resolv.conf",
           "--chdir",(char *)s->cwd,"--clearenv","--setenv","HOME","/root","--setenv","USER","root",
           "--setenv","PATH","/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/.sfbin:/.sfgui",
           "--setenv","TERM",getenv("TERM")?getenv("TERM"):"linux","--setenv","LANG","C.UTF-8",
           "--setenv","SF_HOST_TTY","1");
    if (s->init) APPEND("--as-pid-1");
    char boot[COUNT(mounts)][PATH_MAX];
    bool init=false;
    for (unsigned i=0;i<COUNT(mounts);i++) {
        if (snprintf(boot[i],PATH_MAX,"%s%s",s->work,mounts[i])>=PATH_MAX) _exit(2);
        if (!access(boot[i],F_OK)) {
            APPEND("--ro-bind",boot[i],(char *)mounts[i]);
            if (!i) init=true;
        }
    }
    if (*display) APPEND("--ro-bind",auth,"/run/Xauthority","--setenv","XAUTHORITY","/run/Xauthority",
                         "--setenv","DISPLAY",display,"--setenv","SF_RESOLUTION",s->geometry);
    for (int i=1;i<config.count;i++) APPEND("--bind",config.binds[i].host,config.binds[i].guest);
    bool windows=s->wine && *cmd && windows_command(cmd[0]);
    if (s->wine) {
        APPEND("--ro-bind",(char *)s->wine,"/run/sf-wine","--setenv","PATH",
               "/run/sf-wine/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin:/.sfbin:/.sfgui",
               "--setenv","WINEPREFIX","/root/.sf-wine");
        if (windows || (*cmd && !strcmp(*cmd,"sfwine"))) APPEND("--setenv","SF_WINE_WAIT","1");
    }
    if (s->init && s->plasma) APPEND("--setenv","SF_START_PLASMA","1");
    APPEND("--");
    if (*cmd) {
        if (windows) APPEND("/run/sf-wine/bin/sfwine");
        for (unsigned i=0;cmd[i];i++) {
            if (i>=ARG_MAX_SF) _exit(2);
            args[n++]=cmd[i];
        }
    } else if (s->plasma && !s->init) APPEND("/usr/local/bin/xstart");
    else if (init) APPEND("/.sfinit","sfos");
    else {
        char *options[]={"/.sfinit","/sbin/init","/init","/usr/sbin/sfos-init","/bin/bash","/bin/sh"};
        char host[PATH_MAX],guest_path[PATH_MAX];
        for (unsigned j=0;j<COUNT(options);j++) {
            if (resolve(getpid(),AT_FDCWD,options[j],true,guest_path,host) || access(host,X_OK)) continue;
            APPEND(options[j]);
            if (!j) APPEND("sfos");
            break;
        }
        if (!strcmp(args[n-1],"--")) { fputs("sfrun: no guest init or shell\n",stderr); _exit(127); }
    }
    args[n]=NULL;
    execvp(args[0],args);
    perror("sfrun: bwrap"); _exit(127);
#undef APPEND
}

int native_session(Session *s,char **cmd) {
    if (!s->geometry) s->geometry="1280x800";
    int w,h;
    char tail;
    if (sscanf(s->geometry,"%4dx%4d%c",&w,&h,&tail)!=2 || w<800 || w>1920 || w%8 || h<600 || h>1080) {
        fputs("sfrun: expected 800x600 to 1920x1080 with width divisible by eight\n",stderr);
        return 2;
    }
    char display[16]={0},auth[PATH_MAX];
    signal(SIGTERM,terminate); signal(SIGHUP,terminate);
    signal(SIGINT,SIG_IGN); signal(SIGQUIT,SIG_IGN);
    if (s->plasma || s->vnc) {
        int rc=start_server(s,display,auth);
        if (rc) return rc;
    }
    /* bwrap creates missing destinations in the writable tree. Only remove
     * empty mount points that this session added for archive programs. */
    bool added[COUNT(mounts)]={0};
    int root=open(s->root,O_DIRECTORY|O_CLOEXEC),work=open(s->work,O_DIRECTORY|O_CLOEXEC);
    if (root<0 || work<0) { stop_server(); die("session directory"); }
    for (unsigned i=0;i<COUNT(mounts);i++) {
        const char *name=mounts[i]+1;
        struct stat st;
        if (!fstatat(work,name,&st,AT_SYMLINK_NOFOLLOW) &&
            fstatat(root,name,&st,AT_SYMLINK_NOFOLLOW)<0 && errno==ENOENT) added[i]=true;
    }
    close(work);
    guest=fork();
    if (guest<0) { stop_server(); die("fork"); }
    if (!guest) { child(); run(s,cmd,display,auth); }
    int status;
    for (;;) {
        pid_t pid=waitpid(-1,&status,0);
        if (pid<0 && errno==EINTR) continue;
        if (pid<0) { stop_server(); die("session wait"); }
        if (pid==guest) break;
        if (pid==server) { server=0; kill(guest,SIGTERM); }
    }
    guest=0;
    stop_server();
    for (unsigned i=0;i<COUNT(mounts);i++) if (added[i]) {
        const char *name=mounts[i]+1;
        struct stat st;
        if (!fstatat(root,name,&st,AT_SYMLINK_NOFOLLOW) &&
            (i?S_ISDIR(st.st_mode):S_ISREG(st.st_mode) && !st.st_size))
            unlinkat(root,name,i?AT_REMOVEDIR:0);
    }
    close(root);
    return WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
}
