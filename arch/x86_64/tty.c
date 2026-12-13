#include "io.h"

/* Linux termios (the kernel layout, without libc's speed fields). */
static struct { u32 in,out,control,local; u8 line,cc[19]; } term = {
    0x500,5,0xbf,0x8a3b,0,{3,28,127,21,4,0,1,0,17,19,26,0,18,15,23,22}
};
static int foreground=1;
static u8 queue[4096];
static unsigned head,ready,editing;
static bool echo_video;
static u8 *at(unsigned index) { return &queue[(head+index)%sizeof(queue)]; }
void tty_putc(char c) {
    if (host_stdio) serial_output(2,&c,1);
    else putc(c);
    if (echo_video) video_char(c);
}
bool tty_ready(void) { return ready!=0; }
i64 tty_read(u64 dst,size_t n,unsigned flags) {
    if (!n) return 0;
    if (!ready) return !(term.local&2) && !term.cc[6] ? 0 : io_wait(flags);
    if (!vm_check(current->vm,dst,MIN(ready,n),RW)) return -E_FAULT;
    size_t len=0;
    while (len<n && ready) {
        u8 c=*at(0);
        head=(head+1)%sizeof(queue); ready--;
        if ((term.local&2) && c==term.cc[4]) break;
        ((u8 *)dst)[len++]=c;
        if ((term.local&2) && c=='\n') break;
    }
    return len;
}
static void input(u8 c) {
    bool echo=term.local&8, canonical=term.local&2;
    if ((term.in&256) && c=='\r') c='\n';
    if ((term.local&1) && c==term.cc[0]) {
        editing=0;
        if (echo) { tty_putc('^'); tty_putc('C'); tty_putc('\n'); }
        signal_group(foreground,2);
        return;
    }
    if (canonical && (c==term.cc[2] || c==8 || c==term.cc[3])) {
        while (editing) {
            editing--;
            if (echo) { tty_putc('\b'); tty_putc(' '); tty_putc('\b'); }
            if (c!=term.cc[3]) break;
        }
        return;
    }
    if (ready+editing>=sizeof(queue)) return;
    *at(ready+editing++)=c;
    if (echo && (!canonical || c!=term.cc[4])) tty_putc(c);
    if (!canonical || c=='\n' || c==term.cc[4] || ready+editing==sizeof(queue)) {
        ready+=editing; editing=0;
    }
}
static void key(u8 code) {
    static bool shift,ctrl;
    static const char plain[]="\0\0331234567890-=\b\tqwertyuiop[]\n\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
    static const char upper[]="\0\033!@#$%^&*()_+\b\tQWERTYUIOP{}\n\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";
    unsigned k=code&127;
    if (k==42 || k==54) shift=code<128;
    if (k==29) ctrl=code<128;
    if (code>=sizeof(plain)-1 || !plain[k]) return;
    input(ctrl ? plain[k]&31 : shift ? upper[k] : plain[k]);
}
void tty_poll(void) {
    for (unsigned i=0;i<128 && (inb(0x3fd)&1);i++) input(inb(0x3f8));
    while (inb(0x64)&1) key(inb(0x60));
}
int tty_ioctl(int fd,unsigned request,u64 ptr) {
    Object *o=object(fd,FILE_OBJ);
    if (!o || o->node->kind!=CONSOLE) return -E_NOTTY;
    u16 size[]={30,80,640,480};
    switch (request) {
    case 0x5401: echo_video=true; return copyout(ptr,&term,sizeof(term))?0:-E_FAULT;
    case 0x5402: case 0x5403: case 0x5404:
        if (!copyin(&term,ptr,sizeof(term))) return -E_FAULT;
        if (request==0x5404) ready=editing=0;
        if (!(term.local&2)) { ready+=editing; editing=0; }
        return 0;
    case 0x540e: return 0;
    case 0x540f: return copyout(ptr,&foreground,4)?0:-E_FAULT;
    case 0x5410: return copyin(&foreground,ptr,4)?0:-E_FAULT;
    case 0x5413: return copyout(ptr,size,sizeof(size))?0:-E_FAULT;
    case 0x541b: return copyout(ptr,&ready,4)?0:-E_FAULT;
    default: return -E_NOTTY;
    }
}
