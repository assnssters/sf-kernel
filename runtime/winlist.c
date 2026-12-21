#define _USER32_
#include <windows.h>
#include <commctrl.h>
#include <string.h>
#include "controls.h"
#include "winicons.h"

#define EXPORT __declspec(dllexport)

/* Select a 32-bit DIB from the PE group. The color plane is bottom-up and
 * the second half of biHeight accounts for the monochrome mask. */
static HICON resource_icon(HINSTANCE module,LPCWSTR name,int width,BOOL shared) {
    HRSRC r=FindResourceW(module,name,MAKEINTRESOURCEW(14));
    DWORD bytes=SizeofResource(module,r);
    const WORD *group=LockResource(LoadResource(module,r));
    if (!group || bytes<6 || group[1]!=1 || group[2]>(bytes-6)/14) return NULL;
    int best=INT_MAX;
    WORD id=0;
    for (unsigned i=0;i<group[2];i++) {
        const WORD *entry=group+3+i*7;
        int w=LOBYTE(entry[0]),h=HIBYTE(entry[0]);
        if (!w || w!=h || entry[3]!=32) continue;
        int diff=w>width?w-width:width-w;
        if (diff<best) { best=diff; id=entry[6]; }
    }
    if (!id) return NULL;
    r=FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(3));
    bytes=SizeofResource(module,r);
    const BITMAPINFOHEADER *dib=LockResource(LoadResource(module,r));
    if (!dib || bytes<sizeof(*dib) || dib->biSize!=sizeof(*dib) || dib->biCompression!=BI_RGB ||
        dib->biBitCount!=32 || dib->biWidth<1 || dib->biWidth>256 || dib->biHeight!=dib->biWidth*2 ||
        bytes-sizeof(*dib)<(unsigned)dib->biWidth*dib->biWidth*4) return NULL;
    Icon *icon=LocalAlloc(LPTR,sizeof(*icon));
    if (!icon) return NULL;
    icon->shared=shared;
    const DWORD *src=(const DWORD *)(dib+1);
    unsigned size=dib->biWidth;
    for (unsigned y=0;y<SF_ICON_SIZE;y++) for (unsigned x=0;x<SF_ICON_SIZE;x++)
        icon->pixels.argb[y*SF_ICON_SIZE+x]=src[(size-1-y*size/SF_ICON_SIZE)*size+x*size/SF_ICON_SIZE];
    return (HICON)icon;
}
EXPORT HANDLE WINAPI LoadImageW(HINSTANCE h,LPCWSTR name,UINT kind,int w,int height,UINT flags) {
    if (kind==IMAGE_CURSOR && !h && IS_INTRESOURCE(name)) return (HANDLE)name;
    if (kind!=IMAGE_ICON || w<0 || height<0 || (flags&LR_LOADFROMFILE)) {
        SetLastError(ERROR_NOT_SUPPORTED); return NULL;
    }
    if (!h) return IS_INTRESOURCE(name)?(HANDLE)name:NULL;
    return resource_icon(h,name,w?w:SF_ICON_SIZE,flags&LR_SHARED);
}
EXPORT HANDLE WINAPI LoadImageA(HINSTANCE module,LPCSTR name,UINT kind,int width,int height,UINT flags) {
    if (IS_INTRESOURCE(name)) return LoadImageW(module,(LPCWSTR)name,kind,width,height,flags);
    WCHAR wide[MAX_PATH];
    if (!name || !MultiByteToWideChar(CP_ACP,0,name,-1,wide,MAX_PATH)) return NULL;
    return LoadImageW(module,wide,kind,width,height,flags);
}
EXPORT HICON WINAPI LoadIconW(HINSTANCE h,LPCWSTR name) { return LoadImageW(h,name,IMAGE_ICON,0,0,LR_SHARED); }
EXPORT HCURSOR WINAPI LoadCursorW(HINSTANCE h,LPCWSTR name) { return LoadImageW(h,name,IMAGE_CURSOR,0,0,LR_SHARED); }
EXPORT HCURSOR WINAPI LoadCursorA(HINSTANCE h,LPCSTR name) {
    if (!h && IS_INTRESOURCE(name)) return (HCURSOR)(ULONG_PTR)name;
    if (IS_INTRESOURCE(name)) return LoadCursorW(h,(LPCWSTR)name);
    WCHAR wide[64];
    if (!name || !MultiByteToWideChar(CP_ACP,0,name,-1,wide,64)) return NULL;
    return LoadCursorW(h,wide);
}
EXPORT BOOL WINAPI DestroyIcon(HICON h) {
    Icon *icon=(void *)h;
    if (IS_INTRESOURCE(h)) return h!=NULL;
    if (GlobalSize(h)!=sizeof(*icon)) return FALSE;
    return icon->shared || !LocalFree(h);
}
EXPORT HICON WINAPI CopyIcon(HICON h) {
    if (IS_INTRESOURCE(h)) return h;
    Icon *source=(void *)h;
    if (GlobalSize(h)!=sizeof(*source)) return NULL;
    Icon *copy=LocalAlloc(LPTR,sizeof(*copy));
    if (!copy) return NULL;
    *copy=*source;
    copy->shared=FALSE;
    return (HICON)copy;
}
EXPORT HICON WINAPI CreateIconIndirect(PICONINFO info) {
    if (!info) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    Icon *icon=LocalAlloc(LPTR,sizeof(*icon));
    if (!icon) return NULL;
    icon->shared=FALSE;
    return (HICON)icon;
}
EXPORT HICON WINAPI CreateIcon(HINSTANCE instance,int width,int height,BYTE planes,BYTE bits_pixel,
                               const BYTE *and_bits,const BYTE *xor_bits) {
    (void)instance;
    if (width<1 || width>256 || height<1 || height>256 || planes!=1 || bits_pixel!=1 ||
        !and_bits || !xor_bits) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return NULL;
    }
    unsigned stride=((unsigned)width+15)&~15u;
    stride/=8;
    Icon *icon=LocalAlloc(LPTR,sizeof(*icon));
    if (!icon) return NULL;
    icon->shared=FALSE;
    for (unsigned y=0;y<SF_ICON_SIZE;y++) for (unsigned x=0;x<SF_ICON_SIZE;x++) {
        unsigned sx=x*(unsigned)width/SF_ICON_SIZE,sy=y*(unsigned)height/SF_ICON_SIZE;
        unsigned row=(unsigned)height-1-sy;
        BYTE bit=(BYTE)(0x80u>>(sx&7));
        BOOL mask=!!(and_bits[row*stride+sx/8]&bit);
        BOOL color=!!(xor_bits[row*stride+sx/8]&bit);
        icon->pixels.argb[y*SF_ICON_SIZE+x]=mask?(color?0xffffffff:0):(color?0xffffffff:0xff000000);
    }
    return (HICON)icon;
}

typedef struct {
    SfItems view;
    LPARAM params[SF_ROWS];
    ImageList *images[2];
    DWORD extended;
} List;
static List *lists[SF_CONTROL_COUNT];
void free_list(uint32_t token) {
    List **ptr=&lists[(token-1)%SF_CONTROL_COUNT];
    LocalFree(*ptr); *ptr=NULL;
}
static void label(uint16_t *dst,int size,LPCWSTR text) {
    if (!text || text==LPSTR_TEXTCALLBACKW) *dst=0;
    else lstrcpynW((WCHAR *)dst,text,size);
}
static void image(SfRow *row,ImageList *images,int index) {
    row->flags&=~SF_ICON;
    if (GlobalSize(images)!=sizeof(*images) || index<0 || index>=images->count || !images->image[index]) return;
    memcpy(row->argb,images->image[index]->argb,sizeof(row->argb));
    row->flags|=SF_ICON;
}
LRESULT list_message(HWND h,SfControl *c,UINT msg,WPARAM w,LPARAM l) {
    List **slot=lists+(c->token-1)%SF_CONTROL_COUNT;
    if (!*slot && !(*slot=LocalAlloc(LPTR,sizeof(List)))) return -1;
    List *list=*slot;
    SfItems *view=&list->view;
    LVITEMW *item=(LVITEMW *)l;
    LRESULT result=TRUE;
    switch (msg) {
    case TCM_GETITEMCOUNT: return c->kind==SF_TAB?view->count:0;
    case TCM_GETCURSEL: return c->kind==SF_TAB && c->checked<view->count?(LRESULT)c->checked:-1;
    case TCM_SETCURSEL: {
        if (c->kind!=SF_TAB || w>=view->count) return -1;
        LRESULT old=c->checked<view->count?(LRESULT)c->checked:-1;
        c->checked=w;
        if (!set_control(h,c)) return -1;
        return old;
    }
    /* Focus alone (TCM_SETCURFOCUS) does not change the selection, but a tab
     * that gains focus reports it as a selection change, and taskmgr shows a
     * page in response. Wine sends this notification synchronously. */
    case TCM_SETCURFOCUS: {
        if (c->kind!=SF_TAB || w>=view->count) return 0;
        if (c->checked!=w) { c->checked=w; if (!set_control(h,c)) return 0; }
        NMHDR notify={h,c->id,TCN_SELCHANGE};
        SendMessageW(GetParent(h),WM_NOTIFY,c->id,(LPARAM)&notify);
        return 0;
    }
    case TCM_INSERTITEMW: {
        const TCITEMW *tab=(const void *)l;
        if (c->kind!=SF_TAB || !tab || !(tab->mask&TCIF_TEXT) || !tab->pszText || view->count==SF_ROWS || w>view->count) return -1;
        unsigned i=w;
        memmove(view->rows+i+1,view->rows+i,(view->count-i)*sizeof(SfRow));
        memset(view->rows+i,0,sizeof(SfRow));
        label(view->rows[i].text[0],128,tab->pszText);
        view->columns=1;
        if (view->count && c->checked>=i) c->checked++;
        result=i; view->count++;
        break;
    }
    case TCM_SETITEMW: {
        const TCITEMW *tab=(const void *)l;
        if (c->kind!=SF_TAB || !tab || w>=view->count || !(tab->mask&TCIF_TEXT) || !tab->pszText) return FALSE;
        label(view->rows[w].text[0],128,tab->pszText);
        break;
    }
    case TCM_GETITEMW: {
        TCITEMW *tab=(void *)l;
        if (c->kind!=SF_TAB || !tab || w>=view->count) return FALSE;
        if ((tab->mask&TCIF_TEXT) && tab->pszText && tab->cchTextMax>0)
            lstrcpynW(tab->pszText,(WCHAR *)view->rows[w].text[0],tab->cchTextMax);
        tab->lParam=0;
        return TRUE;
    }
    case TCM_DELETEITEM: {
        if (c->kind!=SF_TAB || w>=view->count) return FALSE;
        memmove(view->rows+w,view->rows+w+1,(view->count-w-1)*sizeof(SfRow));
        view->count--;
        if (!view->count) c->checked=0;
        else if (c->checked>w && c->checked<view->count+1) c->checked--;
        else if (c->checked>=view->count) c->checked=view->count-1;
        break;
    }
    case TCM_DELETEALLITEMS:
        if (c->kind!=SF_TAB) return FALSE;
        view->count=0; c->checked=0;
        break;
    case LVM_SETEXTENDEDLISTVIEWSTYLE: {
        DWORD old=list->extended,mask=w?w:0xffffffff;
        list->extended=(old&~mask)|(l&mask); return old;
    }
    case LVM_GETEXTENDEDLISTVIEWSTYLE: return list->extended;
    case LVM_SETIMAGELIST: {
        if (w>1) return 0;
        ImageList *old=list->images[w]; list->images[w]=(ImageList *)l;
        return (LRESULT)old;
    }
    case LVM_GETIMAGELIST: return w>1?0:(LRESULT)list->images[w];
    case LVM_INSERTCOLUMNW: {
        const LVCOLUMNW *col=(void *)l;
        if (!col || w!=view->columns || w>=SF_COLS) return -1;
        if (col->mask&LVCF_TEXT) label(view->titles[w],64,col->pszText);
        view->widths[w]=(col->mask&LVCF_WIDTH) && col->cx>0?col->cx:140;
        result=view->columns++;
        break;
    }
    case LVM_INSERTITEMW: {
        if (!item || item->iItem<0 || view->count==SF_ROWS || item->iSubItem) return -1;
        unsigned i=min((unsigned)item->iItem,view->count);
        if ((item->mask&LVIF_TEXT) && item->pszText && item->pszText!=LPSTR_TEXTCALLBACKW &&
            (c->style&(LVS_SORTASCENDING|LVS_SORTDESCENDING))) {
            int before=c->style&LVS_SORTDESCENDING?CSTR_GREATER_THAN:CSTR_LESS_THAN;
            for (i=0;i<view->count;i++)
                if (CompareStringOrdinal(item->pszText,-1,(WCHAR *)view->rows[i].text[0],-1,TRUE)==before) break;
        }
        memmove(view->rows+i+1,view->rows+i,(view->count-i)*sizeof(SfRow));
        memmove(list->params+i+1,list->params+i,(view->count-i)*sizeof(LPARAM));
        SfRow *row=&view->rows[i];
        memset(row,0,sizeof(*row));
        list->params[i]=item->mask&LVIF_PARAM?item->lParam:0;
        if (item->mask&LVIF_TEXT) label(row->text[0],128,item->pszText);
        if (item->mask&LVIF_IMAGE) image(row,list->images[0]?list->images[0]:list->images[1],item->iImage);
        if (c->checked>i) c->checked++;
        view->count++; result=i;
        break;
    }
    case LVM_SETITEMTEXTW:
        if (w>=view->count || !item || (unsigned)item->iSubItem>=SF_COLS) return FALSE;
        label(view->rows[w].text[item->iSubItem],128,item->pszText);
        break;
    case LVM_GETITEMCOUNT: return view->count;
    case LVM_SETITEMSTATE:
        if (!item || (w>=view->count && (int)w!=-1)) return FALSE;
        if (item->stateMask&LVIS_SELECTED) {
            if (item->state&LVIS_SELECTED) {
                if (w>=view->count) return FALSE;
                c->checked=w+1;
            } else if ((int)w==-1 || c->checked==w+1) c->checked=0;
        }
        return set_control(h,c);
    case LVM_GETSELECTEDCOUNT: return !!c->checked;
    case LVM_GETNEXTITEM: {
        int index=(int)w+1;
        if (l&(LVNI_SELECTED|LVNI_FOCUSED)) index=(int)c->checked-1;
        return index>(int)w && (unsigned)index<view->count?index:-1;
    }
    case LVM_GETITEMW: case LVM_GETITEMTEXTW: {
        if (!item) return 0;
        unsigned index=msg==LVM_GETITEMW?(unsigned)item->iItem:(unsigned)w;
        if (index>=view->count) return 0;
        UINT mask=msg==LVM_GETITEMW?item->mask:LVIF_TEXT;
        if (mask&LVIF_PARAM) item->lParam=list->params[index];
        if (mask&LVIF_STATE) item->state=c->checked==index+1?item->stateMask&(LVIS_FOCUSED|LVIS_SELECTED):0;
        if (mask&LVIF_TEXT) {
            if (!item->pszText || item->cchTextMax<=0 || (unsigned)item->iSubItem>=SF_COLS) return FALSE;
            lstrcpynW(item->pszText,(WCHAR *)view->rows[index].text[item->iSubItem],item->cchTextMax);
            if (msg==LVM_GETITEMTEXTW) return lstrlenW(item->pszText);
        }
        return TRUE;
    }
    case LVM_DELETEALLITEMS: c->checked=0; view->count=0; break;
    default: return 0;
    }
    if (set_items(h,c,view)) return result;
    return msg==LVM_INSERTITEMW || msg==LVM_INSERTCOLUMNW || msg==TCM_INSERTITEMW?-1:FALSE;
}
void list_event(HWND h,UINT key) {
    SfControl c;
    if (!get_control(h,&c) || c.kind!=SF_LISTVIEW) return;
    List *list=lists[(c.token-1)%SF_CONTROL_COUNT];
    unsigned selected=key&~SF_LIST_ACTIVATE;
    if (!list || selected>list->view.count || c.checked!=selected) return;
    NMLISTVIEW event={.hdr={h,c.id,key&SF_LIST_ACTIVATE?NM_DBLCLK:LVN_ITEMCHANGED},
        .iItem=(int)selected-1,.uChanged=LVIF_STATE,.uNewState=selected?LVIS_SELECTED|LVIS_FOCUSED:0,
        .lParam=selected?list->params[selected-1]:0};
    SendMessageW(GetParent(h),WM_NOTIFY,c.id,(LPARAM)&event);
}
