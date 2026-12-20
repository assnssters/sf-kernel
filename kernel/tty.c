#include "io.h"

/* Linux termios (the kernel layout, without libc's speed fields). */
typedef struct { u32 in,out,control,local; u8 line,cc[19]; u32 ispeed,ospeed; } Termios;
typedef struct {
    Termios term;
    int foreground;
    unsigned head,ready,editing;
    bool video,vt_output;
    u8 queue[4096];
} Terminal;
typedef struct {
    Terminal input;
    Pipe output;
    Node *slave;
    int session;
    unsigned display_tty;
    u16 size[4];
    bool locked,hung_up,opened;
} Pty;
/* A PTY session keeps its originating display VT. Only its stream, line
 * discipline and foreground job belong to the new controlling terminal. */
static Pty *pairs[16];
static Terminal consoles[TTY_COUNT];
static unsigned active;
static const Termios defaults={0x500,5,0xbf,0x8a3b,0,{3,28,127,21,4,0,1,0,17,19,26,0,18,15,23,22},38400,38400};
static Terminal *terminal(unsigned index) {
    if (index>=TTY_COUNT) return &pairs[index-TTY_COUNT]->input;
    Terminal *t=consoles+index;
    if (!t->foreground) {
        t->foreground=1;
        t->term=defaults;
    }
    return t;
}
static Pty *session_pty(int sid) {
    if (!sid) return NULL;
    for (unsigned i=0;i<COUNT(pairs);i++)
        if (pairs[i] && !pairs[i]->hung_up && pairs[i]->session==sid) return pairs[i];
    return NULL;
}
static ConsoleSession binding(const Task *t) {
    if (t->abi==WINDOWS) return t->vm->console;
    return (ConsoleSession){t->sid,t->pgid,t->detached_console};
}
ConsoleSession tty_session(const Task *t) {
    ConsoleSession s=binding(t);
    if (s.pty && !session_pty(s.sid)) s.pgid=0;
    return s;
}
int tty_open(Object *o) {
    Node *n=o->node;
    if (n->kind==PTMX) {
        unsigned i=0;
        while (i<COUNT(pairs) && pairs[i]) i++;
        if (i==COUNT(pairs)) return -E_AGAIN;
        Pty *p=kmalloc(sizeof(*p));
        if (!p) return -E_NOMEM;
        p->slave=devpts_add(i);
        if (!p->slave) { kfree(p); return -E_NOMEM; }
        p->input.term=defaults; p->locked=true; p->display_tty=current->tty;
        o->tty=TTY_COUNT+i; pairs[i]=p;
        return 0;
    }
    if (equal(n->path,"/dev/tty")) {
        ConsoleSession s=binding(current);
        if (!s.pgid) return -E_NXIO;
        if (s.pty) {
            Pty *p=session_pty(s.sid);
            if (!p) return -E_NXIO;
            o->node=n=p->slave;
        }
    }
    if (n->kind==PTS) {
        Pty *p=pairs[n->ino];
        if (!p || p->hung_up || p->locked) return -E_IO;
        if (current->abi==WINDOWS) {
            ConsoleSession s=tty_session(current);
            if (!s.pgid || !s.pty || s.sid!=p->session || current->tty!=p->display_tty) return -E_ACCES;
        }
        if (current->abi==LINUX && !(o->flags&256) && current->detached_console && current->pid==current->sid &&
            !p->session && !session_pty(current->sid)) {
            p->session=current->sid; p->input.foreground=current->pgid;
        }
        o->tty=TTY_COUNT+n->ino; p->opened=true;
        return 0;
    }
    o->tty=current->tty;
    if (starts(n->path,"/dev/tty") && n->path[8]>='1' && n->path[8]<'1'+TTY_COUNT) {
        o->tty=n->path[8]-'1';
        if (current->abi==WINDOWS) {
            ConsoleSession s=tty_session(current);
            if (!s.pgid || s.pty || o->tty!=current->tty) return -E_ACCES;
        }
    }
    if (current->abi==WINDOWS && n->kind==CONSOLE) {
        ConsoleSession s=tty_session(current);
        bool physical=equal(n->path,"/dev/console") || equal(n->path,"/dev/ttyS0") ||
                      (starts(n->path,"/dev/tty") && n->path[8]>='1' && n->path[8]<'1'+TTY_COUNT);
        if (!s.pgid || (physical && (s.pty ||
            (equal(n->path,"/dev/ttyS0") && current->tty)))) return -E_ACCES;
    }
    if (equal(n->path,"/dev/ttyS0")) o->tty=0;
    return 0;
}
static void notify(unsigned index,unsigned sig) {
    Pty *p=index>=TTY_COUNT?pairs[index-TTY_COUNT]:NULL;
    int group=terminal(index)->foreground;
    if (!group || (p && !p->session)) return;
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (!t) continue;
        /* A hangup still goes to the last foreground group. */
        ConsoleSession s=binding(t);
        if (s.pgid!=group || (p?(!s.pty || s.sid!=p->session):(s.pty || t->tty!=index))) continue;
        if (t->abi==WINDOWS?process_find(t->pid)==t:!p || t->tid==t->pid) send_signal(t->tid,sig);
    }
}
void tty_end_session(int sid) {
    for (unsigned i=0;i<COUNT(pairs);i++) {
        Pty *p=pairs[i];
        if (!p || p->session!=sid) continue;
        if (!p->hung_up) notify(TTY_COUNT+i,1);
        p->session=p->input.foreground=0;
    }
}
void tty_close(Object *o) {
    unsigned id=o->tty-TTY_COUNT;
    Pty *p=pairs[id];
    if (o->node->kind==PTMX) {
        p->hung_up=true; vfs_name(p->slave,"");
        notify(o->tty,1); /* SIGHUP to the foreground job */
    }
    if (p->hung_up && !p->slave->opened) { pairs[id]=NULL; kfree(p); }
}
static bool emit(Pty *p,char c) {
    Pipe *out=&p->output;
    bool crlf=c=='\n' && (p->input.term.out&5)==5;
    if (out->used+1+crlf>sizeof(out->data)) return false;
    if (crlf) out->data[(out->head+out->used++)%sizeof(out->data)]='\r';
    out->data[(out->head+out->used++)%sizeof(out->data)]=c;
    return true;
}
static void tty_putc(unsigned index,char c) {
    if (index>=TTY_COUNT) { emit(pairs[index-TTY_COUNT],c); return; }
    if (!index) {
        if (host_stdio) serial_output(2,&c,1);
        else putc(c);
    }
#ifndef __aarch64__
    if (consoles[index].video) video_char(index,c);
#endif
}
unsigned tty_events(Object *o) {
    Terminal *t=terminal(o->tty);
    if (o->tty<TTY_COUNT) return 4|!!t->ready;
    Pty *p=pairs[o->tty-TTY_COUNT];
    if (o->node->kind==PTMX) {
        bool room=t->ready+t->editing<sizeof(t->queue);
        return (p->output.used?1:0)|(room?4:0)|(p->opened && !p->slave->opened?16:0);
    }
    if (p->hung_up) return 1|8|16;
    return (t->ready?1:0)|(p->output.used+2<=sizeof(p->output.data)?4:0);
}
i64 tty_read(Object *o,u64 dst,size_t n) {
    Terminal *t=terminal(o->tty);
    if (!n) return 0;
    if (o->node->kind==PTMX) {
        Pty *p=pairs[o->tty-TTY_COUNT]; Pipe *out=&p->output;
        if (!out->used) return p->opened && !p->slave->opened?-E_IO:io_wait(o->flags);
        n=MIN(n,out->used);
        if (!vm_check(current->vm,dst,n,RW)) return -E_FAULT;
        for (size_t i=0;i<n;i++) ((u8 *)dst)[i]=out->data[(out->head+i)%sizeof(out->data)];
        out->head=(out->head+n)%sizeof(out->data); out->used-=n;
        return n;
    }
    if (o->node->kind==PTS && pairs[o->tty-TTY_COUNT]->hung_up) return 0;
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
    if (c=='\r' && (term->in&128)) return;
    if ((term->in&256) && c=='\r') c='\n';
    else if ((term->in&64) && c=='\n') c='\r';
    if ((term->local&1) && c && c==term->cc[0]) {
        t->editing=0;
        if (echo) {
            tty_putc(index,'^'); tty_putc(index,'C');
            /* The PTY's interactive shell prints its own newline on SIGINT. */
            if (index<TTY_COUNT) tty_putc(index,'\n');
        }
        notify(index,2);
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
i64 tty_write(Object *o,const char *s,size_t n) {
    if (o->tty<TTY_COUNT) {
        if (host_stdio) serial_output(o->stream==2?2:1,s,n);
        else for (size_t i=0;i<n;i++) tty_putc(o->tty,s[i]);
        return n;
    }
    if (!n) return 0;
    Pty *p=pairs[o->tty-TTY_COUNT];
    if (p->hung_up) return -E_IO;
    size_t i=0;
    if (o->node->kind==PTMX) {
        Terminal *t=&p->input;
        while (i<n && t->ready+t->editing<sizeof(t->queue)) input(o->tty,s[i++]);
    } else while (i<n && emit(p,s[i])) i++;
    if (!i) return io_wait(o->flags);
    return i;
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
    bool *modifier=!ext && (k==42 || k==54)?&shift:k==29?&ctrl:k==56?&alt:NULL;
    if (modifier) {
        *modifier=code<128;
        display_input(active,(SfInput){SF_KEY,k+(ext?128:0),0,code<128,shift|ctrl<<1|alt<<2});
        return;
    }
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
#ifndef __aarch64__
/* CONIN$ and CONOUT$ have separate modes, shared across all opens of this
 * terminal. Keep Linux termios settings outside the Win32 mask intact. */
int tty_console_mode(Object *o,bool input,bool set,u32 *mode) {
    Terminal *t=terminal(o->tty);
    if (o->tty>=TTY_COUNT && pairs[o->tty-TTY_COUNT]->hung_up) return -E_IO;
    if (!input) {
        /* Processed output and line wrapping are always on. The graphical
         * terminal also interprets virtual terminal sequences via libvterm. */
        if (!set) *mode=3|(t->vt_output?4:0);
        else if (*mode==3 || (*mode==7 && o->tty>=TTY_COUNT)) t->vt_output=!!(*mode&4);
        else return -E_OPNOTSUPP;
    } else if (!set) {
        *mode=(t->term.local&3)|((t->term.local&8)>>1);
    } else {
        if ((*mode&~7u) || (*mode&6)==4) return -E_INVAL;
        t->term.local=(t->term.local&~11u)|(*mode&3)|((*mode&4)<<1);
        if (!(*mode&2)) { t->ready+=t->editing; t->editing=0; }
    }
    t->video=true;
    return 0;
}
#endif
int tty_ioctl(int fd,unsigned request,u64 ptr) {
    Object *o=object(fd,FILE_OBJ);
    if (!o || !is_tty(o->node)) return -E_NOTTY;
    Terminal *t=terminal(o->tty);
    Pty *p=o->tty>=TTY_COUNT?pairs[o->tty-TTY_COUNT]:NULL;
    bool master=o->node->kind==PTMX;
    if (master) {
        int value;
        switch (request) {
        case 0x80045430: return copyout(ptr,&p->slave->ino,4)?0:-E_FAULT; /* TIOCGPTN */
        case 0x40045431: /* TIOCSPTLCK */
            if (!copyin(&value,ptr,4)) return -E_FAULT;
            p->locked=value!=0; return 0;
        case 0x80045439: value=p->locked; return copyout(ptr,&value,4)?0:-E_FAULT;
        case 0x5441: /* TIOCGPTPEER */
            if ((ptr&~(u64)(3|256|2048|0x80000)) || (ptr&3)==3) return -E_INVAL;
            if (lookup(p->slave->path,false)!=p->slave) return -E_IO;
            return open_file(p->slave->path,ptr,false);
        case 0x541b: return copyout(ptr,&p->output.used,4)?0:-E_FAULT;
        }
    }
    if (p && p->hung_up) return -E_IO;
#ifndef __aarch64__
    if (!p && (request==SF_DISPLAY_INFO || request==SF_DISPLAY_CAPTURE))
        return current->tty==o->tty?display_read(request,ptr):-E_ACCES;
    if (!p && request>=SF_DISPLAY_OPEN && request<=SF_DISPLAY_ITEMS) {
        if (current->tty!=o->tty) return -E_ACCES;
        /* Linux only checks the controlling terminal when opening /dev/tty.
         * The foreground process group governs job-control signals
         * (SIGTTIN/SIGTTOU) on reads and writes, not open or ioctl, so a
         * background `xstart &` may own the display of its own tty. The
         * owner check in display_ioctl still keeps one process per tty, and
         * TIOCSPGRP already lets any process in the session take the
         * foreground, so this is not an input-isolation boundary. */
        if (request==SF_DISPLAY_OPEN) return display_ioctl(o->tty,request,ptr);
        if (display_active(o->tty)) {
            if (!current->files) return -E_ACCES;
            bool owns_display=false;
            for (unsigned i=0;i<MAX_FD;i++) {
                Object *fd=current->files->slot[i];
                if (fd==o) { owns_display=true; break; }
            }
            if (!owns_display) return -E_ACCES;
        } else if (request!=SF_DISPLAY_CLOSE) return -E_ACCES;
        return display_ioctl(o->tty,request,ptr);
    }
#endif
    u16 size[]={30,80,640,480};
    size_t len=request>0xffff?sizeof(Termios):offsetof(Termios,ispeed);
    switch (request) {
    case 0x5401: case 0x802c542a: t->video=true; return copyout(ptr,&t->term,len)?0:-E_FAULT;
    case 0x402c542b: case 0x402c542c: case 0x402c542d:
    case 0x5402: case 0x5403: case 0x5404:
        if (!copyin(&t->term,ptr,len)) return -E_FAULT;
        if (request==0x5404 || request==0x402c542d) t->ready=t->editing=0;
        if (!(t->term.local&2)) { t->ready+=t->editing; t->editing=0; }
        return 0;
    case 0x540b: /* TCFLSH */
        if (ptr>2) return -E_INVAL;
        if (ptr!=1) t->ready=t->editing=0;
        if (p && ptr!=0) p->output.used=0;
        return 0;
    case 0x540e: /* TIOCSCTTY */
        if (p) {
            Pty *owned=session_pty(current->sid);
            if (master || current->sid!=current->pid || !current->detached_console ||
                (p->session && p->session!=current->sid) || (owned && owned!=p)) return -E_PERM;
            p->session=current->sid; t->foreground=current->pgid; return 0;
        }
        if (session_pty(current->sid)) return -E_PERM;
        current->tty=o->tty; current->detached_console=false;
        t->foreground=current->pgid; t->video=true; return 0;
    case 0x540f: case 0x40087468: /* TIOCGPGRP */
        if (p && !master && p->session!=current->sid) return -E_NOTTY;
        return copyout(ptr,&t->foreground,4)?0:-E_FAULT;
    case 0x5410: { /* TIOCSPGRP */
        int pgid;
        if (!copyin(&pgid,ptr,4)) return -E_FAULT;
        if (pgid<=0) return -E_INVAL;
        if (p) {
            if (p->session!=current->sid) return -E_NOTTY;
            unsigned i=0;
            for (;i<MAX_TASK;i++) {
                Task *job=task_at(i);
                if (job && job->sid==current->sid && job->pgid==pgid) break;
            }
            if (i==MAX_TASK) return -E_PERM;
        }
        t->foreground=pgid; return 0;
    }
    case 0x5413: return copyout(ptr,p?p->size:size,sizeof(size))?0:-E_FAULT;
    case 0x5414: /* TIOCSWINSZ */
        if (!p) return -E_NOTTY;
        if (!copyin(size,ptr,sizeof(size))) return -E_FAULT;
        if (memcmp(p->size,size,sizeof(size))) {
            memcpy(p->size,size,sizeof(size)); notify(o->tty,28);
        }
        return 0;
    case 0x5429:
        if (!p || !p->session || (!master && p->session!=current->sid)) return -E_NOTTY;
        return copyout(ptr,&p->session,4)?0:-E_FAULT;
    case 0x541b: return copyout(ptr,&t->ready,4)?0:-E_FAULT;
    case 0x5603: {
        if (p) return -E_NOTTY;
        u16 state[]={active+1,0,(1u<<(TTY_COUNT+1))-1};
        return copyout(ptr,state,sizeof(state))?0:-E_FAULT;
    }
    case 0x5606:
        if (p) return -E_NOTTY;
        if (!ptr || ptr>TTY_COUNT) return -E_INVAL;
        activate(ptr-1); return 0;
    default: return -E_NOTTY;
    }
}
