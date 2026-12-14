#define _USER32_
#include <windows.h>
#include "controls.h"

#define EXPORT __declspec(dllexport)
/* Use generation-tagged local handles. A queued notification for a destroyed
 * control must never be delivered to its replacement, even with the same ID. */
typedef struct { HWND parent; uint32_t token,id; } Child;
static Child children[SF_CONTROL_COUNT];
static HWND handle(uint32_t token) { return (HWND)(UINT_PTR)(0x100000000ull+token); }
static Child *find(HWND h) {
    uint32_t token=(UINT_PTR)h;
    Child *c=children+(token-1)%SF_CONTROL_COUNT;
    return h==handle(token) && c->parent && c->token==token?c:NULL;
}
BOOL is_control(HWND h) { return find(h)!=NULL; }
HWND control_handle(HWND parent,uint32_t token) {
    Child *c=find(handle(token));
    return c && c->parent==parent?handle(token):NULL;
}
static BOOL get(HWND h,SfControl *c) {
    Child *child=find(h);
    if (!child) return FALSE;
    c->token=child->token;
    return SfWindowControl(child->parent,SF_CONTROL_GET,c,NULL);
}
static BOOL set(HWND h,SfControl *c) {
    Child *child=find(h);
    return child && SfWindowControl(child->parent,SF_CONTROL_SET,c,NULL);
}
static BOOL text(SfControl *c,const void *value,BOOL wide) {
    WCHAR *s=(WCHAR *)c->text;
    if (!value) { s[0]=0; return TRUE; }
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
    if (!parent || !name || w<0 || h<0) return NULL;
    unsigned kind=0;
    if (IS_INTRESOURCE(name)) {
        if ((UINT_PTR)name>=0x80 && (UINT_PTR)name<=0x82) kind=(UINT_PTR)name-0x80+1;
    } else if (same(name,"BUTTON")) kind=SF_BUTTON;
    else if (same(name,"EDIT")) kind=SF_EDIT;
    else if (same(name,"STATIC")) kind=SF_STATIC;
    if (!kind) { SetLastError(ERROR_CANNOT_FIND_WND_CLASS); return NULL; }
    for (unsigned i=0;i<SF_CONTROL_COUNT;i++) {
        Child *child=children+i;
        if (child->parent) continue;
        uint32_t token=child->token?child->token+SF_CONTROL_COUNT:i+1;
        if (!token) token=i+1;
        SfControl c={.token=token,.id=id,.style=style,.kind=kind,.x=x,.y=y,.w=w,.h=h};
        if (!text(&c,title,wide)) return NULL;
        if (!SfWindowControl(parent,SF_CONTROL_SET,&c,NULL)) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
        *child=(Child){parent,token,id};
        return handle(token);
    }
    SetLastError(ERROR_NOT_ENOUGH_MEMORY);
    return NULL;
}
BOOL destroy_control(HWND h) {
    Child *child=find(h);
    if (!child) return FALSE;
    SfControl c={.token=child->token};
    SfWindowControl(child->parent,SF_CONTROL_REMOVE,&c,NULL);
    child->parent=NULL;
    return TRUE;
}
void forget_controls(HWND parent) {
    for (unsigned i=0;i<SF_CONTROL_COUNT;i++) if (children[i].parent==parent) children[i].parent=NULL;
}
EXPORT HWND WINAPI GetParent(HWND h) { Child *c=find(h); return c?c->parent:NULL; }
EXPORT int WINAPI GetDlgCtrlID(HWND h) { Child *c=find(h); return c?(int)c->id:0; }
EXPORT HWND WINAPI GetDlgItem(HWND parent,int id) {
    for (unsigned i=0;parent && i<SF_CONTROL_COUNT;i++)
        if (children[i].parent==parent && children[i].id==(uint32_t)id) return handle(children[i].token);
    return NULL;
}
BOOL show_control(HWND h,BOOL visible) {
    SfControl c;
    if (!get(h,&c)) return FALSE;
    BOOL old=!!(c.style&WS_VISIBLE);
    c.style=visible?c.style|WS_VISIBLE:c.style&~WS_VISIBLE;
    return set(h,&c) && old;
}
EXPORT BOOL WINAPI EnableWindow(HWND h,BOOL enabled) {
    SfControl c;
    if (!get(h,&c)) return FALSE;
    BOOL old=!!(c.style&WS_DISABLED);
    c.style=enabled?c.style&~WS_DISABLED:c.style|WS_DISABLED;
    return set(h,&c) && old;
}
EXPORT BOOL WINAPI MoveWindow(HWND h,int x,int y,int w,int height,BOOL repaint) {
    (void)repaint;
    SfControl c;
    if (w<0 || height<0 || !get(h,&c)) return FALSE;
    c.x=x; c.y=y; c.w=w; c.h=height;
    return set(h,&c);
}
LRESULT control_message(HWND h,UINT msg,WPARAM w,LPARAM l,BOOL wide) {
    SfControl c;
    if (!get(h,&c)) return 0;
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
        if (!text(&c,(void *)l,wide) || !set(h,&c)) return FALSE;
        if (c.kind==SF_EDIT) SendMessageW(GetParent(h),WM_COMMAND,MAKEWPARAM(c.id,EN_CHANGE),(LPARAM)h);
        return TRUE;
    case BM_GETCHECK: return c.checked;
    case BM_SETCHECK: c.checked=w; set(h,&c); break;
    case BM_CLICK:
        if (c.kind==SF_BUTTON && !(c.style&WS_DISABLED)) {
            switch (c.style&BS_TYPEMASK) {
            case BS_AUTOCHECKBOX: c.checked=!c.checked; set(h,&c); break;
            case BS_AUTO3STATE: c.checked=(c.checked+1)%3; set(h,&c); break;
            case BS_AUTORADIOBUTTON: c.checked=BST_CHECKED; set(h,&c); break;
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
