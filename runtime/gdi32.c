#define _GDI32_
#include <windows.h>
#include "display.h"
#define EXPORT __declspec(dllexport)
__declspec(dllimport) LONG SfWindowPixels(HDC,ULONG_PTR,ULONG_PTR,const void *,ULONG_PTR);

EXPORT int WINAPI SetDIBitsToDevice(HDC dc,int x,int y,DWORD w,DWORD h,int sx,int sy,
                                    UINT start,UINT lines,const void *data,const BITMAPINFO *info,UINT use) {
    if (!data || !info || info->bmiHeader.biSize<sizeof(BITMAPINFOHEADER) || !w || !h || w>SF_MAX_WIDTH || h>SF_MAX_HEIGHT) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    const BITMAPINFOHEADER *b=&info->bmiHeader;
    if (use!=DIB_RGB_COLORS || b->biPlanes!=1 || b->biBitCount!=32 || b->biCompression!=BI_RGB ||
        x || y || sx || sy || start || lines!=h || b->biWidth!=(LONG)w ||
        (b->biHeight!=(LONG)h && b->biHeight!=-(LONG)h)) {
        SetLastError(ERROR_NOT_SUPPORTED); return 0;
    }
    LONG rc=SfWindowPixels(dc,w,h,data,b->biHeight>0);
    if (rc) { SetLastError(RtlNtStatusToDosError(rc)); return 0; }
    return lines;
}

typedef struct {
    DWORD kind;
    LONG w,h;
    BOOL bottom_up,stock;
    HDC owner;
    DWORD pixels[];
} Bitmap;
typedef struct {
    DWORD kind;
    int mode;
    Bitmap *image,*initial;
    DWORD *scratch;
    SIZE_T capacity;
} Context;

static Context *context(HDC h) {
    Context *dc=(void *)h;
    if (GlobalSize(h)<sizeof(*dc) || dc->kind!=OBJ_MEMDC) { SetLastError(ERROR_INVALID_HANDLE); return NULL; }
    return dc;
}
static Bitmap *bitmap(HGDIOBJ h) {
    Bitmap *b=h;
    if (GlobalSize(h)<sizeof(*b) || b->kind!=OBJ_BITMAP) { SetLastError(ERROR_INVALID_HANDLE); return NULL; }
    return b;
}
EXPORT HGDIOBJ WINAPI GetStockObject(int index) {
    static struct { DWORD type,color; } brushes[]={
        {OBJ_BRUSH,0xffffff},{OBJ_BRUSH,0xc0c0c0},{OBJ_BRUSH,0x808080},
        {OBJ_BRUSH,0x404040},{OBJ_BRUSH,0},{OBJ_BRUSH,CLR_INVALID}
    };
    if (index>=WHITE_BRUSH && index<=NULL_BRUSH) return brushes+index;
    SetLastError(ERROR_NOT_SUPPORTED); return NULL;
}
static Bitmap *new_bitmap(LONG w,LONG h) {
    if (w<1 || w>4096 || !h || h>4096 || h< -4096) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    LONG height=h<0?-h:h;
    Bitmap *b=LocalAlloc(LPTR,sizeof(*b)+4*height*w);
    if (b) { b->kind=OBJ_BITMAP; b->w=w; b->h=height; b->bottom_up=h>0; }
    return b;
}
EXPORT HDC WINAPI CreateCompatibleDC(HDC src) {
    (void)src;
    Context *dc=LocalAlloc(LPTR,sizeof(*dc));
    if (!dc) return NULL;
    dc->initial=new_bitmap(1,1);
    if (!dc->initial) { LocalFree(dc); return NULL; }
    dc->initial->stock=TRUE;
    dc->initial->owner=(HDC)dc;
    dc->image=dc->initial;
    dc->kind=OBJ_MEMDC; dc->mode=COLORONCOLOR;
    return (HDC)dc;
}
EXPORT HBITMAP WINAPI CreateDIBSection(HDC dc,const BITMAPINFO *info,UINT use,void **out,HANDLE file,DWORD off) {
    (void)dc;
    if (out) *out=NULL;
    if (!info || !out || info->bmiHeader.biSize<sizeof(BITMAPINFOHEADER)) {
        SetLastError(ERROR_INVALID_PARAMETER); return NULL;
    }
    const BITMAPINFOHEADER *h=&info->bmiHeader;
    if (use || file || off || h->biBitCount!=32 || h->biCompression!=BI_RGB || h->biPlanes!=1) {
        SetLastError(ERROR_NOT_SUPPORTED); return NULL;
    }
    Bitmap *b=new_bitmap(h->biWidth,h->biHeight);
    if (!b) return NULL;
    *out=b->pixels; return (HBITMAP)b;
}
EXPORT BOOL WINAPI DeleteObject(HGDIOBJ h) {
    Bitmap *b=bitmap(h);
    if (!b) return FALSE;
    if (b->owner) { SetLastError(ERROR_BUSY); return FALSE; }
    return !LocalFree(b);
}
EXPORT BOOL WINAPI DeleteDC(HDC h) {
    Context *dc=context(h);
    if (!dc) return FALSE;
    dc->image->owner=NULL;
    LocalFree(dc->initial); LocalFree(dc->scratch);
    return !LocalFree(dc);
}
EXPORT HGDIOBJ WINAPI SelectObject(HDC h,HGDIOBJ item) {
    Context *dc=context(h);
    Bitmap *b=bitmap(item);
    if (!dc || !b) return NULL;
    if (b->owner && b->owner!=h) { SetLastError(ERROR_BUSY); return NULL; }
    Bitmap *prev=dc->image;
    if (!prev->stock) prev->owner=NULL;
    b->owner=h; dc->image=b;
    return prev;
}
EXPORT HGDIOBJ WINAPI GetCurrentObject(HDC h,UINT type) {
    Context *dc=context(h);
    return dc && type==OBJ_BITMAP?dc->image:NULL;
}
EXPORT int WINAPI GetDeviceCaps(HDC h,int index) {
    if (h!=SCREEN_DC && !context(h)) return 0;
    SfDisplayInfo info;
    switch (index) {
    case HORZRES: case DESKTOPHORZRES: return display_call(SF_DISPLAY_INFO,&info)?info.width:0;
    case VERTRES: case DESKTOPVERTRES: return display_call(SF_DISPLAY_INFO,&info)?info.height:0;
    case BITSPIXEL: return 32;
    case PLANES: return 1;
    case TECHNOLOGY: return DT_RASDISPLAY;
    case LOGPIXELSX: case LOGPIXELSY: return 96;
    case RASTERCAPS: return RC_BITBLT|RC_STRETCHBLT;
    default: SetLastError(ERROR_NOT_SUPPORTED); return 0;
    }
}
EXPORT int WINAPI SetStretchBltMode(HDC h,int mode) {
    Context *dc=context(h);
    if (!dc) return 0;
    if (mode!=COLORONCOLOR) { SetLastError(ERROR_NOT_SUPPORTED); return 0; }
    int prev=dc->mode; dc->mode=mode; return prev;
}
EXPORT BOOL WINAPI GdiFlush(void) { return TRUE; }
static DWORD *pixel(Bitmap *b,int x,int y) { return b->pixels+(b->bottom_up?b->h-y-1:y)*b->w+x; }
static BOOL capture(DWORD *out,int x,int y,int w,int h) {
    SfCapture r={x,y,w,h,(ULONG_PTR)out};
    return display_call(SF_DISPLAY_CAPTURE,&r);
}
/* Reuse one packed frame for scaled screen reads and overlapping memory blits. */
static BOOL reserve(Context *dc,SIZE_T count) {
    if (dc->capacity>=count) return TRUE;
    DWORD *data=LocalAlloc(0,count*sizeof(DWORD));
    if (!data) return FALSE;
    LocalFree(dc->scratch); dc->scratch=data; dc->capacity=count;
    return TRUE;
}
EXPORT BOOL WINAPI StretchBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,int sw,int sh,DWORD op) {
    if ((op&~CAPTUREBLT)!=SRCCOPY) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    Context *dc=context(dst);
    if (!dc) return FALSE;
    Bitmap *d=dc->image,*s=NULL;
    if (w<=0 || h<=0 || sw<=0 || sh<=0 || sw>4096 || sh>4096 || x<0 || y<0 || sx<0 || sy<0 ||
        x>d->w-w || y>d->h-h) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (src==SCREEN_DC) {
        if (w==sw && h==sh && w==d->w && !d->bottom_up) return capture(pixel(d,0,y),sx,sy,w,h);
        if (!reserve(dc,(SIZE_T)sw*sh) || !capture(dc->scratch,sx,sy,sw,sh)) return FALSE;
    } else {
        Context *from=context(src);
        if (!from) return FALSE;
        s=from->image;
        if (sx>s->w-sw || sy>s->h-sh) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
        if (s==d) {
            if (!reserve(dc,(SIZE_T)sw*sh)) return FALSE;
            for (int j=0;j<sh;j++) for (int i=0;i<sw;i++) dc->scratch[j*sw+i]=*pixel(s,sx+i,sy+j);
            s=NULL;
        }
    }
    for (int j=0;j<h;j++) {
        int row=j*sh/h;
        DWORD *in=s?pixel(s,sx,sy+row):dc->scratch+row*sw,*out=pixel(d,x,y+j);
        for (int i=0;i<w;i++) out[i]=in[i*sw/w];
    }
    return TRUE;
}
EXPORT BOOL WINAPI BitBlt(HDC dst,int x,int y,int w,int h,HDC src,int sx,int sy,DWORD op) {
    return StretchBlt(dst,x,y,w,h,src,sx,sy,w,h,op);
}
