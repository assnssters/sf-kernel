#define _USER32_
#include <windows.h>
#include <commctrl.h>
#include "controls.h"

#define EXPORT __declspec(dllexport)
#ifndef TBM_GETPOS
#define TBM_GETPOS (WM_USER+0)
#endif
/* Use generation-tagged local handles. A queued notification for a destroyed
 * control must never be delivered to its replacement, even with the same ID. */
typedef struct { HWND parent,window; uint32_t token,id; BOOL visible; } Child;
typedef struct { HWND handle,window; DLGPROC proc; LONG_PTR user,result; BOOL visible; int x,y; } Page;
static Child children[SF_CONTROL_COUNT];
static Page pages[16];
static uint32_t page_serial;
static HWND handle(uint32_t token) { return (HWND)(UINT_PTR)(0x100000000ull+token); }
static Page *find_page(HWND h) {
    if (!h) return NULL;
    for (unsigned i=0;i<sizeof(pages)/sizeof(pages[0]);i++) if (pages[i].handle==h) return pages+i;
    return NULL;
}
BOOL is_page(HWND h) { return find_page(h)!=NULL; }
HWND page_window(HWND h) { Page *p=find_page(h); return p?p->window:h; }
HWND create_page(HWND window,DLGPROC proc) {
    if (!window || !proc) return NULL;
    for (unsigned i=0;i<sizeof(pages)/sizeof(pages[0]);i++) if (!pages[i].handle) {
        uint32_t serial=++page_serial;
        if (!serial) serial=++page_serial;
        pages[i]=(Page){.handle=(HWND)(UINT_PTR)(0x300000000ull+serial),.window=window,.proc=proc};
        return pages[i].handle;
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY); return NULL;
}
LRESULT page_message(HWND h,UINT msg,WPARAM w,LPARAM l) {
    Page *p=find_page(h);
    return p?p->proc(h,msg,w,l):0;
}
LONG_PTR page_long(HWND h,int index,LONG_PTR value,BOOL write) {
    Page *p=find_page(h);
    if (!p) return 0;
    LONG_PTR *slot=index==DWLP_USER?&p->user:index==DWLP_MSGRESULT?&p->result:NULL;
    if (!slot) { SetLastError(ERROR_INVALID_INDEX); return 0; }
    LONG_PTR old=*slot;
    if (write) *slot=value;
    return old;
}
BOOL show_page(HWND h,BOOL visible) {
    Page *page=find_page(h);
    if (!page) return FALSE;
    page->visible=visible;
    BOOL ok=TRUE;
    for (unsigned i=0;i<SF_CONTROL_COUNT;i++) if (children[i].parent==h) {
        SfControl c;
        if (!get_control(handle(children[i].token),&c) || !set_control(handle(children[i].token),&c)) ok=FALSE;
    }
    return ok;
}
/* Controls of an embedded page live in the owner's coordinate space, so a
 * page move shifts every control by the difference. Keeping the applied
 * offset makes repeated moves with the same position a no-op. */
BOOL move_page(HWND h,int x,int y) {
    Page *page=find_page(h);
    if (!page) return FALSE;
    int dx=x-page->x,dy=y-page->y;
    page->x=x; page->y=y;
    if (!dx && !dy) return TRUE;
    BOOL ok=TRUE;
    for (unsigned i=0;i<SF_CONTROL_COUNT;i++) if (children[i].parent==h) {
        SfControl c;
        if (!get_control(handle(children[i].token),&c)) { ok=FALSE; continue; }
        c.x+=dx; c.y+=dy;
        if (!set_control(handle(children[i].token),&c)) ok=FALSE;
    }
    return ok;
}
static Child *find(HWND h) {
    uint32_t token=(UINT_PTR)h;
    Child *c=children+(token-1)%SF_CONTROL_COUNT;
    return h==handle(token) && c->parent && c->token==token?c:NULL;
}
BOOL is_control(HWND h) { return find(h)!=NULL; }
HWND control_handle(HWND parent,uint32_t token) {
    Child *c=find(handle(token));
    return c && page_window(c->parent)==parent?handle(token):NULL;
}
BOOL get_control(HWND h,SfControl *c) {
    Child *child=find(h);
    if (!child) return FALSE;
    c->token=child->token;
    if (!SfWindowControl(child->window,SF_CONTROL_GET,c,NULL)) return FALSE;
    if (child->visible) c->style|=WS_VISIBLE;
    return TRUE;
}
BOOL set_control(HWND h,SfControl *c) {
    Child *child=find(h);
    if (!child) return FALSE;
    SfControl native=*c;
    Page *page=find_page(child->parent);
    if (page && !page->visible) native.style&=~WS_VISIBLE;
    if (!SfWindowControl(child->window,SF_CONTROL_SET,&native,NULL)) return FALSE;
    child->visible=!!(c->style&WS_VISIBLE);
    return TRUE;
}
BOOL set_items(HWND h,SfControl *c,const SfItems *items) {
    Child *child=find(h);
    return child && SfWindowControl(child->window,SF_CONTROL_ITEMS,c,items);
}
static BOOL text(SfControl *c,const void *value,BOOL wide) {
    WCHAR *s=(WCHAR *)c->text;
    if (IS_INTRESOURCE(value)) { s[0]=0; return TRUE; }
    if (!wide) return MultiByteToWideChar(CP_ACP,0,value,-1,s,SF_CONTROL_TEXT)>0;
    if (lstrlenW(value)>=SF_CONTROL_TEXT) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    return lstrcpyW(s,value)!=NULL;
}
static BOOL same(const char *a,const char *b) {
    while (*b && (*a==*b || *a==*b+32)) { a++; b++; }
    return !*a && !*b;
}
HWND create_control(HWND parent,UINT_PTR id,const char *name,const void *title,BOOL wide,DWORD style,
                    int x,int y,int w,int h) {
    HWND window=page_window(parent);
    if (!window || !name || w<0 || h<0) return NULL;
    unsigned kind=0;
    if (IS_INTRESOURCE(name)) {
        if ((UINT_PTR)name>=0x80 && (UINT_PTR)name<=0x82) kind=(UINT_PTR)name-0x80+1;
    } else if (same(name,"BUTTON")) kind=SF_BUTTON;
    else if (same(name,"EDIT")) kind=SF_EDIT;
    else if (same(name,"STATIC")) kind=SF_STATIC;
    else if (same(name,"SYSLISTVIEW32")) kind=SF_LISTVIEW;
    else if (same(name,"MSCTLS_STATUSBAR32")) kind=SF_STATUS;
    else if (same(name,"#MENU")) kind=SF_MENU;
    else if (same(name,"SYSTABCONTROL32")) kind=SF_TAB;
    else if (same(name,"MSCTLS_TRACKBAR32")) kind=SF_TRACKBAR;
    if (!kind) { SetLastError(ERROR_CANNOT_FIND_WND_CLASS); return NULL; }
    for (unsigned i=0;i<SF_CONTROL_COUNT;i++) {
        Child *child=children+i;
        if (child->parent) continue;
        uint32_t token=child->token?child->token+SF_CONTROL_COUNT:i+1;
        if (!token) token=i+1;
        SfControl c={.token=token,.id=id,.style=style,.kind=kind,.x=x,.y=y,.w=w,.h=h};
        if (!text(&c,title,wide)) return NULL;
        if (kind==SF_TRACKBAR) c.maximum=100;
        *child=(Child){parent,window,token,id,FALSE};
        if (!set_control(handle(token),&c)) { child->parent=NULL; SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
        return handle(token);
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}
BOOL destroy_control(HWND h) {
    Child *child=find(h);
    if (!child) return FALSE;
    SfControl c={.token=child->token};
    SfWindowControl(child->window,SF_CONTROL_REMOVE,&c,NULL);
    free_list(c.token);
    child->parent=NULL;
    return TRUE;
}
void forget_controls(HWND parent) {
    for (unsigned i=0;i<SF_CONTROL_COUNT;i++) if (children[i].window==parent) {
        free_list(children[i].token); children[i].parent=children[i].window=NULL;
    }
}
void destroy_page(HWND h) {
    Page *p=find_page(h);
    if (!p) return;
    for (unsigned i=0;i<SF_CONTROL_COUNT;i++) if (children[i].parent==h) destroy_control(handle(children[i].token));
    *p=(Page){0};
}
EXPORT HWND WINAPI GetParent(HWND h) {
    Child *c=find(h);
    if (c) return c->parent;
    Page *page=find_page(h);
    return page?page->window:NULL;
}
EXPORT int WINAPI GetDlgCtrlID(HWND h) { Child *c=find(h); return c?(int)c->id:0; }
EXPORT HWND WINAPI GetDlgItem(HWND parent,int id) {
    for (unsigned i=0;parent && i<SF_CONTROL_COUNT;i++)
        if (children[i].parent==parent && children[i].id==(uint32_t)id) return handle(children[i].token);
    return NULL;
}
BOOL show_control(HWND h,BOOL visible) {
    SfControl c;
    if (!get_control(h,&c)) return FALSE;
    BOOL old=!!(c.style&WS_VISIBLE);
    c.style=visible?c.style|WS_VISIBLE:c.style&~WS_VISIBLE;
    return set_control(h,&c) && old;
}
EXPORT BOOL WINAPI CheckDlgButton(HWND parent,int id,UINT state) {
    HWND h=GetDlgItem(parent,id);
    SfControl c;
    if (state>BST_INDETERMINATE || !get_control(h,&c) || c.kind!=SF_BUTTON) return FALSE;
    c.checked=state;
    return set_control(h,&c);
}
EXPORT UINT WINAPI IsDlgButtonChecked(HWND parent,int id) {
    return SendMessageW(GetDlgItem(parent,id),BM_GETCHECK,0,0);
}
EXPORT BOOL WINAPI EnableWindow(HWND h,BOOL enabled) {
    SfControl c;
    if (!get_control(h,&c)) return FALSE;
    BOOL old=!!(c.style&WS_DISABLED);
    c.style=enabled?c.style&~WS_DISABLED:c.style|WS_DISABLED;
    return set_control(h,&c) && old;
}
EXPORT BOOL WINAPI MoveWindow(HWND h,int x,int y,int w,int height,BOOL repaint) {
    (void)repaint;
    if (is_page(h) && w>=0 && height>=0) return move_page(h,x,y);
    SfControl c;
    if (w<0 || height<0 || !get_control(h,&c)) return FALSE;
    if (c.kind==SF_STATUS) {
        RECT r;
        if (!GetClientRect(GetParent(h),&r)) return FALSE;
        height=c.h; y=r.bottom-height;
    }
    c.x=x; c.y=y; c.w=w; c.h=height;
    return set_control(h,&c);
}
typedef struct {
    unsigned count;
    struct { HWND h; int x,y,w,height; UINT flags; } move[SF_CONTROL_COUNT];
} Batch;
EXPORT HDWP WINAPI BeginDeferWindowPos(int count) {
    if (count<0 || count>SF_CONTROL_COUNT) return NULL;
    return (HDWP)LocalAlloc(LPTR,sizeof(Batch));
}
EXPORT HDWP WINAPI DeferWindowPos(HDWP batch,HWND h,HWND after,int x,int y,int w,int height,UINT flags) {
    (void)after;
    Batch *b=(void *)batch;
    if (GlobalSize(b)!=sizeof(*b)) return NULL;
    if (!is_control(h) || b->count>=SF_CONTROL_COUNT || !(flags&SWP_NOZORDER)) { LocalFree(b); return NULL; }
    b->move[b->count++]=(typeof(b->move[0])){h,x,y,w,height,flags};
    return batch;
}
EXPORT BOOL WINAPI EndDeferWindowPos(HDWP batch) {
    Batch *b=(void *)batch;
    if (GlobalSize(b)!=sizeof(*b)) return FALSE;
    BOOL ok=TRUE;
    for (unsigned i=0;i<b->count;i++) {
        typeof(b->move[0]) m=b->move[i];
        SfControl c;
        if (!get_control(m.h,&c)) { ok=FALSE; break; }
        if (m.flags&SWP_NOMOVE) { m.x=c.x; m.y=c.y; }
        if (m.flags&SWP_NOSIZE) { m.w=c.w; m.height=c.h; }
        if (!MoveWindow(m.h,m.x,m.y,m.w,m.height,TRUE)) ok=FALSE;
    }
    LocalFree(b); return ok;
}
LRESULT control_message(HWND h,UINT msg,WPARAM w,LPARAM l,BOOL wide) {
    SfControl c;
    if (!get_control(h,&c)) return 0;
    if ((c.kind==SF_LISTVIEW || c.kind==SF_TAB) && msg>=WM_USER) return list_message(h,&c,msg,w,l);
    if (c.kind==SF_TRACKBAR && msg>=WM_USER) {
        int value=c.checked;
        switch (msg) {
        case TBM_GETPOS: return value;
        case TBM_GETRANGEMIN: return c.minimum;
        case TBM_GETRANGEMAX: return c.maximum;
        case TBM_SETRANGE: c.minimum=(short)LOWORD(l); c.maximum=(short)HIWORD(l); break;
        case TBM_SETRANGEMIN: c.minimum=l; break;
        case TBM_SETRANGEMAX: c.maximum=l; break;
        case TBM_SETPOS: value=l; break;
        default: return 0;
        }
        c.checked=max(c.minimum,min(c.maximum,value));
        if (c.minimum<=c.maximum) set_control(h,&c);
        return 0;
    }
    if (c.kind==SF_EDIT && msg==EM_LIMITTEXT) {
        c.maximum=w?min(w,SF_CONTROL_TEXT-1):SF_CONTROL_TEXT-1;
        set_control(h,&c); return 0;
    }
    if (c.kind==SF_STATUS && msg==WM_USER+4) return w==1; /* SB_SETPARTS */
    const WCHAR *s=(WCHAR *)c.text;
    switch (msg) {
    case WM_GETTEXTLENGTH:
        return wide?lstrlenW(s):WideCharToMultiByte(CP_ACP,0,s,-1,NULL,0,NULL,NULL)-1;
    case WM_GETTEXT: {
        if (!l || !w) return 0;
        unsigned n=min((unsigned)lstrlenW(s),w-1);
        if (wide) {
            WCHAR *out=(WCHAR *)l;
            for (unsigned i=0;i<n;i++) out[i]=s[i];
            out[n]=0;
        } else {
            if (n) n=WideCharToMultiByte(CP_ACP,0,s,n,(char *)l,n,NULL,NULL);
            ((char *)l)[n]=0;
        }
        return n;
    }
    case WM_SETTEXT:
        if (!text(&c,(void *)l,wide) || !set_control(h,&c)) return FALSE;
        if (c.kind==SF_EDIT) SendMessageW(GetParent(h),WM_COMMAND,MAKEWPARAM(c.id,EN_CHANGE),(LPARAM)h);
        return TRUE;
    case BM_GETCHECK: return c.checked;
    case BM_SETCHECK: c.checked=w; set_control(h,&c); break;
    case BM_CLICK:
        if (c.kind==SF_BUTTON && !(c.style&WS_DISABLED)) {
            switch (c.style&BS_TYPEMASK) {
            case BS_AUTOCHECKBOX: c.checked=!c.checked; set_control(h,&c); break;
            case BS_AUTO3STATE: c.checked=(c.checked+1)%3; set_control(h,&c); break;
            case BS_AUTORADIOBUTTON: c.checked=BST_CHECKED; set_control(h,&c); break;
            }
            SendMessageW(GetParent(h),WM_COMMAND,MAKEWPARAM(c.id,BN_CLICKED),(LPARAM)h);
        }
        break;
    }
    return 0;
}
#define TEXT_APIS(suffix,T) \
EXPORT BOOL WINAPI SetWindowText##suffix(HWND h,const T *s) { return SendMessage##suffix(h,WM_SETTEXT,0,(LPARAM)s)!=0; } \
EXPORT int WINAPI GetWindowText##suffix(HWND h,T *s,int n) { return n>0?SendMessage##suffix(h,WM_GETTEXT,n,(LPARAM)s):0; } \
EXPORT int WINAPI GetWindowTextLength##suffix(HWND h) { return SendMessage##suffix(h,WM_GETTEXTLENGTH,0,0); } \
EXPORT BOOL WINAPI SetDlgItemText##suffix(HWND h,int id,const T *s) { return SetWindowText##suffix(GetDlgItem(h,id),s); } \
EXPORT UINT WINAPI GetDlgItemText##suffix(HWND h,int id,T *s,int n) { return GetWindowText##suffix(GetDlgItem(h,id),s,n); } \
EXPORT LRESULT WINAPI SendDlgItemMessage##suffix(HWND h,int id,UINT m,WPARAM w,LPARAM l) { return SendMessage##suffix(GetDlgItem(h,id),m,w,l); }
TEXT_APIS(A,char)
TEXT_APIS(W,WCHAR)
