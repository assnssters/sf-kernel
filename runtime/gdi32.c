#define _GDI32_
#include <windows.h>
#define EXPORT __declspec(dllexport)
typedef struct { LONG w,h; BOOL bottom_up; DWORD pixels[]; } Bitmap;
typedef struct { Bitmap *image; int mode; } Context;
EXPORT HDC WINAPI CreateCompatibleDC(HDC src) {
    (void)src;
    Context *dc=LocalAlloc(LPTR,sizeof(*dc)); if (dc) dc->mode=COLORONCOLOR;
    return (HDC)dc;
}
EXPORT HBITMAP WINAPI CreateDIBSection(HDC dc,const BITMAPINFO *info,UINT use,void **out,HANDLE file,DWORD off) {
    (void)dc;
    if (!info || !out || use || file || off) return NULL;
    const BITMAPINFOHEADER *h=&info->bmiHeader;
    if (h->biBitCount!=32 || h->biCompression || h->biPlanes!=1 || h->biWidth<1 || h->biWidth>4096 ||
        !h->biHeight || h->biHeight>4096 || h->biHeight< -4096) return NULL;
    LONG height=h->biHeight<0?-h->biHeight:h->biHeight;
    Bitmap *b=LocalAlloc(LPTR,sizeof(*b)+4*height*h->biWidth);
    if (!b) return NULL;
    b->w=h->biWidth; b->h=height; b->bottom_up=h->biHeight>0; *out=b->pixels; return (HBITMAP)b;
}
EXPORT BOOL WINAPI DeleteObject(HGDIOBJ h) { return h && !LocalFree(h); }
EXPORT BOOL WINAPI DeleteDC(HDC h) { return DeleteObject(h); }
EXPORT HGDIOBJ WINAPI SelectObject(HDC h,HGDIOBJ item) {
    if ((ULONG_PTR)h<=128) return NULL;
    Context *dc=(void *)h; Bitmap *prev=dc->image; dc->image=item; return prev;
}
EXPORT int WINAPI SetStretchBltMode(HDC h,int mode) {
    if ((ULONG_PTR)h<=128) return 0;
    Context *dc=(void *)h; int prev=dc->mode; dc->mode=mode; return prev;
}
EXPORT BOOL WINAPI GdiFlush(void) { return TRUE; }
static DWORD *pixel(Bitmap *b,int x,int y) { return b->pixels+(b->bottom_up?b->h-y-1:y)*b->w+x; }
EXPORT BOOL WINAPI StretchBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,int sw,int sh,DWORD op) {
    if ((ULONG_PTR)dst<=128 || (ULONG_PTR)src<=128 || op!=SRCCOPY || w<=0 || h<=0 || sw<=0 || sh<=0) return FALSE;
    Bitmap *d=((Context *)dst)->image,*s=((Context *)src)->image;
    if (!s || !d || x<0 || y<0 || sx<0 || sy<0 || x>d->w-w || y>d->h-h || sx>s->w-sw || sy>s->h-sh) return FALSE;
    for (int j=0;j<h;j++) for (int i=0;i<w;i++) *pixel(d,x+i,y+j)=*pixel(s,sx+i*sw/w,sy+j*sh/h);
    return TRUE;
}
EXPORT BOOL WINAPI BitBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,DWORD op) {
    return StretchBlt(dst,x,y,w,h,src,sx,sy,w,h,op);
}
