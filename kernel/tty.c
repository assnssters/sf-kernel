#include "io.h"

/* Linux termios (the kernel layout, without libc's speed fields). */
typedef struct { u32 in,out,control,local; u8 line,cc[19]; u32 ispeed,ospeed; } Termios;
typedef struct {
    Termios term;
    int foreground;
    unsigned head,ready,editing;
    bool video;
    u8 queue[4096];
} Terminal;
static Terminal consoles[TTY_COUNT];
static unsigned active;
static Terminal *terminal(unsigned index) {
    Terminal *t=&consoles[index];
    if (!t->foreground) {
        t->foreground=1;
        t->term=(Termios){0x500,5,0xbf,0x8a3b,0,{3,28,127,21,4,0,1,0,17,19,26,0,18,15,23,22},38400,38400};
    }
    return t;
}
void tty_putc(unsigned index,char c) {
    if (!index) {
        if (host_stdio) serial_output(2,&c,1);
        else putc(c);
    }
#ifndef __aarch64__
    if (consoles[index].video) video_char(index,c);
#endif
}
bool tty_ready(unsigned index) { return consoles[index].ready!=0; }
i64 tty_read(Object *o,u64 dst,size_t n) {
    Terminal *t=terminal(o->tty);
    if (!n) return 0;
    if (!t->ready) return !(t->term.local&2) && !t->term.cc[6] ? 0 : io_wait(o->flags);
    if (!vm_check(current->vm,dst,MIN(t->ready,n),RW)) return -E_FAULT;
    size_t len=0;
    while (len<n && t->ready) {
        u8 c=t->queue[t->head];
        t->head=(t->head+1)%sizeof(t->queue); t->ready--;
        if ((t->term.local&2) && c==t->term.cc[4]) break;
        ((u8 *)dst)[len++]=c;
        if ((t->term.local&2) && c=='\n') break;
    }
    return len;
}
static void input(unsigned index,u8 c) {
    Terminal *t=terminal(index);
    Termios *term=&t->term;
    bool echo=term->local&8, canonical=term->local&2;
    if ((term->in&256) && c=='\r') c='\n';
    if ((term->local&1) && c==term->cc[0]) {
        t->editing=0;
        if (echo) { tty_putc(index,'^'); tty_putc(index,'C'); tty_putc(index,'\n'); }
        signal_group(t->foreground,2);
        return;
    }
    if (canonical && (c==term->cc[2] || c==8 || c==term->cc[3])) {
        while (t->editing) {
            t->editing--;
            if (echo) { tty_putc(index,'\b'); tty_putc(index,' '); tty_putc(index,'\b'); }
            if (c!=term->cc[3]) break;
        }
        return;
    }
    if (t->ready+t->editing>=sizeof(t->queue)) return;
    t->queue[(t->head+t->ready+t->editing++)%sizeof(t->queue)]=c;
    if (echo && (!canonical || c!=term->cc[4])) tty_putc(index,c);
    if (!canonical || c=='\n' || c==term->cc[4] || t->ready+t->editing==sizeof(t->queue)) {
        t->ready+=t->editing; t->editing=0;
    }
}
static void activate(unsigned index) {
    if (index>=TTY_COUNT || index==active) return;
    active=index;
#ifndef __aarch64__
    video_switch(index);
#endif
    logstr("[tty] tty"); number(index+1); putc('\n');
}
#ifdef __aarch64__
void tty_poll(void) {
    for (unsigned i=0;i<128 && !(MMIO(0x09000018)&16);i++) input(0,MMIO(0x09000000));
}
#else
/* i8042 auxiliary port, standard three-byte PS/2 mouse packets. */
static bool controller_ready(void) {
    for (unsigned n=0;n<10000;n++) if (!(inb(0x64)&2)) return true;
    return false;
}
void mouse_enable(void) {
    if (!controller_ready()) return;
    outb(0x64,0xa8);
    if (!controller_ready()) return;
    outb(0x64,0xd4);
    if (!controller_ready()) return;
    outb(0x60,0xf4);
}
static void mouse_byte(u8 byte) {
    static u8 bytes[3],count;
    if (!count && (byte==0xfa || !(byte&8))) return;
    bytes[count++]=byte;
    if (count<3) return;
    count=0;
    if (bytes[0]&0xc0) return;
    int dx=bytes[1]-(bytes[0]&16?256:0),dy=bytes[2]-(bytes[0]&32?256:0);
    display_input(active,(SfInput){SF_MOUSE,bytes[0]&7,dx,-dy,0});
}
static void key(u8 code) {
    static bool shift,ctrl,alt,extended;
    static const char plain[]="\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static const char upper[]="\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    unsigned k=code&127;
    if (code==0xe0) { extended=true; return; }
    bool ext=extended; extended=false;
    if (!ext && (k==42 || k==54)) { shift=code<128; return; }
    if (k==29) { ctrl=code<128; return; }
    if (k==56) { alt=code<128; return; }
    if (code<128 && ctrl && alt && k>=59 && k<59+TTY_COUNT) {
        ctrl=alt=false;
        activate(k-59); return;
    }
    int ascii=!ext && k<sizeof(plain)-1?(shift?upper[k]:plain[k]):0;
    if (display_input(active,(SfInput){SF_KEY,k+(ext?128:0),ascii,code<128,shift|ctrl<<1|alt<<2})) return;
    if (code>=128) return;
    if (ext) {
        static const char *seq[84]={[71]="1~",[72]="A",[73]="5~",[75]="D",[77]="C",
                                    [79]="4~",[80]="B",[81]="6~",[82]="2~",[83]="3~"};
        if (k<COUNT(seq) && seq[k]) {
            input(active,27); input(active,'[');
            for (const char *s=seq[k];*s;s++) input(active,*s);
        } else if (k==28) input(active,'\n');
        return;
    }
    if (code>=sizeof(plain)-1 || !plain[k]) return;
    if (alt) input(active,27);
    input(active,ctrl ? plain[k]&31 : shift ? upper[k] : plain[k]);
}
void tty_poll(void) {
    for (unsigned i=0;i<128 && (inb(0x3fd)&1);i++) input(0,inb(0x3f8));
    for (unsigned i=0;i<256;i++) {
        u8 status=inb(0x64); if (!(status&1)) break;
        u8 data=inb(0x60);
        if (status&32) mouse_byte(data); else key(data);
    }
}
#endif
int tty_ioctl(int fd,unsigned request,u64 ptr) {
    Object *o=object(fd,FILE_OBJ);
    if (!o || o->node->kind!=CONSOLE) return -E_NOTTY;
    Terminal *t=terminal(o->tty);
#ifndef __aarch64__
    if (request==SF_DISPLAY_INFO || request==SF_DISPLAY_CAPTURE)
        return current->tty==o->tty?display_read(request,ptr):-E_ACCES;
    if ((request>=SF_DISPLAY_OPEN && request<=SF_DISPLAY_CLOSE) || request==SF_DISPLAY_SURFACE) {
        if (current->tty!=o->tty || (request==SF_DISPLAY_OPEN && t->foreground!=current->pgid)) return -E_ACCES;
        return display_ioctl(o->tty,request,ptr);
    }
#endif
    u16 size[]={30,80,640,480};
    size_t len=request>0xffff?sizeof(Termios):offsetof(Termios,ispeed);
    switch (request) {
    case 0x802c542a: case 0x5401: t->video=true; return copyout(ptr,&t->term,len)?0:-E_FAULT;
    case 0x402c542b: case 0x402c542c: case 0x402c542d:
    case 0x5402: case 0x5403: case 0x5404:
        if (!copyin(&t->term,ptr,len)) return -E_FAULT;
        if (request==0x5404 || request==0x402c542d) t->ready=t->editing=0;
        if (!(t->term.local&2)) { t->ready+=t->editing; t->editing=0; }
        return 0;
    case 0x540e:
        current->tty=o->tty; t->foreground=current->pgid; t->video=true; return 0;
    case 0x540f: return copyout(ptr,&t->foreground,4)?0:-E_FAULT;
    case 0x5410: return copyin(&t->foreground,ptr,4)?0:-E_FAULT;
    case 0x5413: return copyout(ptr,size,sizeof(size))?0:-E_FAULT;
    case 0x541b: return copyout(ptr,&t->ready,4)?0:-E_FAULT;
    case 0x5603: {
        u16 state[]={active+1,0,(1u<<(TTY_COUNT+1))-1};
        return copyout(ptr,state,sizeof(state))?0:-E_FAULT;
    }
    case 0x5606: if (!ptr || ptr>TTY_COUNT) return -E_INVAL; activate(ptr-1); return 0;
    default: return -E_NOTTY;
    }
}
