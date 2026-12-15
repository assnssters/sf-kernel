#define _USER32_
#include <windows.h>
#include <commctrl.h>
#include "display.h"
#include "controls.h"
#include "nt_files.h"

#define EXPORT __declspec(dllexport)
__declspec(dllimport) int NtUserMessageBox(const char *, const char *);
__declspec(dllimport) HWND NtUserCreateWindowEx(const char *, const int *);
__declspec(dllimport) int NtUserShowWindow(HWND, int);
__declspec(dllimport) int NtUserDrawText(HDC, const char *, int);
__declspec(dllimport) int NtUserDestroyWindow(HWND);
__declspec(dllimport) int SfWindowMessage(HWND,void *,int);
#define REMOTE_HWND 0x200000000ull
EXPORT BOOL WINAPI IsCharAlphaW(WCHAR c) {
    WORD bits;
    return GetStringTypeW(CT_CTYPE1,&c,1,&bits) && (bits&C1_ALPHA);
}
EXPORT LPSTR WINAPI CharNextExA(WORD cp,LPCSTR p,DWORD flags) {
    (void)flags;
    if (!p || !*p) return (LPSTR)p;
    if (cp==CP_UTF8 || (cp==CP_OEMCP && GetOEMCP()==CP_UTF8)) {
        BYTE ch=*p;
        int n=ch<0xc2 || ch>0xf4?1:ch<0xe0?2:ch<0xf0?3:4;
        for (int i=1;i<n;i++) if ((p[i]&0xc0)!=0x80) return (LPSTR)p+1;
        return (LPSTR)p+n;
    }
    return (LPSTR)p+1+(IsDBCSLeadByteEx(cp,*p) && p[1]);
}
EXPORT HWND WINAPI GetDesktopWindow(void) { return (HWND)1; }
EXPORT BOOL WINAPI EnumWindows(WNDENUMPROC callback,LPARAM param) {
    if (!callback) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    SfWindowId id={0};
    while (SfWindowMessage((HWND)(UINT_PTR)id.serial,&id,SF_WINDOW_NEXT)) {
        HWND hwnd=(HWND)(id.handle?id.handle:REMOTE_HWND+id.serial);
        if (!callback(hwnd,param)) return FALSE;
    }
    return TRUE;
}
EXPORT DWORD WINAPI GetWindowThreadProcessId(HWND h,DWORD *pid) {
    SfWindowId id={0};
    if (is_control(h)) h=GetParent(h);
    h=page_window(h);
    if ((UINT_PTR)h>>32==2) {
        if (SfWindowMessage((HWND)(UINT_PTR)(DWORD)(UINT_PTR)h,&id,SF_WINDOW_QUERY)) goto found;
    } else if (h) {
        while (SfWindowMessage((HWND)(UINT_PTR)id.serial,&id,SF_WINDOW_NEXT))
            if (id.handle==(UINT_PTR)h) goto found;
    }
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return 0;
found:
    if (pid) *pid=id.pid;
    return id.tid;
}
EXPORT DWORD WINAPI CharUpperBuffW(LPWSTR text,DWORD n) {
    return n?LCMapStringW(LOCALE_USER_DEFAULT,LCMAP_UPPERCASE,text,n,text,n):0;
}
static int display(HWND owner,const char *title,SfControl *dialog) {
    int bounds[]={-1,-1,380,168};
    HWND h=NtUserCreateWindowEx(title,bounds);
    if (!h) return 0;
    int native=SfWindowControl(h,SF_CONTROL_SET,dialog,page_window(owner)),result=0;
    if (!native) {
        char text[256];
        if ((dialog->style&MB_TYPEMASK)!=MB_OK ||
            !WideCharToMultiByte(CP_UTF8,0,(WCHAR *)dialog->text,-1,text,sizeof(text),NULL,NULL)) {
            SetLastError(ERROR_NOT_SUPPORTED); goto done;
        }
        result=NtUserMessageBox(title,text);
        if (result!=-1) goto done;
        result=0;
        NtUserDrawText((HDC)h,text,lstrlenA(text));
    }
    if (!NtUserShowWindow(h,SW_SHOW)) goto done;
    for (;;) {
        SfMessage m;
        int rc=SfWindowMessage(h,&m,1);
        if (rc<0) break;
        if (rc && m.msg==WM_COMMAND) { result=m.key; break; }
        if (rc && (m.msg==WM_CLOSE || (!native && (m.msg==WM_LBUTTONUP ||
            (m.msg==WM_KEYDOWN && (m.key==VK_RETURN || m.key==VK_ESCAPE)))))) {
            result=(dialog->style&MB_TYPEMASK)==MB_OK?IDOK:IDCANCEL;
            break;
        }
        Sleep(10);
    }
done:
    NtUserDestroyWindow(h);
    return result;
}
EXPORT int WINAPI MessageBoxIndirectW(const MSGBOXPARAMSW *p) {
    if (!p || p->cbSize!=sizeof(*p) || (p->dwStyle&MB_TYPEMASK)>MB_CANCELTRYCONTINUE) return 0;
    char title[96]="Message";
    SfControl dialog={.kind=SF_DIALOG,.token=1,.style=p->dwStyle};
    if (p->lpszCaption && (IS_INTRESOURCE(p->lpszCaption) ||
        !WideCharToMultiByte(CP_UTF8,0,p->lpszCaption,-1,title,sizeof(title),NULL,NULL))) return 0;
    if (p->lpszText) {
        if (IS_INTRESOURCE(p->lpszText) || lstrlenW(p->lpszText)>=SF_CONTROL_TEXT) return 0;
        lstrcpyW((WCHAR *)dialog.text,p->lpszText);
    }
    return display(p->hwndOwner,title,&dialog);
}
EXPORT int WINAPI MessageBoxIndirectA(const MSGBOXPARAMSA *p) {
    WCHAR title[96],text[SF_CONTROL_TEXT];
    if (!p || p->cbSize!=sizeof(*p)) return 0;
    if (p->lpszCaption && (IS_INTRESOURCE(p->lpszCaption) ||
        !MultiByteToWideChar(CP_ACP,0,p->lpszCaption,-1,title,96))) return 0;
    if (p->lpszText && (IS_INTRESOURCE(p->lpszText) ||
        !MultiByteToWideChar(CP_ACP,0,p->lpszText,-1,text,SF_CONTROL_TEXT))) return 0;
    MSGBOXPARAMSW params={.cbSize=sizeof(params),.hwndOwner=p->hwndOwner,.dwStyle=p->dwStyle,
        .lpszCaption=p->lpszCaption?title:NULL,.lpszText=p->lpszText?text:NULL};
    return MessageBoxIndirectW(&params);
}

/* Keep callbacks in user mode. Kernel window handles own the drawing state. */
static struct { char name[64]; WNDPROC proc; int extra; } classes[8];
typedef struct {
    HWND handle; WNDPROC proc; RECT client; BOOL visible;
    DWORD style; LONG_PTR user,extra[8]; int bytes;
} Window;
static Window windows[8];
static Window *find_window(HWND handle) {
    if (handle) for (int i=0; i<8; ++i) if (windows[i].handle == handle) return &windows[i];
    return NULL;
}
static WNDPROC lookup_class(const char *name) {
    if (!name) return NULL;
    if (IS_INTRESOURCE(name)) return (ULONG_PTR)name <= 8 ? classes[(ULONG_PTR)name-1].proc : NULL;
    for (int i=0; i<8; ++i) {
        if (!classes[i].proc) continue;
        int j = 0;
        while (name[j] && name[j] == classes[i].name[j]) ++j;
        if (name[j] == classes[i].name[j]) return classes[i].proc;
    }
    return NULL;
}
EXPORT ATOM WINAPI RegisterClassA(const WNDCLASSA *wc) {
    if (!wc || !wc->lpfnWndProc || IS_INTRESOURCE(wc->lpszClassName) || lookup_class(wc->lpszClassName)) return 0;
    for (int i=0; i<8; ++i) {
        if (classes[i].proc) continue;
        int j = 0;
        for (; wc->lpszClassName[j]; ++j) {
            if (j >= 63) return 0;
            classes[i].name[j] = wc->lpszClassName[j];
        }
        classes[i].name[j] = 0;
        classes[i].proc = wc->lpfnWndProc;
        classes[i].extra = wc->cbWndExtra;
        return i+1;
    }
    return 0;
}
static HWND create_window(DWORD extra,LPCSTR cls,LPCSTR title,DWORD style,int x,int y,int w,int h,
                          HWND parent,HMENU menu,HINSTANCE instance,LPVOID arg,const CREATESTRUCTW *wide) {
    if (style&WS_CHILD) {
        if (!find_window(parent) && !is_page(parent)) return NULL;
        return create_control(parent,(UINT_PTR)menu,cls,wide?(const void *)wide->lpszName:(const void *)title,
                              wide!=NULL,style,x,y,w,h);
    }
    WNDPROC proc = lookup_class(cls);
    if (!proc) return NULL;
    for (int i=0; i<8; ++i) {
        Window *win = &windows[i];
        if (win->handle) continue;
        if (w < 160 || w > SF_MAX_WIDTH) w = 640;
        if (h < 120 || h > SF_MAX_HEIGHT) h = 420;
        int bounds[] = {x,y,w,h};
        HWND handle = NtUserCreateWindowEx(title ? title : "",bounds);
        if (!handle) return NULL;
        *win = (Window){.handle=handle,.proc=proc,.client={0,0,w,h-SF_TITLE_HEIGHT},.style=style};
        for (unsigned j=0;j<8;j++) if (classes[j].proc==proc) win->bytes=classes[j].extra;
        CREATESTRUCTA cs = {arg,instance,menu,parent,h,w,y,x,style,title,cls,extra};
        if (proc(handle,WM_CREATE,0,wide?(LPARAM)wide:(LPARAM)&cs) == -1) {
            forget_controls(handle);
            NtUserDestroyWindow(handle);
            win->handle = NULL;
            return NULL;
        }
        if (style & WS_VISIBLE) ShowWindow(handle,SW_SHOW);
        return handle;
    }
    return NULL;
}
EXPORT HWND WINAPI CreateWindowExA(DWORD extra,LPCSTR cls,LPCSTR title,DWORD style,int x,int y,
                                    int w,int h,HWND parent,HMENU menu,HINSTANCE instance,LPVOID arg) {
    return create_window(extra,cls,title,style,x,y,w,h,parent,menu,instance,arg,NULL);
}
EXPORT BOOL WINAPI ShowWindow(HWND handle, int cmd) {
    if (is_control(handle)) return show_control(handle,cmd!=SW_HIDE);
    Window *win = find_window(handle);
    if (!win || !NtUserShowWindow(handle,cmd)) return FALSE;
    BOOL previous = win->visible;
    win->visible = cmd != SW_HIDE;
    win->proc(handle,WM_SHOWWINDOW,win->visible,0);
    return previous;
}
EXPORT BOOL WINAPI UpdateWindow(HWND handle) {
    Window *win = find_window(handle);
    if (!win || !win->visible) return FALSE;
    win->proc(handle,WM_PAINT,0,0);
    return TRUE;
}
EXPORT HDC WINAPI BeginPaint(HWND handle, LPPAINTSTRUCT ps) {
    Window *win = find_window(handle);
    if (!win || !ps) return NULL;
    *ps = (PAINTSTRUCT){.hdc=(HDC)handle,.rcPaint=win->client};
    return ps->hdc;
}
EXPORT BOOL WINAPI EndPaint(HWND handle, const PAINTSTRUCT *ps) {
    return find_window(handle) && ps && ps->hdc == (HDC)handle;
}
EXPORT int WINAPI DrawTextA(HDC dc, LPCSTR s, int n, LPRECT rect, UINT format) {
    (void)rect; (void)format;
    if (!s || !find_window((HWND)dc)) return 0;
    if (n < 0) { n = 0; while (s[n]) ++n; }
    return NtUserDrawText(dc,s,n);
}
EXPORT BOOL WINAPI DestroyWindow(HWND handle) {
    if (is_control(handle)) return destroy_control(handle);
    Window *win = find_window(handle);
    if (!win) return FALSE;
    win->proc(handle,WM_DESTROY,0,0);
    free_menu(handle);
    forget_controls(handle);
    win->handle = NULL;
    return NtUserDestroyWindow(handle);
}
static MSG posted[32];
static unsigned count;
EXPORT BOOL WINAPI PostMessageA(HWND h,UINT msg,WPARAM w,LPARAM l) {
    if ((UINT_PTR)h>>32==2 && msg==WM_CLOSE && !w && !l)
        return SfWindowMessage((HWND)(UINT_PTR)(DWORD)(UINT_PTR)h,NULL,SF_WINDOW_CLOSE);
    if ((h && !find_window(h)) || count>=32) return FALSE;
    posted[count++]=(MSG){.hwnd=h,.message=msg,.wParam=w,.lParam=l,.time=GetTickCount()};
    return TRUE;
}
EXPORT BOOL WINAPI PostMessageW(HWND h,UINT msg,WPARAM w,LPARAM l) { return PostMessageA(h,msg,w,l); }
EXPORT void WINAPI PostQuitMessage(int code) { PostMessageA(NULL,WM_QUIT,code,0); }
static BOOL peek_posted(MSG *out,HWND h,UINT low,UINT high,UINT flags) {
    for (unsigned i=0;i<count;i++) {
        MSG m=posted[i];
        if (m.message!=WM_QUIT && ((h && h!=m.hwnd) || ((low || high) && (m.message<low || m.message>high)))) continue;
        *out=m;
        if (flags&PM_REMOVE) {
            count--;
            for (unsigned j=i;j<count;j++) posted[j]=posted[j+1];
        }
        return TRUE;
    }
    return FALSE;
}
EXPORT BOOL WINAPI PeekMessageA(MSG *out,HWND h,UINT low,UINT high,UINT flags) {
    if (!out) return FALSE;
    /* A WM_CHAR posted by TranslateMessage must precede the next input
     * event, even when several keystrokes are already waiting in SF. */
    if (peek_posted(out,h,low,high,flags)) return TRUE;
    enum { slots=sizeof(windows)/sizeof(windows[0]) };
    static unsigned next;
    for (int i=0;i<slots && count<32;i++) {
        Window *win=windows+next;
        next=(next+1)%slots;
        if (!win->handle || !win->visible || (h && h!=win->handle)) continue;
        SfMessage m;
        if (SfWindowMessage(win->handle,&m,1)!=1) continue;
        LPARAM param=m.param;
        if ((m.msg==WM_COMMAND || m.msg==SF_WM_LIST || m.msg==WM_VSCROLL || m.msg==WM_HSCROLL) && param) {
            param=(LPARAM)control_handle(win->handle,m.param);
            if (!param) continue;
        }
        PostMessageA(win->handle,m.msg,m.key,param);
        if (peek_posted(out,h,low,high,flags)) return TRUE;
    }
    return FALSE;
}
EXPORT BOOL WINAPI PeekMessageW(MSG *out,HWND h,UINT low,UINT high,UINT flags) { return PeekMessageA(out,h,low,high,flags); }
EXPORT BOOL WINAPI GetMessageA(MSG *out,HWND h,UINT low,UINT high) {
    if (!out || (h && !find_window(h))) return -1;
    while (!PeekMessageA(out,h,low,high,PM_REMOVE)) Sleep(10);
    return out->message!=WM_QUIT;
}
EXPORT BOOL WINAPI GetMessageW(MSG *out,HWND h,UINT low,UINT high) { return GetMessageA(out,h,low,high); }
EXPORT LRESULT WINAPI SendMessageA(HWND h,UINT msg,WPARAM w,LPARAM l) {
    if (is_control(h)) return control_message(h,msg,w,l,FALSE);
    if (is_page(h)) return page_message(h,msg,w,l);
    Window *win=find_window(h);
    return win?win->proc(h,msg,w,l):0;
}
EXPORT LRESULT WINAPI SendMessageW(HWND h,UINT msg,WPARAM w,LPARAM l) {
    return is_control(h)?control_message(h,msg,w,l,TRUE):SendMessageA(h,msg,w,l);
}
EXPORT LRESULT WINAPI DispatchMessageA(const MSG *m) {
    if (!m) return 0;
    if ((m->message==WM_COMMAND || m->message==WM_VSCROLL || m->message==WM_HSCROLL) && m->lParam) {
        HWND parent=GetParent((HWND)m->lParam);
        if (parent && parent!=m->hwnd && page_window(parent)==m->hwnd)
            return SendMessageW(parent,m->message,m->wParam,m->lParam);
    }
    if (m->message==SF_WM_LIST) {
        HWND child=(HWND)m->lParam;
        if (page_window(GetParent(child))==m->hwnd) {
            SfControl control;
            if (get_control(child,&control) && control.kind==SF_TAB) {
                NMHDR notify={child,(UINT_PTR)GetDlgCtrlID(child),TCN_SELCHANGE};
                SendMessageW(m->hwnd,WM_NOTIFY,notify.idFrom,(LPARAM)&notify);
            } else list_event(child,m->wParam);
        }
        return 0;
    }
    if (m->message==WM_SIZE && m->wParam!=SIZE_MINIMIZED) {
        Window *win=find_window(m->hwnd);
        if (win) win->client=(RECT){0,0,LOWORD(m->lParam),HIWORD(m->lParam)};
    }
    return SendMessageA(m->hwnd,m->message,m->wParam,m->lParam);
}
EXPORT LRESULT WINAPI DispatchMessageW(const MSG *m) { return DispatchMessageA(m); }
EXPORT BOOL WINAPI TranslateMessage(const MSG *m) {
    if (!m || (m->message!=WM_KEYDOWN && m->message!=WM_KEYUP)) return FALSE;
    if (m->message==WM_KEYDOWN && !(m->lParam&(1<<24))) {
        UINT k=m->wParam;
        if (k>=65 && k<=90 && !(m->lParam&(1<<25))) k+=32;
        if (k>=32 && k<127) PostMessageA(m->hwnd,WM_CHAR,k,m->lParam);
    }
    return TRUE;
}
EXPORT BOOL WINAPI GetClientRect(HWND h,RECT *rect) {
    if (!rect) return FALSE;
    h=page_window(h);
    SfControl c;
    if (get_control(h,&c)) { *rect=(RECT){0,0,c.w,c.h}; return TRUE; }
    Window *win=find_window(h); if (!win) return FALSE;
    *rect=win->client; return TRUE;
}
EXPORT BOOL WINAPI InvalidateRect(HWND h,const RECT *rect,BOOL erase) {
    (void)rect; (void)erase; return PostMessageA(h,WM_PAINT,0,0);
}
EXPORT int WINAPI DrawTextW(HDC dc,LPCWSTR text,int n,LPRECT rect,UINT format) {
    char utf8[256];
    int size=WideCharToMultiByte(CP_UTF8,0,text,n,utf8,sizeof(utf8),NULL,NULL);
    return size?DrawTextA(dc,utf8,n<0?size-1:size,rect,format):0;
}
EXPORT LRESULT WINAPI DefWindowProcA(HWND handle, UINT msg, WPARAM w, LPARAM l) {
    (void)w; (void)l;
    if (msg == WM_CLOSE) DestroyWindow(handle);
    return 0;
}
EXPORT ATOM WINAPI RegisterClassW(const WNDCLASSW *wc) {
    char name[64];
    if (!wc || !WideCharToMultiByte(CP_UTF8,0,wc->lpszClassName,-1,name,sizeof(name),NULL,NULL)) return 0;
    WNDCLASSA a={.lpfnWndProc=wc->lpfnWndProc,.lpszClassName=name,.cbWndExtra=wc->cbWndExtra}; return RegisterClassA(&a);
}
EXPORT ATOM WINAPI RegisterClassExW(const WNDCLASSEXW *wc) {
    if (!wc || wc->cbSize!=sizeof(*wc) || wc->cbWndExtra<0 || wc->cbWndExtra>64) return 0;
    WNDCLASSW cls={.lpfnWndProc=wc->lpfnWndProc,.lpszClassName=wc->lpszClassName,.cbWndExtra=wc->cbWndExtra};
    return RegisterClassW(&cls);
}
static LONG_PTR window_long(HWND h,int index,LONG_PTR value,BOOL write) {
    if (is_page(h)) return page_long(h,index,value,write);
    SfControl c;
    if (get_control(h,&c)) {
        if (index==GWLP_ID) return c.id;
        if (index!=GWL_STYLE) { SetLastError(ERROR_INVALID_INDEX); return 0; }
        LONG old=c.style;
        if (write) { c.style=value; if (!set_control(h,&c)) return 0; }
        return old;
    }
    Window *win=find_window(h);
    if (!win) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    if (index==GWL_STYLE) { LONG old=win->style; if (write) win->style=value; return old; }
    LONG_PTR *slot;
    if (index==GWLP_USERDATA) slot=&win->user;
    else if (index>=0 && index<=win->bytes-8 && index<=56 && !(index&7)) slot=&win->extra[index/8];
    else { SetLastError(ERROR_INVALID_INDEX); return 0; }
    LONG_PTR old=*slot;
    if (write) *slot=value;
    return old;
}
EXPORT LONG_PTR WINAPI GetWindowLongPtrW(HWND h,int index) { return window_long(h,index,0,FALSE); }
EXPORT LONG_PTR WINAPI SetWindowLongPtrW(HWND h,int index,LONG_PTR value) { return window_long(h,index,value,TRUE); }
EXPORT LONG WINAPI GetWindowLongW(HWND h,int index) { return GetWindowLongPtrW(h,index); }
EXPORT LONG WINAPI SetWindowLongW(HWND h,int index,LONG value) { return SetWindowLongPtrW(h,index,value); }
EXPORT HWND WINAPI CreateWindowExW(DWORD ex,LPCWSTR cls,LPCWSTR title,DWORD style,int x,int y,int w,int h,
                                    HWND owner,HMENU menu,HINSTANCE instance,LPVOID arg) {
    char name[64],text[96]={0};
    if (!IS_INTRESOURCE(cls) && !WideCharToMultiByte(CP_UTF8,0,cls,-1,name,sizeof(name),NULL,NULL)) return NULL;
    if (title && !(style&WS_CHILD) && !WideCharToMultiByte(CP_UTF8,0,title,-1,text,sizeof(text),NULL,NULL)) return NULL;
    CREATESTRUCTW cs={arg,instance,menu,owner,h,w,y,x,style,title,cls,ex};
    return create_window(ex,IS_INTRESOURCE(cls)?(LPCSTR)cls:name,text,style,x,y,w,h,owner,menu,instance,arg,&cs);
}
EXPORT LRESULT WINAPI DefWindowProcW(HWND h,UINT msg,WPARAM w,LPARAM l) { return DefWindowProcA(h,msg,w,l); }
EXPORT BOOL WINAPI SetProcessDPIAware(void) { return TRUE; }
EXPORT HDC WINAPI GetDC(HWND h) { return !h?SCREEN_DC:find_window(h)?(HDC)h:NULL; }
EXPORT int WINAPI ReleaseDC(HWND h,HDC dc) { return dc && dc==GetDC(h); }
EXPORT int WINAPI GetSystemMetrics(int index) {
    SfDisplayInfo info;
    switch (index) {
    case SM_CXICON: case SM_CYICON: return SF_ICON_SIZE;
    case SM_CXSMICON: case SM_CYSMICON: return 16;
    case SM_CXSCREEN: case SM_CXVIRTUALSCREEN:
        return display_call(SF_DISPLAY_INFO,&info)?info.width:0;
    case SM_CYSCREEN: case SM_CYVIRTUALSCREEN:
        return display_call(SF_DISPLAY_INFO,&info)?info.height:0;
    case SM_CMONITORS: return display_call(SF_DISPLAY_INFO,&info);
    case SM_XVIRTUALSCREEN: case SM_YVIRTUALSCREEN: return 0;
    default: SetLastError(ERROR_NOT_SUPPORTED); return 0;
    }
}
static BOOL display_bounds(RECT *rect) {
    SfDisplayInfo info;
    if (!display_call(SF_DISPLAY_INFO,&info)) return FALSE;
    *rect=(RECT){0,0,info.width,info.height};
    return TRUE;
}
EXPORT BOOL WINAPI EnumDisplayMonitors(HDC dc,LPCRECT clip,MONITORENUMPROC fn,LPARAM arg) {
    RECT bounds;
    if (!fn) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (dc && dc!=SCREEN_DC) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (!display_bounds(&bounds)) return FALSE;
    if (clip) {
        if (clip->left>0) bounds.left=clip->left;
        if (clip->top>0) bounds.top=clip->top;
        if (clip->right<bounds.right) bounds.right=clip->right;
        if (clip->bottom<bounds.bottom) bounds.bottom=clip->bottom;
        if (bounds.bottom<=bounds.top || bounds.right<=bounds.left) return TRUE;
    }
    return fn((HMONITOR)1,dc,&bounds,arg);
}
static BOOL monitor_info(HMONITOR h,LPMONITORINFO info,BOOL wide) {
    if (h!=(HMONITOR)1) { SetLastError(ERROR_INVALID_MONITOR_HANDLE); return FALSE; }
    if (!info || info->cbSize<sizeof(*info)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (!display_bounds(&info->rcMonitor)) return FALSE;
    info->rcWork=info->rcMonitor;
    info->dwFlags=MONITORINFOF_PRIMARY;
    static const char device[]="\\\\.\\DISPLAY1";
    if (wide && info->cbSize>=sizeof(MONITORINFOEXW)) {
        for (unsigned i=0;i<sizeof(device);i++) ((MONITORINFOEXW *)info)->szDevice[i]=device[i];
    } else if (!wide && info->cbSize>=sizeof(MONITORINFOEXA)) {
        for (unsigned i=0;i<sizeof(device);i++) ((MONITORINFOEXA *)info)->szDevice[i]=device[i];
    }
    return TRUE;
}
EXPORT BOOL WINAPI GetMonitorInfoW(HMONITOR h,LPMONITORINFO info) { return monitor_info(h,info,TRUE); }
EXPORT BOOL WINAPI GetMonitorInfoA(HMONITOR h,LPMONITORINFO info) { return monitor_info(h,info,FALSE); }
static DWORD clipboard_owner;
static UINT format;
static HANDLE contents;
EXPORT BOOL WINAPI OpenClipboard(HWND h) {
    (void)h; DWORD free=0;
    return __atomic_compare_exchange_n(&clipboard_owner,&free,GetCurrentThreadId(),0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
EXPORT BOOL WINAPI CloseClipboard(void) {
    DWORD id=GetCurrentThreadId();
    return __atomic_compare_exchange_n(&clipboard_owner,&id,0,0,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
}
EXPORT BOOL WINAPI EmptyClipboard(void) {
    if (clipboard_owner!=GetCurrentThreadId()) return FALSE;
    if (contents) GlobalFree(contents);
    contents=NULL; format=0; return TRUE;
}
EXPORT HANDLE WINAPI GetClipboardData(UINT kind) { return clipboard_owner==GetCurrentThreadId() && kind==format?contents:NULL; }
EXPORT HANDLE WINAPI SetClipboardData(UINT kind,HANDLE h) {
    if ((kind!=CF_TEXT && kind!=CF_UNICODETEXT) || !h || !EmptyClipboard()) return NULL;
    format=kind; contents=h; return h;
}
EXPORT UINT WINAPI SendInput(UINT n,LPINPUT data,int size) {
    (void)n; (void)data; (void)size; SetLastError(ERROR_NOT_SUPPORTED); return 0;
}
EXPORT BOOL WINAPI SetCursorPos(int x,int y) { (void)x; (void)y; SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
EXPORT BOOL WINAPI InitializeTouchInjection(UINT32 n,DWORD mode) {
    (void)n; (void)mode; SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
}
EXPORT BOOL WINAPI InjectTouchInput(UINT32 n,const POINTER_TOUCH_INFO *p) {
    (void)n; (void)p; SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
}
