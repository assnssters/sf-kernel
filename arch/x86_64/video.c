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
void video_char(char c) {
    static unsigned x,y,escape;
    if (!pixels) return;
    /* Serial terminals handle CSI sequences themselves. Do not print them on VGA. */
    if (c==27) { escape=1; return; }
    if (escape==1) { escape=c=='['?2:0; return; }
    if (escape==2) {
        if (c>='@' && c<='~') escape=0;
        return;
    }
    if (c=='\r') x=0;
    else if (c=='\n') { x=0; y+=16; }
    else if (c=='\b') { if (x>=8) x-=8; }
    else if (c=='\t') x=(x+64)&~63u;
    else if ((u8)c>=32) {
        char glyph[2]={c,0};
        rect(x,y,8,16,0x16253b);
        text(x,y,glyph,1,0xf1f5f9); x+=8;
    }
    if (x+8>width) { x=0; y+=16; }
    if (y+16>height) {
        for (unsigned i=0;i<(height-16)*stride;i++) pixels[i]=pixels[i+16*stride];
        y-=16; rect(0,y,width,16,0x16253b);
    }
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
