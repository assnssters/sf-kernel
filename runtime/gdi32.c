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
    HFONT font;
    HPEN pen;
    HBRUSH brush;
} Context;
typedef struct { DWORD kind; LOGFONTW logfont; BOOL stock; } SfFont;
typedef struct { DWORD kind,color; } SfObject;
static SfFont gui_font={OBJ_FONT,{.lfHeight=-16,.lfWeight=FW_NORMAL,.lfCharSet=DEFAULT_CHARSET},TRUE};
static BOOL is_font(HGDIOBJ object) {
    return object==(HGDIOBJ)&gui_font ||
        (GlobalSize(object)>=sizeof(SfFont) && ((SfFont *)object)->kind==OBJ_FONT);
}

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
    if (index==DEFAULT_GUI_FONT || index==SYSTEM_FONT) return &gui_font;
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
EXPORT HBITMAP WINAPI CreateCompatibleBitmap(HDC dc,int w,int h) {
    (void)dc;
    return (HBITMAP)new_bitmap(w,h);
}
EXPORT BOOL WINAPI DeleteObject(HGDIOBJ h) {
    if (is_font(h)) {
        SfFont *font=(SfFont *)h;
        if (font->stock) return TRUE;
        return !LocalFree(font);
    }
    SfObject *object=h;
    if (GlobalSize(h)>=sizeof(*object) &&
        (object->kind==OBJ_PEN || object->kind==OBJ_BRUSH)) return !LocalFree(object);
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
    if (!dc) return NULL;
    if (is_font(item)) {
        HFONT prev=dc->font;
        dc->font=(HFONT)item;
        return prev?prev:GetStockObject(DEFAULT_GUI_FONT);
    }
    SfObject *object=item;
    if (GlobalSize(item)>=sizeof(*object) && object->kind==OBJ_PEN) {
        HPEN prev=dc->pen;
        dc->pen=(HPEN)item;
        return prev?prev:(HPEN)GetStockObject(BLACK_PEN);
    }
    if (GlobalSize(item)>=sizeof(*object) && object->kind==OBJ_BRUSH) {
        HBRUSH prev=dc->brush;
        dc->brush=(HBRUSH)item;
        return prev?prev:(HBRUSH)GetStockObject(WHITE_BRUSH);
    }
    Bitmap *b=bitmap(item);
    if (!b) return NULL;
    if (b->owner && b->owner!=h) { SetLastError(ERROR_BUSY); return NULL; }
    Bitmap *prev=dc->image;
    if (!prev->stock) prev->owner=NULL;
    b->owner=h; dc->image=b;
    return prev;
}
EXPORT HFONT WINAPI CreateFontIndirectW(const LOGFONTW *logfont) {
    if (!logfont) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    SfFont *font=LocalAlloc(LPTR,sizeof(*font));
    if (!font) return NULL;
    font->kind=OBJ_FONT;
    font->logfont=*logfont;
    return (HFONT)font;
}
EXPORT HFONT WINAPI CreateFontW(int h,int w,int esc,int orient,int weight,DWORD italic,DWORD underline,
    DWORD strike,DWORD charset,DWORD out,DWORD clip,DWORD quality,DWORD pitch,LPCWSTR face) {
    LOGFONTW lf={.lfHeight=h,.lfWidth=w,.lfEscapement=esc,.lfOrientation=orient,.lfWeight=weight,
        .lfItalic=italic,.lfUnderline=underline,.lfStrikeOut=strike,.lfCharSet=charset,
        .lfOutPrecision=out,.lfClipPrecision=clip,.lfQuality=quality,.lfPitchAndFamily=pitch};
    if (face) lstrcpynW(lf.lfFaceName,face,LF_FACESIZE);
    return CreateFontIndirectW(&lf);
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
static int text_width(HDC dc,int count) {
    int height=16;
    if (dc && dc!=SCREEN_DC) {
        Context *ctx=context(dc);
        if (!ctx) return 0;
        SfFont *font=(SfFont *)ctx->font;
        if (font && is_font((HGDIOBJ)font) && font->logfont.lfHeight)
            height=font->logfont.lfHeight<0?-font->logfont.lfHeight:font->logfont.lfHeight;
    }
    return count*(height*5+4)/8;
}
EXPORT BOOL WINAPI GetTextExtentPointA(HDC dc,LPCSTR text,int count,LPSIZE size) {
    if (!text || count<0 || !size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    size->cx=text_width(dc,count); size->cy=16; return TRUE;
}
EXPORT BOOL WINAPI GetTextExtentPointW(HDC dc,LPCWSTR text,int count,LPSIZE size) {
    if (!text || count<0 || !size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    size->cx=text_width(dc,count); size->cy=16; return TRUE;
}
EXPORT BOOL WINAPI GetTextMetricsW(HDC dc,LPTEXTMETRICW metrics) {
    if (!metrics || (dc && dc!=SCREEN_DC && !context(dc))) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    *metrics=(TEXTMETRICW){.tmHeight=16,.tmAscent=12,.tmDescent=4,.tmAveCharWidth=10,
        .tmMaxCharWidth=16,.tmWeight=FW_NORMAL,.tmFirstChar=32,.tmLastChar=255,
        .tmDefaultChar='?',.tmBreakChar=' ',.tmPitchAndFamily=TMPF_TRUETYPE,.tmCharSet=DEFAULT_CHARSET};
    return TRUE;
}
EXPORT int WINAPI SetBkMode(HDC dc,int mode) {
    if (!dc || (mode!=TRANSPARENT && mode!=OPAQUE)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return OPAQUE;
}
EXPORT COLORREF WINAPI SetTextColor(HDC dc,COLORREF color) {
    (void)color;
    if (!dc) { SetLastError(ERROR_INVALID_HANDLE); return CLR_INVALID; }
    return RGB(0,0,0);
}
EXPORT HPEN WINAPI CreatePen(int style,int width,COLORREF color) {
    (void)style; (void)width;
    SfObject *pen=LocalAlloc(LPTR,sizeof(*pen));
    if (pen) { pen->kind=OBJ_PEN; pen->color=color; }
    return (HPEN)pen;
}
EXPORT HBRUSH WINAPI CreateSolidBrush(COLORREF color) {
    SfObject *brush=LocalAlloc(LPTR,sizeof(*brush));
    if (brush) { brush->kind=OBJ_BRUSH; brush->color=color; }
    return (HBRUSH)brush;
}
EXPORT int WINAPI ExcludeClipRect(HDC dc,int left,int top,int right,int bottom) {
    (void)dc; (void)left; (void)top; (void)right; (void)bottom;
    return SIMPLEREGION;
}
EXPORT BOOL WINAPI ExtTextOutW(HDC dc,int x,int y,UINT opts,const RECT *rect,LPCWSTR text,UINT count,const INT *dx) {
    (void)dc; (void)x; (void)y; (void)opts; (void)rect; (void)text; (void)count; (void)dx;
    return TRUE;
}
EXPORT BOOL WINAPI LineTo(HDC dc,int x,int y) {
    (void)dc; (void)x; (void)y;
    return TRUE;
}
EXPORT BOOL WINAPI MoveToEx(HDC dc,int x,int y,LPPOINT pt) {
    (void)dc; (void)x; (void)y; (void)pt;
    return TRUE;
}
EXPORT int WINAPI SaveDC(HDC dc) {
    (void)dc;
    return 1;
}
EXPORT BOOL WINAPI RestoreDC(HDC dc,int saved) {
    (void)dc; (void)saved;
    return TRUE;
}
EXPORT COLORREF WINAPI SetBkColor(HDC dc,COLORREF color) {
    (void)dc; (void)color;
    return RGB(0,0,0);
}
EXPORT COLORREF WINAPI SetPixel(HDC dc,int x,int y,COLORREF color) {
    (void)dc; (void)x; (void)y; (void)color;
    return CLR_INVALID;
}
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
/* The compositor owns window contents, so shape and clip calls only validate
 * their arguments and track the state that can be reported back. */
static BOOL valid_dc(HDC dc) {
    if (dc && dc!=SCREEN_DC && !context(dc)) return FALSE;
    return TRUE;
}
EXPORT BOOL WINAPI Rectangle(HDC dc,int left,int top,int right,int bottom) {
    if (!valid_dc(dc) || !dc) { SetLastError(ERROR_INVALID_HANDLE); return FALSE; }
    if (right<left || bottom<top) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return TRUE;
}
EXPORT BOOL WINAPI RoundRect(HDC dc,int left,int top,int right,int bottom,int width,int height) {
    (void)width; (void)height;
    return Rectangle(dc,left,top,right,bottom);
}
EXPORT BOOL WINAPI Ellipse(HDC dc,int left,int top,int right,int bottom) {
    return Rectangle(dc,left,top,right,bottom);
}
EXPORT BOOL WINAPI Polygon(HDC dc,const POINT *points,int count) {
    if (!valid_dc(dc) || !dc || count<0 || (count && !points)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    return TRUE;
}
EXPORT BOOL WINAPI FillRgn(HDC dc,HRGN rgn,HBRUSH brush) {
    if (!valid_dc(dc) || !rgn || !brush) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return TRUE;
}
EXPORT BOOL WINAPI TextOutW(HDC dc,int x,int y,LPCWSTR text,int count) {
    (void)x; (void)y;
    if (!valid_dc(dc) || (!text && count)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (count<0) count = text ? lstrlenW(text) : 0;
    return ExtTextOutW(dc,x,y,0,NULL,text,count,NULL);
}
EXPORT UINT WINAPI SetTextAlign(HDC dc,UINT align) {
    if (!valid_dc(dc)) { SetLastError(ERROR_INVALID_HANDLE); return GDI_ERROR; }
    (void)align;
    return TA_LEFT|TA_TOP;
}
EXPORT int WINAPI SetMapMode(HDC dc,int mode) {
    if (!valid_dc(dc)) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    if (mode!=MM_TEXT) { SetLastError(ERROR_NOT_SUPPORTED); return 0; }
    return MM_TEXT;
}
EXPORT COLORREF WINAPI SetDCBrushColor(HDC dc,COLORREF color) {
    if (!valid_dc(dc)) { SetLastError(ERROR_INVALID_HANDLE); return CLR_INVALID; }
    (void)color;
    return RGB(0xff,0xff,0xff);
}
EXPORT COLORREF WINAPI SetDCPenColor(HDC dc,COLORREF color) {
    if (!valid_dc(dc)) { SetLastError(ERROR_INVALID_HANDLE); return CLR_INVALID; }
    (void)color;
    return RGB(0,0,0);
}
EXPORT BOOL WINAPI GetTextExtentPoint32W(HDC dc,LPCWSTR text,int count,LPSIZE size) {
    return GetTextExtentPointW(dc,text,count,size);
}
EXPORT BOOL WINAPI GetTextExtentExPointW(HDC dc,LPCWSTR text,int count,int max,
        LPINT fit,LPINT each,LPSIZE size) {
    if (!text || count<0 || !size || max<0) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    int fits=0,width=0;
    for (int i=0;i<count;i++) {
        SIZE one;
        if (!GetTextExtentPointW(dc,text+i,1,&one)) return FALSE;
        if (width+one.cx>max) break;
        width+=one.cx;
        if (each) each[i]=width;
        fits++;
    }
    if (fit) *fit=fits;
    size->cx=text_width(dc,fits); size->cy=16;
    return TRUE;
}
EXPORT int WINAPI GetObjectW(HGDIOBJ object,int size,void *out) {
    if (!object || !out || size<0) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    if (is_font(object)) {
        SfFont *font=(SfFont *)object;
        if (size<(int)sizeof(LOGFONTW)) return 0;
        *(LOGFONTW *)out=font->logfont;
        return sizeof(LOGFONTW);
    }
    SfObject *item=object;
    if (GlobalSize(object)>=sizeof(*item) && item->kind==OBJ_PEN) {
        if (size<(int)sizeof(LOGPEN)) return 0;
        *(LOGPEN *)out=(LOGPEN){.lopnColor=item->color,.lopnWidth={1,0}};
        return sizeof(LOGPEN);
    }
    if (GlobalSize(object)>=sizeof(*item) && item->kind==OBJ_BRUSH) {
        if (size<(int)sizeof(LOGBRUSH)) return 0;
        *(LOGBRUSH *)out=(LOGBRUSH){.lbStyle=BS_SOLID,.lbColor=item->color};
        return sizeof(LOGBRUSH);
    }
    Bitmap *b=bitmap(object);
    if (!b) return 0;
    if (size<(int)sizeof(BITMAP)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    *(BITMAP *)out=(BITMAP){.bmWidth=b->w,.bmHeight=b->h,.bmWidthBytes=b->w*4,
        .bmPlanes=1,.bmBitsPixel=32,.bmBits=b->pixels};
    return sizeof(BITMAP);
}
typedef struct { DWORD kind; HDC hdc; int left,top,right,bottom; } Region;
static Region *region(HRGN h) {
    Region *r=(Region *)h;
    if (GlobalSize(h)<sizeof(*r) || r->kind!=OBJ_REGION) { SetLastError(ERROR_INVALID_HANDLE); return NULL; }
    return r;
}
EXPORT HRGN WINAPI CreateRectRgn(int left,int top,int right,int bottom) {
    Region *r=LocalAlloc(LPTR,sizeof(*r));
    if (r) *r=(Region){OBJ_REGION,NULL,left,top,right,bottom};
    return (HRGN)r;
}
EXPORT HRGN WINAPI CreateRectRgnIndirect(const RECT *rect) {
    if (!rect) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return CreateRectRgn(rect->left,rect->top,rect->right,rect->bottom);
}
EXPORT BOOL WINAPI SetRectRgn(HRGN h,int left,int top,int right,int bottom) {
    Region *r=region(h);
    if (!r) return FALSE;
    r->left=left; r->top=top; r->right=right; r->bottom=bottom;
    return TRUE;
}
EXPORT int WINAPI CombineRgn(HRGN dst,HRGN a,HRGN b,int mode) {
    Region *out=region(dst),*ra=region(a),*rb=b?region(b):NULL;
    if (!out || !ra || (b && !rb) || mode<1 || mode>5) { SetLastError(ERROR_INVALID_PARAMETER); return ERROR; }
    int left,top,right,bottom;
    switch (mode) {
    case RGN_AND:
        left=max(ra->left,rb->left); top=max(ra->top,rb->top);
        right=min(ra->right,rb->right); bottom=min(ra->bottom,rb->bottom);
        break;
    case RGN_DIFF:
        left=ra->left; top=ra->top; right=ra->right; bottom=ra->bottom;
        break;
    case RGN_COPY:
        left=ra->left; top=ra->top; right=ra->right; bottom=ra->bottom;
        break;
    default:
        left=min(ra->left,rb->left); top=min(ra->top,rb->top);
        right=max(ra->right,rb->right); bottom=max(ra->bottom,rb->bottom);
        break;
    }
    if (right<=left || bottom<=top) {
        right=left; bottom=top;
    }
    *out=(Region){OBJ_REGION,NULL,left,top,right,bottom};
    return right<=left || bottom<=top?NULLREGION:SIMPLEREGION;
}
EXPORT int WINAPI SelectClipRgn(HDC dc,HRGN rgn) {
    Context *c=context(dc);
    if (!c) return ERROR;
    if (rgn && !region(rgn)) return ERROR;
    return SIMPLEREGION;
}
EXPORT int WINAPI ExtSelectClipRgn(HDC dc,HRGN rgn,int mode) {
    if (mode==RGN_COPY) return SelectClipRgn(dc,rgn);
    if (mode!=RGN_AND && mode!=RGN_OR && mode!=RGN_DIFF && mode!=RGN_XOR) {
        SetLastError(ERROR_INVALID_PARAMETER); return ERROR;
    }
    return SelectClipRgn(dc,NULL);
}
EXPORT int WINAPI GetClipRgn(HDC dc,HRGN rgn) {
    if (!context(dc)) return -1;
    if (rgn) SetRectRgn(rgn,0,0,0,0);
    return 0;
}
EXPORT HDC WINAPI CreateDCW(LPCWSTR driver,LPCWSTR device,LPCWSTR output,const DEVMODEW *mode) {
    (void)output; (void)mode;
    if ((driver && *driver) || (device && *device)) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    return CreateCompatibleDC(NULL);
}
/* Printing is not backed by a device; documents start and finish without
 * producing output so applications can run their print code paths. */
static int print_job;
EXPORT int WINAPI StartDocW(HDC dc,const DOCINFOW *info) {
    if (!context(dc) || !info || info->cbSize!=sizeof(*info)) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return ++print_job;
}
EXPORT int WINAPI EndDoc(HDC dc) {
    if (!context(dc) || !print_job) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    print_job=0;
    return 1;
}
EXPORT int WINAPI StartPage(HDC dc) { return context(dc)?1:0; }
EXPORT int WINAPI EndPage(HDC dc) { return context(dc)?1:0; }
EXPORT int WINAPI EnumFontFamiliesExW(HDC dc,LOGFONTW *logfont,FONTENUMPROCW callback,LPARAM param,DWORD flags) {
    (void)flags;
    if (!context(dc) || !logfont || !callback) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    TEXTMETRICW metrics={.tmHeight=16,.tmAscent=12,.tmDescent=4,.tmAveCharWidth=10,.tmMaxCharWidth=16};
    return callback(&gui_font.logfont,&metrics,TRUETYPE_FONTTYPE,param);
}
