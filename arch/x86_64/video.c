#include "io.h"

static volatile u32 *pixels;
static unsigned width, height, stride;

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
        for (unsigned x = 0; x < width; x++) pixels[y*stride+x] = 0x16253b;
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
static void cell(Console *s,unsigned x,unsigned y) {
    if (s!=shown) return;
    rect(x*8,y*16,8,16,0x16253b);
    text(x*8,y*16,&s->cells[y][x],1,0xf1f5f9);
}
void video_switch(unsigned index) {
    shown=screens+index;
    if (!pixels || width<COLS*8 || height<ROWS*16) return;
    rect(0,0,width,height,0x16253b);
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
        if (s==shown) video_switch(index);
    }
    if (s==shown) rect(s->x*8,s->y*16+14,8,2,0xffffff);
}
bool paint_window(Window *win, bool visible) {
    if (!pixels) return false;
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
    Window win = {.x=UINT32_MAX,.y=UINT32_MAX};
    return strcopy(win.title,sizeof(win.title),title) && strcopy(win.message,sizeof(win.message),message) &&
           paint_window(&win,true);
}
