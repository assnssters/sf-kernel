#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

/* Keep one controlling terminal per session. Exiting tty1 shuts down the VM. */
static void session(unsigned number,int sfos) {
    if (number) {
        char name[]="/dev/tty1";
        name[8]+=number-1;
        int fd=open(name,O_RDWR|O_NOCTTY);
        if (fd<0 || setsid()<0 || ioctl(fd,TIOCSCTTY,0)<0) _exit(125);
        for (int i=0;i<3;i++) if (dup2(fd,i)<0) _exit(125);
        close(fd);
    }
    setenv("HOME",access("/root",F_OK)?"/tmp":"/root",1);
    setenv("TERM","linux",number!=0);
    setenv("USER","root",1);
    char path[512];
    int desktop=!access("/.sfgui/xstart",X_OK);
    int windows=!sfos && !access("/Windows/System32",F_OK);
    snprintf(path,sizeof(path),"%s%s%s",getenv("PATH")?getenv("PATH"):"/bin",
             windows?":/Windows/Apps:/Windows/System32":"",desktop?":/.sfgui":"");
    setenv("PATH",path,1);
    if (desktop && number) {
        setenv("DISPLAY",":0",1);
        setenv("WAYLAND_DISPLAY","wayland-0",1);
        setenv("XDG_RUNTIME_DIR","/tmp",1);
        if (!access("/opt/plasma/bin/plasmashell",X_OK)) puts("Start KDE Plasma with xstart | Alt+Esc returns to Bash");
        else puts("Start with xstart | Esc returns to Bash (Alt+Esc in Terminal)");
    }
    setenv("PS1",sfos?"sfos# ":"sf# ",1);
    if (number!=1) setenv("HISTFILE","/dev/null",1);
    if (sfos) {
        FILE *f=fopen("/etc/os-release","r");
        char line[128];
        while (f && fgets(line,sizeof(line),f)) if (!strncmp(line,"PRETTY_NAME=",12)) fputs(line+12,stdout);
        if (f) fclose(f);
    }
    if (number) printf("SF tty%u  |  Ctrl+Alt+F1..F4\n",number);
    else if (getenv("DISPLAY")) puts("Start KDE Plasma with xstart | Alt+Esc returns to Bash");
    fflush(stdout);
    if (number==1 && sfos && !access("/usr/local/bin/sf-login",X_OK)) {
        pid_t pid=fork();
        if (!pid) { execl("/usr/local/bin/sf-login","sf-login",NULL); _exit(127); }
        if (pid>0) waitpid(pid,NULL,0);
    }
    if (!number && getenv("SF_START_PLASMA")) {
        unsetenv("SF_START_PLASMA");
        pid_t pid=fork();
        if (!pid) { execl("/usr/local/bin/xstart","xstart",NULL); _exit(127); }
        if (pid>0) waitpid(pid,NULL,0);
    }
    setenv("SHELL","/bin/bash",1);
    execl("/bin/bash","bash","--noprofile","--norc","-i",NULL);
    setenv("SHELL","/bin/sh",1);
    execl("/bin/sh","sh","-i",NULL);
    execl("/bin/busybox","busybox","sh","-i",NULL);
    _exit(127);
}

int main(int argc,char **argv) {
    int sfos=argc>1 && !strcmp(argv[1],"sfos");
    if (access("/bin/bash",X_OK) && access("/bin/sh",X_OK) && access("/bin/busybox",X_OK)) {
        execl("/sbin/init","/sbin/init",NULL);
        execl("/init","/init",NULL);
        return 127;
    }
    if (getenv("SF_HOST_TTY")) session(0,sfos);
    pid_t sessions[4]={0};
    for (;;) {
        for (unsigned i=0;i<4;i++) if (!sessions[i]) {
            sessions[i]=fork();
            if (!sessions[i]) session(i+1,sfos);
            if (sessions[i]<0 && !i) return 125;
        }
        int status;
        pid_t pid=wait(&status);
        if (pid<0) return 125;
        if (pid==sessions[0]) return WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status);
        for (unsigned i=1;i<4;i++) if (pid==sessions[i] && WIFEXITED(status) && !WEXITSTATUS(status)) sessions[i]=0;
    }
}
