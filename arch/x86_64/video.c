#include "io.h"

static volatile u32 *pixels;
static unsigned width, height, stride;
static struct {
    int pid;
    bool widgets;
    unsigned tty,head,used;
    SfDisplayInfo mode;
    SfInput queue[128];
    Window *windows[SF_WIN_COUNT];
} display;
static unsigned serial;
static bool capture_allowed(void);
bool video_geometry(unsigned *w,unsigned *h,unsigned *pitch) {
    *w=width; *h=height; *pitch=stride;
    return pixels!=NULL;
}
int framebuffer_ioctl(unsigned op,u64 dst) {
    if (!pixels) return -E_NODEV;
    if (op==0x4600) { /* FBIOGET_VSCREENINFO */
        u32 v[40]={width,height,stride,height,0,0,32,0,16,8,0,8,8,0,0,8,0};
        v[23]=v[24]=UINT32_MAX;
        return copyout(dst,v,sizeof(v))?0:-E_FAULT;
    }
    if (op==0x4602) { /* FBIOGET_FSCREENINFO, Linux LP64 */
        struct {
            char id[16]; u64 start; u32 len,type,aux,visual; u16 xpan,ypan,ywrap,pad;
            u32 pitch,pad2; u64 mmio; u32 mmio_len,accel; u16 caps,reserved[2],tail;
        } f={.id="SF VBE",.len=stride*height*4,.visual=2,.pitch=stride*4};
        return copyout(dst,&f,sizeof(f))?0:-E_FAULT;
    }
    return -E_NOTTY;
}
i64 framebuffer_read(u64 dst,size_t len,u64 *pos) {
    if (!pixels) return -E_NODEV;
    if (!capture_allowed()) return -E_ACCES;
    size_t bytes=(size_t)stride*height*4;
    if (*pos>=bytes) return 0;
    len=MIN(len,bytes-*pos);
    if (!copyout(dst,(const u8 *)pixels+*pos,len)) return -E_FAULT;
    *pos+=len;
    return len;
}
bool display_active(unsigned tty) { return display.pid && display.tty==tty; }
bool display_widgets(unsigned tty) { return display_active(tty) && display.widgets; }
bool display_input(unsigned tty,SfInput event) {
    if (!display_active(tty)) return false;
    if (display.used<COUNT(display.queue)) {
        display.queue[(display.head+display.used)%COUNT(display.queue)]=event;
        display.used++;
    }
    return true;
}
static void dispi(u16 reg,u16 value) { outw(0x1ce,reg); outw(0x1cf,value); }
static u16 dispi_read(u16 reg) { outw(0x1ce,reg); return inw(0x1cf); }
static bool mode(unsigned w,unsigned h) {
    dispi(4,0); dispi(1,w); dispi(2,h); dispi(3,32); dispi(4,0x41);
    if (dispi_read(1)!=w || dispi_read(2)!=h || dispi_read(3)!=32 || !(dispi_read(4)&1)) return false;
    width=stride=w; height=h;
    return true;
}

void video_init(void) {
    u8 *info = phys(0x6000);
    u32 base = *(u32 *)(info + 40);
    width = *(u16 *)(info + 18);
    height = *(u16 *)(info + 20);
    stride = *(u16 *)(info + 16) / 4;
    if (!base || info[25] != 32 || width < 480 || height < 320 || stride < width) {
        logstr("[video] no supported VBE mode\n");
        return;
    }
    pixels = phys(base);
    logstr("[video] VBE "); number(width); putc('x'); number(height); logstr("x32\n");
    for (unsigned y = 0; y < height; y++)
        for (unsigned x = 0; x < width; x++) pixels[y*stride+x] = 0;
}
static void rect(unsigned x, unsigned y, unsigned w, unsigned h, u32 color) {
    for (unsigned j = 0; j < h; ++j)
        for (unsigned i = 0; i < w; ++i) pixels[(y+j)*stride+x+i] = color;
}
static void text(unsigned x, unsigned y, const char *message, unsigned max_chars, u32 color) {
    const u8 *font = phys(0x6100);
    for (unsigned k = 0; k < max_chars && message[k]; ++k) {
        const u8 *glyph = font + (u8)message[k]*16;
        for (int row = 0; row < 16; ++row)
            for (int col = 0; col < 8; ++col)
                if (glyph[row] & (128 >> col)) pixels[(y+row)*stride+x+8*k+col] = color;
    }
}
enum { COLS=80, ROWS=30 };
typedef struct {
    char cells[ROWS][COLS];
    unsigned x,y,escape,param[2],arg;
} Console;
static Console screens[TTY_COUNT],*shown=screens;
static bool capture_allowed(void) { return shown==screens+current->tty && permitted(SCREEN_CAPTURE); }
int display_read(unsigned op,u64 arg) {
    if (!pixels) return -E_NODEV;
    if (op==SF_DISPLAY_INFO) {
        SfDisplayInfo info={width,height};
        if (shown!=screens+current->tty) {
            info=display_active(current->tty)?display.mode:(SfDisplayInfo){COLS*8,ROWS*16};
        }
        return copyout(arg,&info,sizeof(info))?0:-E_FAULT;
    }
    if (op!=SF_DISPLAY_CAPTURE) return -E_INVAL;
    /* A saved screen DC must never start reading a different VT after a switch. */
    if (!capture_allowed()) return -E_ACCES;
    SfCapture r;
    if (!copyin(&r,arg,sizeof(r))) return -E_FAULT;
    if (!r.w || !r.h || r.w>width || r.h>height || r.x>width-r.w || r.y>height-r.h || (r.pixels&3))
        return -E_INVAL;
    if (!vm_check(current->vm,r.pixels,(size_t)r.w*r.h*4,RW)) return -E_FAULT;
    u32 *out=(u32 *)r.pixels;
    for (unsigned y=0;y<r.h;y++) {
        const volatile u32 *row=pixels+(r.y+y)*stride+r.x;
        for (unsigned x=0;x<r.w;x++) *out++=row[x]&0xffffff;
    }
    return 0;
}
static void cell(Console *s,unsigned x,unsigned y) {
    if (s!=shown || display_active(s-screens)) return;
    rect(x*8,y*16,8,16,0);
    text(x*8,y*16,&s->cells[y][x],1,0xf1f5f9);
}
void video_switch(unsigned index) {
    shown=screens+index;
    if (!pixels || width<COLS*8 || height<ROWS*16) return;
    if (display_active(index)) {
        if (width!=display.mode.width || height!=display.mode.height) mode(display.mode.width,display.mode.height);
        display_input(index,(SfInput){.type=SF_REPAINT}); return;
    }
    /* Keep a running graphical display's mode: resizing here would make its
       next flip fail and tear the session down when another tty is shown.
       The text console still draws at the current resolution. */
    if (!display.pid && (width!=640 || height!=480)) mode(640,480);
    rect(0,0,width,height,0);
    for (unsigned y=0;y<ROWS;y++) for (unsigned x=0;x<COLS;x++)
        if (shown->cells[y][x]) cell(shown,x,y);
    rect(shown->x*8,shown->y*16+14,8,2,0xffffff);
}
static void csi(Console *s,char c) {
    unsigned n=s->param[0]?s->param[0]:1;
    switch (c) {
    case 'A': s->y-=MIN(n,s->y); break;
    case 'B': s->y=MIN(ROWS-1,s->y+n); break;
    case 'C': s->x=MIN(COLS-1,s->x+n); break;
    case 'D': s->x-=MIN(n,s->x); break;
    case 'H': case 'f': s->y=MIN(ROWS,n)-1; s->x=s->param[1]?MIN(COLS,s->param[1])-1:0; break;
    case 'G': s->x=MIN(COLS,n)-1; break;
    case 'J': case 'K': {
        unsigned pos=s->y*COLS+s->x;
        unsigned start=s->param[0]? (c=='J'?0:s->y*COLS):pos;
        unsigned end=s->param[0]==1?pos+1:c=='J'?ROWS*COLS:(s->y+1)*COLS;
        for (unsigned i=start;i<end;i++) {
            s->cells[i/COLS][i%COLS]=0;
            cell(s,i%COLS,i/COLS);
        }
        break;
    }
    case 'P': case '@': {
        n=MIN(n,COLS-s->x);
        char *line=s->cells[s->y];
        for (unsigned i=s->x;i<COLS;i++) {
            unsigned x=c=='P'?i:COLS-1-(i-s->x);
            line[x]=c=='P'?(x+n<COLS?line[x+n]:0):(x>=s->x+n?line[x-n]:0);
            cell(s,x,s->y);
        }
        break;
    }
    }
}
void video_char(unsigned index,char c) {
    if (!pixels || width<COLS*8 || height<ROWS*16) return;
    Console *s=screens+index;
    if (c==27) { s->escape=1; return; }
    if (s->escape==1) {
        s->arg=s->param[0]=s->param[1]=0;
        s->escape=c=='['?2:0; return;
    }
    if (s->escape && c>='0' && c<='9') {
        unsigned *p=s->param+s->arg; *p=MIN(9999u,*p*10+c-'0'); return;
    }
    if (s->escape && (c==';' || c=='?')) { if (c==';') s->arg=1; return; }
    cell(s,s->x,s->y);
    if (s->escape) { csi(s,c); s->escape=0; }
    else if (c=='\r') s->x=0;
    else if (c=='\n') { s->x=0; s->y++; }
    else if (c=='\b') { if (s->x) s->x--; }
    else if (c=='\t') s->x=(s->x+8)&~7u;
    else if ((u8)c>=32) {
        s->cells[s->y][s->x]=c;
        cell(s,s->x,s->y); s->x++;
    }
    if (s->x>=COLS) { s->x=0; s->y++; }
    if (s->y>=ROWS) {
        for (unsigned i=1;i<ROWS;i++) memcpy(s->cells[i-1],s->cells[i],COLS);
        memset(s->cells[--s->y],0,COLS);
        if (s==shown && !display_active(index)) video_switch(index);
    }
    if (s==shown && !display_active(index)) rect(s->x*8,s->y*16+14,8,2,0xffffff);
}
void display_detach(int pid) {
    if (display.pid!=pid) return;
    unsigned tty=display.tty;
    for (unsigned i=0;i<SF_WIN_COUNT;i++) {
        Window *w=display.windows[i];
        if (w) { w->visible=false; w->serial=0; }
    }
    memset(&display,0,sizeof(display));
    if (shown==screens+tty) video_switch(tty);
}
int display_ioctl(unsigned tty,unsigned op,u64 arg) {
    if (op==SF_DISPLAY_OPEN) {
        if (display.pid || shown!=screens+tty) return -E_BUSY;
        u16 id=dispi_read(0);
        if (!pixels || id<0xb0c0 || id>0xb0c6) return -E_OPNOTSUPP;
        if (!mode(SF_WIDTH,SF_HEIGHT)) { mode(640,480); return -E_OPNOTSUPP; }
        display.pid=current->pid; display.tty=tty;
        display.mode=(SfDisplayInfo){SF_WIDTH,SF_HEIGHT};
        mouse_enable(); return 0;
    }
    if (!display_active(tty) || display.pid!=current->pid) return -E_ACCES;
    switch (op) {
    case SF_DISPLAY_MODE: {
        SfDisplayInfo m;
        if (shown!=screens+tty) return -E_BUSY;
        if (!copyin(&m,arg,sizeof(m))) return -E_FAULT;
        if (m.width<800 || m.width>SF_MAX_WIDTH || m.width%8 || m.height<600 || m.height>SF_MAX_HEIGHT)
            return -E_INVAL;
        if (width==m.width && height==m.height) return 0;
        unsigned blocks=dispi_read(10); /* VBE_DISPI_INDEX_VIDEO_MEMORY_64K */
        if (!blocks || m.width*m.height*4>blocks*65536u) return -E_OPNOTSUPP;
        if (!mode(m.width,m.height)) { mode(display.mode.width,display.mode.height); return -E_OPNOTSUPP; }
        display.mode=m;
        return 0;
    }
    case SF_DISPLAY_FLIP:
        if (shown!=screens+tty) return 0;
        if (width!=display.mode.width || height!=display.mode.height) return -E_IO;
        if (!vm_check(current->vm,arg,width*height*4,0)) return -E_FAULT;
        for (unsigned i=0;i<width*height;i++) pixels[i]=((u32 *)arg)[i];
        return 0;
    case SF_DISPLAY_INPUT:
        if (!display.used) return 0;
        if (!copyout(arg,&display.queue[display.head],sizeof(SfInput))) return -E_FAULT;
        display.head=(display.head+1)%COUNT(display.queue); display.used--; return 1;
    case SF_DISPLAY_LIST: {
        unsigned n=0;
        for (unsigned i=0;i<SF_WIN_COUNT;i++) {
            Window *w=display.windows[i]; if (!w) continue;
            SfWindow out={.id=w->serial,.x=w->x,.y=w->y,.w=w->w,.h=w->h,.revision=w->revision,
                          .controls=w->controls,.owner=w->owner};
            strcopy(out.title,sizeof(out.title),w->title); strcopy(out.text,sizeof(out.text),w->message);
            if (!copyout(arg+n*sizeof(out),&out,sizeof(out))) return -E_FAULT;
            n++;
        }
        return n;
    }
    case SF_DISPLAY_WIDGETS:
        display.widgets=true;
        return 0;
    case SF_DISPLAY_CHILDREN: {
        SfChildren s;
        if (!copyin(&s,arg,sizeof(s))) return -E_FAULT;
        for (unsigned i=0;i<SF_WIN_COUNT;i++) {
            Window *w=display.windows[i];
            if (!w || w->serial!=s.window) continue;
            if (!w->children || s.revision!=w->controls) return -E_AGAIN;
            return copyout(s.controls,w->children,SF_CONTROL_COUNT*sizeof(SfControl))?0:-E_FAULT;
        }
        return -E_NOENT;
    }
    case SF_DISPLAY_ITEMS: {
        SfItemRequest s;
        if (!copyin(&s,arg,sizeof(s))) return -E_FAULT;
        if (!s.token) return -E_INVAL;
        unsigned index=(s.token-1)%SF_CONTROL_COUNT;
        for (unsigned i=0;i<SF_WIN_COUNT;i++) {
            Window *w=display.windows[i];
            if (!w || w->serial!=s.window) continue;
            if (!w->children || s.revision!=w->controls || w->children[index].token!=s.token) return -E_AGAIN;
            SfItems *items=w->items[index];
            if (!items) return 0;
            size_t bytes=offsetof(SfItems,rows)+items->count*sizeof(SfRow);
            return copyout(s.items,items,bytes)?0:-E_FAULT;
        }
        return -E_NOENT;
    }
    case SF_DISPLAY_NOTIFY: {
        SfNotification s;
        if (!copyin(&s,arg,sizeof(s))) return -E_FAULT;
        if (!s.control.token || s.control.text[SF_CONTROL_TEXT-1]) return -E_INVAL;
        for (unsigned i=0;i<SF_WIN_COUNT;i++) {
            Window *w=display.windows[i];
            if (!w || w->serial!=s.window) continue;
            if (!w->children || s.revision!=w->controls) return -E_AGAIN;
            SfControl *c=&w->children[(s.control.token-1)%SF_CONTROL_COUNT];
            if (c->token!=s.control.token || c->kind!=s.control.kind) return -E_INVAL;
            SfMessage msg={w->serial,0x111,c->id&65535,c->token};
            bool merge=false;
            if (c->kind==SF_EDIT && w->queued) {
                SfMessage *last=&w->messages[(w->first+w->queued-1)%COUNT(w->messages)];
                merge=last->msg==msg.msg && last->param==msg.param;
            }
            if (!merge && w->queued==COUNT(w->messages)) return -E_AGAIN;
            if (c->kind==SF_FILE) {
                msg.key=s.control.checked?1:2;
                memcpy(c->text,s.control.text,sizeof(c->text));
            } else if (c->kind==SF_EDIT) {
                msg.key|=0x300<<16; /* EN_CHANGE */
                memcpy(c->text,s.control.text,sizeof(c->text));
            } else if (c->kind==SF_LISTVIEW || c->kind==SF_TAB) {
                SfItems *items=w->items[(c->token-1)%SF_CONTROL_COUNT];
                unsigned selection=s.control.checked&~SF_LIST_ACTIVATE;
                if (!items || (c->kind==SF_TAB?selection>=items->count:selection>items->count)) return -E_INVAL;
                c->checked=selection; msg.msg=SF_WM_LIST; msg.key=s.control.checked;
            } else if (c->kind==SF_TRACKBAR) {
                int pos=s.control.checked;
                if (pos<c->minimum || pos>c->maximum) return -E_INVAL;
                c->checked=pos;
                msg.msg=(c->style&2)?0x115:0x114; /* WM_VSCROLL / WM_HSCROLL */
                msg.key=5|(c->checked<<16); /* TB_THUMBTRACK */
            } else if (c->kind==SF_BUTTON) c->checked=s.control.checked;
            else return -E_INVAL;
            if (!merge) w->messages[(w->first+w->queued++)%COUNT(w->messages)]=msg;
            return 0;
        }
        return -E_NOENT;
    }
    case SF_DISPLAY_SURFACE: {
        SfSurface s;
        if (!copyin(&s,arg,sizeof(s))) return -E_FAULT;
        for (unsigned i=0;i<SF_WIN_COUNT;i++) {
            Window *w=display.windows[i];
            if (!w || w->serial!=s.id) continue;
            if (!w->pixels || s.revision!=w->revision) return -E_AGAIN;
            if (s.w!=w->w || s.h!=w->h-SF_TITLE_HEIGHT) return -E_INVAL;
            return copyout(s.pixels,w->pixels,(size_t)s.w*s.h*4)?0:-E_FAULT;
        }
        return -E_NOENT;
    }
    case SF_DISPLAY_SEND: {
        SfMessage event;
        if (!copyin(&event,arg,sizeof(event))) return -E_FAULT;
        for (unsigned i=0;i<SF_WIN_COUNT;i++) {
            Window *w=display.windows[i]; if (!w || event.id!=w->serial) continue;
            if (event.msg==5) { /* WM_SIZE carries the requested client dimensions. */
                unsigned width=event.param&65535,height=event.param>>16;
                if (width<160 || width>SF_MAX_WIDTH || height<120-SF_TITLE_HEIGHT ||
                    height>SF_MAX_HEIGHT-SF_TITLE_HEIGHT) return -E_INVAL;
            }
            if (event.msg==0x200 && w->queued) {
                SfMessage *last=&w->messages[(w->first+w->queued-1)%COUNT(w->messages)];
                if (last->msg==event.msg) { *last=event; return 0; }
            }
            if (w->queued==COUNT(w->messages)) return -E_AGAIN;
            w->messages[(w->first+w->queued++)%COUNT(w->messages)]=event;
            return 0;
        }
        return -E_NOENT;
    }
    case SF_DISPLAY_CLOSE: display_detach(current->pid); return 0;
    default: return -E_INVAL;
    }
}
bool paint_window(Window *win, bool visible) {
    if (!pixels) return false;
    if (display_active(win->tty)) {
        Window **slot=NULL;
        for (unsigned i=0;i<SF_WIN_COUNT;i++) {
            if (display.windows[i]==win) { slot=&display.windows[i]; break; }
            if (!display.windows[i] && !slot) slot=&display.windows[i];
        }
        if (!slot) return false;
        if (visible && !win->serial) win->serial=++serial;
        *slot=visible?win:NULL; win->visible=visible;
        display_input(win->tty,(SfInput){.type=SF_WINDOWS}); return true;
    }
    if (shown!=screens+win->tty) { win->visible=visible; return true; }
    unsigned w = win->w, h = win->h;
    if (w < 160 || w > width-6) w = 400;
    if (h < 120 || h > height-6) h = 160;
    unsigned x = win->x > width-w-6 ? MIN((width-w)/2,width-w-6) : win->x;
    unsigned y = win->y > height-h-6 ? MIN((height-h)/2,height-h-6) : win->y;
    win->visible = visible;
    if (!visible) { rect(x,y,w+6,h+6,0x16253b); return true; }
    unsigned chars = (w - 32)/8;
    rect(x+6,y+6,w,h,0x0b1422);
    rect(x,y,w,h,0xf1f5f9);
    rect(x,y,w,36,0x246452);
    text(x+16,y+10,win->title,chars,0xffffff);
    text(x+16,y+h/2-9,win->message,chars,0x182e40);
    rect(x+16,y+h-34,w-32,1,0xcedbe7);
    text(x+16,y+h-26,"SF kernel   /   Win32",chars,0x465b70);
    return pixels[y*stride+x] == 0x246452;
}
int show_window(const char *title, const char *message) {
    if (display_active(current->tty)) return -1;
    Window win = {.x=UINT32_MAX,.y=UINT32_MAX,.tty=current->tty};
    return strcopy(win.title,sizeof(win.title),title) && strcopy(win.message,sizeof(win.message),message) &&
           paint_window(&win,true);
}
