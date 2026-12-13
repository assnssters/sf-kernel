#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

static int status;
static void interrupt(int sig) { (void)sig; }
static int failure(const char *s) { perror(s); return 1; }
static int cat(const char *file) {
    int fd=file && strcmp(file,"-")?open(file,O_RDONLY):0;
    if (fd<0) return failure(file);
    char buf[2048]; int n;
    while ((n=read(fd,buf,sizeof(buf)))>0) {
        for (int off=0;off<n;) {
            int len=write(1,buf+off,n-off);
            if (len<=0) { n=-1; break; }
            off+=len;
        }
        if (n<0) break;
    }
    if (fd) close(fd);
    return n<0?failure("cat"):0;
}
static const char builtins[]="cd pwd ls cat echo export env mount umount ps uname exit help true false";
static int builtin(int argc,char **v) {
    char buf[512];
    const char *arg=v[1];
    if (!strcmp(*v,"cd")) return chdir(arg?arg:"/")?failure("cd"):0;
    if (!strcmp(*v,"pwd")) {
        if (!getcwd(buf,sizeof(buf))) return failure("pwd");
        puts(buf);
    } else if (!strcmp(*v,"echo")) {
        for (int i=1;i<argc;i++) printf("%s%s",i==1?"":" ",v[i]);
        puts("");
    } else if (!strcmp(*v,"ls")) {
        DIR *dir=opendir(arg?arg:".");
        if (!dir) return failure("ls");
        struct dirent *d;
        while ((d=readdir(dir))) puts(d->d_name);
        closedir(dir);
    } else if (!strcmp(*v,"cat")) {
        if (!arg) return cat(NULL);
        for (int i=1;i<argc;i++) if (cat(v[i])) return 1;
    } else if (!strcmp(*v,"export") && arg) {
        for (int i=1;i<argc;i++) {
            char *p=strchr(v[i],'=');
            if (!p) return 2;
            *p++=0;
            if (setenv(v[i],p,1)) return failure("export");
        }
    } else if (!strcmp(*v,"env") || !strcmp(*v,"export")) {
        for (char **e=environ;*e;e++) puts(*e);
    } else if (!strcmp(*v,"mount")) {
        if (!arg) return cat("/proc/mounts");
        if (argc<3) return 2;
        const char *type=argc>=5 && !strcmp(arg,"-t")?v[2]:v[argc-2];
        return mount(v[argc-2],v[argc-1],type,0,NULL)?failure("mount"):0;
    } else if (!strcmp(*v,"umount")) return !arg?2:umount(arg)?failure("umount"):0;
    else if (!strcmp(*v,"ps")) return cat("/proc/tasks");
    else if (!strcmp(*v,"uname")) {
        struct utsname u;
        if (uname(&u)) return failure("uname");
        if (arg && !strcmp(arg,"-a")) printf("%s %s %s %s %s\n",u.sysname,u.nodename,u.release,u.version,u.machine);
        else puts(u.sysname);
    } else if (!strcmp(*v,"exit")) exit(arg?atoi(arg):status);
    else if (!strcmp(*v,"help")) puts(builtins);
    else if (!strcmp(*v,"true")) return 0;
    else if (!strcmp(*v,"false")) return 1;
    else return -1;
    return 0;
}

typedef struct { char *v[33], *in,*out; int n,append; } Command;
static int redirect(Command *c) {
    for (int i=0;i<2;i++) {
        char *file=i?c->out:c->in;
        if (!file) continue;
        int fd=open(file,i?O_WRONLY|O_CREAT|(c->append?O_APPEND:O_TRUNC):O_RDONLY,0666);
        if (fd<0) return failure(file);
        if (dup2(fd,i)<0) { close(fd); return failure("dup2"); }
        if (fd!=i) close(fd);
    }
    return 0;
}
static int run(Command *cmd,int n,int background) {
    int pids[16],group=0,prev=-1;
    int local=!strcmp(*cmd->v,"cd") || !strcmp(*cmd->v,"export") || !strcmp(*cmd->v,"exit");
    if (n==1 && !background && local) {
        int in=dup(0),out=dup(1);
        if (in<0 || out<0) return failure("dup");
        int rc=redirect(cmd)?1:builtin(cmd->n,cmd->v);
        fflush(stdout); dup2(in,0); dup2(out,1); close(in); close(out);
        if (rc>=0) return rc;
    }
    for (int i=0;i<n;i++) {
        int pipefd[2]={-1,-1};
        if (i+1<n && pipe(pipefd)) return failure("pipe");
        int pid=fork();
        if (pid<0) return failure("fork");
        if (!pid) {
            setpgid(0,group);
            signal(SIGINT,SIG_DFL);
            if (prev>=0) { dup2(prev,0); close(prev); }
            if (pipefd[1]>=0) { dup2(pipefd[1],1); close(pipefd[0]); close(pipefd[1]); }
            if (redirect(cmd+i)) _exit(1);
            int rc=builtin(cmd[i].n,cmd[i].v);
            if (rc>=0) exit(rc);
            execvp(*cmd[i].v,cmd[i].v);
            perror(*cmd[i].v); _exit(127);
        }
        pids[i]=pid;
        if (!group) group=pid;
        setpgid(pid,group);
        if (prev>=0) close(prev);
        if (pipefd[1]>=0) close(pipefd[1]);
        prev=pipefd[0];
    }
    if (background) { printf("[%d]\n",group); return 0; }
    tcsetpgrp(0,group);
    int code=0;
    for (int i=0;i<n;i++) while (waitpid(pids[i],&code,0)<0 && errno==EINTR) {}
    tcsetpgrp(0,getpgrp());
    return WIFEXITED(code)?WEXITSTATUS(code):128+WTERMSIG(code);
}

/* Expand one pipeline at a time so $? and exported names follow execution order. */
static void evaluate(char *p) {
    int execute=1;
    while (*p) {
        Command cmds[16]={0}, *c=cmds;
        char arena[8192], *w=arena,*end=arena+sizeof(arena)-1;
        int redirecting=0;
        for (;;) {
            while (isspace(*p)) p++;
            if (!*p || *p==';' || *p=='&' || (*p=='|' && p[1]=='|')) break;
            if (*p=='|') {
                if (!c->n || redirecting || c==cmds+15) goto invalid;
                c++; p++; continue;
            }
            if (*p=='<' || *p=='>') {
                if (redirecting) goto invalid;
                redirecting=*p++;
                if (redirecting=='>') { c->append=*p=='>'; p+=c->append; }
                continue;
            }
            char *start=w,quote=0;
            while (*p && (quote || !strchr(" \t;|<>&",*p))) {
                if (w>=end) goto invalid;
                if (quote && *p==quote) { quote=0; p++; continue; }
                if (!quote && (*p=='\'' || *p=='"')) { quote=*p++; continue; }
                if (*p=='\\' && quote!='\'' && p[1]) { p++; *w++=*p++; continue; }
                if (*p=='$' && quote!='\'') {
                    p++;
                    if (*p=='?') {
                        if (end-w<12) goto invalid;
                        w+=sprintf(w,"%d",status); p++; continue;
                    }
                    char *name=p;
                    while (isalnum(*p) || *p=='_') p++;
                    char save=*p; *p=0;
                    const char *value=getenv(name); *p=save;
                    if (value) {
                        if (strlen(value)>=(size_t)(end-w)) goto invalid;
                        w=stpcpy(w,value);
                    }
                    continue;
                }
                *w++=*p++;
            }
            if (quote || w>=end) goto invalid;
            *w++=0;
            if (redirecting=='<') c->in=start;
            else if (redirecting=='>') c->out=start;
            else if (c->n<32) c->v[c->n++]=start;
            else goto invalid;
            redirecting=0;
        }
        if (redirecting || (!c->n && (c!=cmds || *p))) goto invalid;
        int op=*p;
        if (op) ++p;
        int twice=(op=='&' || op=='|') && *p==op;
        if (twice) ++p;
        if (execute && c->n) status=run(cmds,c-cmds+1,op=='&' && !twice);
        execute=!twice || (op=='&'?!status:status!=0);
    }
    return;
invalid:
    puts("sfsh: syntax or size limit"); status=2;
}
int main(void) {
    struct termios term;
    tcgetattr(0,&term);
    setvbuf(stdout,NULL,_IONBF,0);
    struct sigaction action={.sa_handler=interrupt};
    sigaction(SIGINT,&action,NULL);
    printf("sfsh pid=%d\n",getpid());
    for (;;) {
        while (waitpid(-1,NULL,WNOHANG)>0) {}
        printf("sfsh$ ");
        char line[4097];
        ssize_t n=read(0,line,sizeof(line)-1);
        if (n<0 && errno==EINTR) { status=130; continue; }
        if (n<=0) return n<0;
        line[n]=0; line[strcspn(line,"\r\n")]=0;
        evaluate(line);
    }
}
