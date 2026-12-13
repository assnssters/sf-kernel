#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "desktop.h"
#include "draw.h"

static Canvas screen={NULL,SF_WIDTH,SF_HEIGHT};
static uint32_t *sky;
static const char *const backend[]={"X11","Wayland","Win32"};
static const char *const apps[]={"/.sfgui/clock","/.sfgui/memory","/.sfgui/notes.exe"};
static const uint32_t accent[]={0x17659e,0x00776f,0x6952bf};
static View *stack[24],*drag;
static pid_t children[24];
static int count,mx=516,my=654,buttons,grab_x,grab_y;
static volatile sig_atomic_t quit;
bool dirty=true;

int listener(const char *path) {
    int fd=socket(AF_UNIX,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    if (fd<0) return -1;
    struct sockaddr_un addr={.sun_family=AF_UNIX};
    snprintf(addr.sun_path,sizeof(addr.sun_path),"%s",path);
    if (bind(fd,(void *)&addr,sizeof(addr)) || listen(fd,8)) { close(fd); return -1; }
    return fd;
}
static int index_of(View *v) {
    for (int i=0;i<count;i++) if (stack[i]==v) return i;
    return -1;
}
static View *focus(void) {
    for (int i=count-1;i>=0;i--) if (stack[i]->mapped && !stack[i]->hidden) return stack[i];
    return NULL;
}
static void raise_view(View *v) {
    int i=index_of(v); if (i<0) return;
    memmove(stack+i,stack+i+1,(count-i-1)*sizeof(View *));
    stack[count-1]=v; v->hidden=false; dirty=true;
}
View *create(enum Backend kind,void *client,void (*send)(View *,SfInput)) {
    if (count==(int)COUNT(stack)) return NULL;
    View *v=calloc(1,sizeof(*v)); if (!v) return NULL;
    v->kind=kind; v->client=client; v->send=send;
    strcpy(v->title,backend[kind]);
    v->x=(int[]){88,536,135}[kind]; v->y=(int[]){89,304,412}[kind];
    for (int i=0;i<count;i++) if (stack[i]->kind==kind) { v->x+=28; v->y+=28; }
    stack[count++]=v;
    return v;
}
void destroy(View *v) {
    int i=index_of(v); if (i<0) return;
    if (drag==v) drag=NULL;
    memmove(stack+i,stack+i+1,(count-i-1)*sizeof(View *)); count--;
    free(v->pixels); free(v); dirty=true;
}
void present(View *v) {
    if (!v->mapped) {
        v->mapped=true;
        v->x=clamp(v->x,0,max(0,SF_WIDTH-v->w));
        v->y=clamp(v->y,TOP,max(TOP,BOTTOM-v->h-BAR));
        printf("[sfscreen] %s mapped %s %dx%d\n",backend[v->kind],v->title,v->w,v->h);
        raise_view(v);
    }
    dirty=true;
}
static void win_event(View *v,SfInput ev) {
    SfMessage m={.id=v->id};
    if (ev.type==CLOSE) m.msg=0x10;
    else if (ev.type==SF_KEY) {
        m.msg=ev.y?0x100:0x101;
        int k=ev.x; if (k>='a' && k<='z') k-=32;
        m.key=k=='\n'?13:k; m.param=1|(ev.code<<16)|((ev.mods&1)<<25);
    } else {
        m.msg=ev.type==MOTION?0x200:ev.code?0x201:0x202;
        m.key=ev.code; m.param=(ev.y<<16)|(ev.x&65535);
    }
    ioctl(0,SF_DISPLAY_SEND,&m);
}
static void windows(void) {
    SfWindow list[SF_WIN_COUNT];
    int n=ioctl(0,SF_DISPLAY_LIST,list);
    if (n<0) return;
    for (int i=count-1;i>=0;i--) if (stack[i]->kind==WIN32) {
        int j=0; while (j<n && list[j].id!=stack[i]->id) j++;
        if (j==n) destroy(stack[i]);
    }
    for (int i=0;i<n;i++) {
        SfWindow *w=list+i; View *v=NULL;
        for (int j=0;j<count;j++) if (stack[j]->kind==WIN32 && stack[j]->id==w->id) v=stack[j];
        if (!v) {
            v=create(WIN32,NULL,win_event); if (!v) continue;
            v->id=w->id; v->w=clamp(w->w,160,990); v->h=clamp(w->h,120,670)-BAR;
            if (w->x<SF_WIDTH) v->x=w->x;
            if (w->y<SF_HEIGHT) v->y=w->y;
        }
        strcpy(v->title,w->title); strcpy(v->text,w->text); present(v);
    }
}
typedef struct { int x,y,w,h; } Rect;
static Rect bounds(View *v) {
    if (v->maximized) return (Rect){8,TOP,SF_WIDTH-16,BOTTOM-TOP};
    return (Rect){v->x,v->y,max(154,v->w),v->h+BAR};
}
static bool inside(Rect r) { return mx>=r.x && mx<r.x+r.w && my>=r.y && my<r.y+r.h; }
static void icon(int x,int y,int kind) {
    rounded(screen,x,y,20,20,5,accent[kind],256);
    if (kind==X11) {
        line(screen,x+5,y+5,x+14,y+14,0xffffff); line(screen,x+5,y+14,x+14,y+5,0xffffff);
    } else if (kind==WAYLAND) {
        for (int j=0;j<3;j++) box(screen,x+5+4*j,y+11-j*3,2,4+j*3,0xffffff);
    } else for (int j=0;j<3;j++) box(screen,x+5,y+5+4*j,j==2?6:10,2,0xffffff);
}
/* Compact/expanded title, optional subtitle, active and inactive states
 * follow Microsoft.UI.Xaml.Controls.TitleBar. See third_party/winui. */
static void title_bar(View *v,Rect r,bool active) {
    int x=r.x,y=r.y,w=r.w;
    uint32_t fg=active?0x162336:0x596878;
    rounded(screen,x,y,w,BAR+10,9,active?0xf6f9ff:0xe1e8f1,256);
    icon(x+10,y+8,v->kind);
    int end=label(screen,x+40,y+9,v->title,1,fg,x+w-118);
    if (w>280) label(screen,end+12,y+10,backend[v->kind],0,0x68788a,x+w-115);
    for (int i=0;i<3;i++) {
        int left=x+w-36*(i+1),cx=left+18,cy=y+18;
        bool over=inside((Rect){left,y,36,BAR});
        if (over) rounded(screen,left+1,y+1,34,34,6,i?0xd5dfec:0xc42b1c,256);
        uint32_t color=over && !i?0xffffff:fg;
        if (!i) {
            line(screen,cx-5,cy-5,cx+5,cy+5,color); line(screen,cx-5,cy+5,cx+5,cy-5,color);
        } else if (i==1) {
            box(screen,cx-5,cy-5,11,1,color); box(screen,cx-5,cy+5,11,1,color);
            box(screen,cx-5,cy-5,1,11,color); box(screen,cx+5,cy-5,1,11,color);
        } else box(screen,cx-5,cy,11,1,color);
    }
}
static void paint(View *v) {
    Rect r=bounds(v);
    int x=r.x,y=r.y,w=r.w,h=r.h;
    for (int i=12;i>=0;i-=3) rounded(screen,x-i,y+5-i,w+i*2,h+i*2,10+i,0x041422,21);
    rounded(screen,x-1,y-1,w+2,h+2,10,0xffffff,160);
    rounded(screen,x,y,w,h,9,0xffffff,256);
    title_bar(v,r,focus()==v);
    y+=BAR; h-=BAR;
    if (v->kind==WIN32) {
        box(screen,x,y,w,h-6,0xffffff);
        box(screen,x,y,w,1,0xd9e1e9);
        int px=x+20,py=y+20;
        for (const char *p=v->text;*p && py<y+h-25;p++) {
            if (*p=='\n' || px>x+w-32) { py+=22; px=x+20; }
            if (*p!='\n') px=label(screen,px,py,(char[]){*p,0},2,0x182938,x+w-10);
        }
    } else if (v->pixels && v->w && v->h) {
        for (int j=0;j<h && y+j<SF_HEIGHT;j++) {
            int margin=j>=h-3?3:0;
            uint32_t *src=v->pixels+(j*v->h/h)*v->w;
            if (v->w==w && x>=0 && x+w<=SF_WIDTH)
                memcpy(screen.px+(y+j)*SF_WIDTH+x+margin,src+margin,(w-margin*2)*4);
            else for (int i=margin;i<w-margin;i++) dot(screen,x+i,y+j,src[i*v->w/w]);
        }
    }
}
static void render(void) {
    memcpy(screen.px,sky,SF_WIDTH*SF_HEIGHT*4);
    box(screen,0,0,SF_WIDTH,34,0x10263c);
    label(screen,20,8,"SF",1,0x85dfd4,50);
    label(screen,52,8,"Desktop",1,0xffffff,155);
    label(screen,152,9,"Alt+Tab    Switch        Alt+F4    Close        Esc    Terminal",0,0xb9cde0,800);
    char clock[32]; time_t now=time(NULL);
    strftime(clock,sizeof(clock),"%a   %d %b     %H:%M UTC",gmtime(&now));
    label(screen,835,9,clock,0,0xf9faff,1020);
    for (int i=0;i<count;i++) if (stack[i]->mapped && !stack[i]->hidden) paint(stack[i]);
    int w=3*122+12,x=(SF_WIDTH-w)/2;
    rounded(screen,x,703,w,52,16,0xeaf2ff,245);
    for (int i=0;i<3;i++) {
        int u=x+6+122*i;
        bool on=focus() && (int)focus()->kind==i;
        if (on || inside((Rect){u,708,120,42})) rounded(screen,u,708,120,42,12,0xffffff,235);
        icon(u+12,719,i); label(screen,u+41,720,(const char *[]){"Clock","Memory","Notes"}[i],1,0x152d43,u+119);
        if (on) rounded(screen,u+49,747,22,3,1,accent[i],256);
    }
    for (int j=0;j<18;j++) for (int i=0;i<=j*2/3;i++) {
        if (j>12 && i>4 && i<j-6) continue;
        dot(screen,mx+i,my+j,i==0 || i==j*2/3 || j>=16?0x132535:0xffffff);
    }
    if (ioctl(0,SF_DISPLAY_FLIP,screen.px)<0) { perror("display"); quit=1; }
    dirty=false;
}
static void spawn(char *const args[]) {
    pid_t child=fork();
    if (!child) {
        if (strchr(args[0],'/')) execv(args[0],args);
        else {
            const char *path=getenv("PATH");
            char *paths=strdup(path?path:"/bin"),*p=paths,*dir;
            while (p && (dir=strsep(&p,":"))) {
                char name[512];
                if (snprintf(name,sizeof(name),"%s/%s",*dir?dir:".",args[0])>=(int)sizeof(name)) continue;
                execv(name,args);
                if (errno!=ENOENT && errno!=ENOTDIR) break;
            }
        }
        perror(args[0]); _exit(127);
    }
    if (child<0) { perror("fork"); return; }
    for (unsigned i=0;i<COUNT(children);i++) if (!children[i]) { children[i]=child; break; }
}
static bool reap(void) {
    int status,pid;
    while ((pid=waitpid(-1,&status,WNOHANG))>0) {
        for (unsigned i=0;i<COUNT(children);i++) if (children[i]==pid) children[i]=0;
        printf("[sfscreen] child %d status=%d\n",pid,status);
    }
    return pid==0;
}
static void launch(int i) { spawn((char *[]){(char *)apps[i],NULL}); }
static void action(View *v,int n) {
    if (!n) v->send(v,(SfInput){.type=CLOSE});
    if (n==1) v->maximized=!v->maximized;
    if (n==2) v->hidden=true;
    dirty=true;
}
static void pointer(SfInput ev) {
    mx=clamp(mx+ev.x,0,SF_WIDTH-1); my=clamp(my+ev.y,0,SF_HEIGHT-1); dirty=true;
    bool down=(ev.code&1) && !(buttons&1),up=!(ev.code&1) && (buttons&1);
    buttons=ev.code;
    if (drag) {
        drag->x=clamp(mx-grab_x,0,SF_WIDTH-max(154,drag->w));
        drag->y=clamp(my-grab_y,TOP,BOTTOM-BAR);
        if (up) drag=NULL;
        return;
    }
    if (down && my>=703) {
        for (int i=0;i<3;i++) if (inside((Rect){329+i*122,708,120,42})) {
            for (int j=count-1;j>=0;j--) if ((int)stack[j]->kind==i && stack[j]->mapped) {
                raise_view(stack[j]); return;
            }
            launch(i); return;
        }
    }
    for (int i=count-1;i>=0;i--) {
        View *v=stack[i]; Rect r=bounds(v);
        if (!v->mapped || v->hidden || !inside(r)) continue;
        if (v->kind!=WAYLAND || my<r.y+BAR) wayland_leave();
        if (down) raise_view(v);
        int x=mx-r.x,y=my-r.y;
        if (y<BAR) {
            if (down && x>=r.w-108) action(v,(r.w-1-x)/36);
            else if (down && !v->maximized) { drag=v; grab_x=x; grab_y=y; }
        } else {
            v->send(v,(SfInput){down || up?BUTTON:MOTION,buttons&1,x*v->w/r.w,(y-BAR)*v->h/(r.h-BAR),0});
        }
        return;
    }
    wayland_leave();
}
static void input(SfInput ev) {
    if (ev.type==SF_REPAINT) { dirty=true; return; }
    if (ev.type==SF_WINDOWS) { windows(); return; }
    if (ev.type==SF_MOUSE) { pointer(ev); return; }
    if (ev.y && ev.code==1) { quit=1; return; }
    View *v=focus();
    if (ev.mods&4) {
        if (!ev.y) return;
        if (ev.code==15) {
            for (int i=0;i<count;i++) if (stack[i]->mapped && stack[i]!=v) { raise_view(stack[i]); break; }
        } else if (v && ev.code==62) action(v,0);
        else if (v && ev.code==28) action(v,1);
        else if (v && ev.code==50) action(v,2);
        return;
    }
    if (v) v->send(v,ev);
}
static void stop(int sig) { (void)sig; quit=1; }
int main(int argc,char **argv) {
    setbuf(stdout,NULL);
    if (ioctl(0,SF_DISPLAY_OPEN,0)<0) { perror("sfscreen: controlling console"); return 1; }
    signal(SIGINT,stop); signal(SIGTERM,stop); signal(SIGPIPE,SIG_IGN);
    setenv("DISPLAY",":0",1); setenv("XDG_RUNTIME_DIR","/tmp",1); setenv("WAYLAND_DISPLAY","wayland-0",1);
    int fd=open("/.sfgui/sky.rgb",O_RDONLY|O_CLOEXEC);
    sky=mmap(NULL,SF_WIDTH*SF_HEIGHT*4,PROT_READ,MAP_PRIVATE,fd,0); close(fd);
    screen.px=malloc(SF_WIDTH*SF_HEIGHT*4);
    if (sky==MAP_FAILED || !screen.px || x11_start() || wayland_start()) { perror("sfscreen"); return 1; }
    puts("[sfscreen] DISPLAY=:0 WAYLAND_DISPLAY=wayland-0 1024x768");
    if (argc<2) for (int i=0;i<3;i++) launch(i);
    else if (strcmp(argv[1],"--empty")) spawn(argv+1);
    time_t minute=0;
    while (!quit) {
        SfInput event;
        while (ioctl(0,SF_DISPLAY_INPUT,&event)>0) input(event);
        x11_dispatch();
        if (wayland_dispatch()<0 && errno!=EINTR) { perror("Wayland"); return 1; }
        reap();
        if (minute!=time(NULL)/60) { minute=time(NULL)/60; dirty=true; }
        if (dirty) { wayland_focus(focus()); render(); }
    }
    for (int i=count-1;i>=0;i--) stack[i]->send(stack[i],(SfInput){.type=CLOSE});
    /* Flush close events before tearing down either socket. Reap programs
     * launched by this session, including commands without windows. */
    for (int i=0;i<50 && reap();i++) { x11_dispatch(); wayland_dispatch(); }
    for (unsigned i=0;i<COUNT(children);i++) if (children[i]) kill(children[i],SIGTERM);
    for (int i=0;i<15 && reap();i++) usleep(10000);
    for (unsigned i=0;i<COUNT(children);i++) if (children[i]) kill(children[i],SIGKILL);
    while (wait(NULL)>0) {}
    wayland_stop();
    ioctl(0,SF_DISPLAY_CLOSE,0);
    puts("[sfscreen] session ended");
    return 0;
}
