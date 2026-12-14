#define _USER32_
#include <windows.h>
#include "display.h"

#define EXPORT __declspec(dllexport)
__declspec(dllimport) int NtUserMessageBox(const char *, const char *);
__declspec(dllimport) HWND NtUserCreateWindowEx(const char *, const int *);
__declspec(dllimport) int NtUserShowWindow(HWND, int);
__declspec(dllimport) int NtUserDrawText(HDC, const char *, int);
__declspec(dllimport) int NtUserDestroyWindow(HWND);
__declspec(dllimport) int SfWindowMessage(HWND,SfMessage *,int);
static int display(const char *title, const char *text) {
    int result=NtUserMessageBox(title,text);
    if (result!=-1) return result;
    int bounds[]={-1,-1,380,168};
    HWND h=NtUserCreateWindowEx(title,bounds);
    if (!h) return 0;
    NtUserShowWindow(h,SW_SHOW);
    NtUserDrawText((HDC)h,text,lstrlenA(text));
    for (;;) {
        SfMessage m;
        int rc=SfWindowMessage(h,&m,1);
        if (rc<0 || (rc && (m.msg==WM_CLOSE || m.msg==WM_LBUTTONUP ||
            (m.msg==WM_KEYDOWN && (m.key==VK_RETURN || m.key==VK_ESCAPE))))) break;
        Sleep(10);
    }
    NtUserDestroyWindow(h); return IDOK;
}
/* Absolute dispatch pointer also exercises DIR64 when rebased. */
static int (*volatile message_box)(const char *,const char *) = display;
EXPORT int WINAPI MessageBoxA(HWND owner, const char *text, const char *caption, unsigned flags) {
    (void)owner;
    (void)flags;
    return message_box(caption ? caption : "Message", text ? text : "");
}

/* Keep callbacks in user mode. Kernel window handles own the drawing state. */
static struct { char name[64]; WNDPROC proc; } classes[8];
typedef struct { HWND handle; WNDPROC proc; RECT client; BOOL visible; } Window;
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
        return i+1;
    }
    return 0;
}
EXPORT HWND WINAPI CreateWindowExA(DWORD extra, LPCSTR cls, LPCSTR title, DWORD style, int x, int y,
                                    int w, int h, HWND parent, HMENU menu, HINSTANCE instance, LPVOID arg) {
    WNDPROC proc = lookup_class(cls);
    if (!proc) return NULL;
    for (int i=0; i<8; ++i) {
        Window *win = &windows[i];
        if (win->handle) continue;
        if (w < 160 || w > SF_MAX_WIDTH) w = 400;
        if (h < 120 || h > SF_MAX_HEIGHT) h = 160;
        int bounds[] = {x,y,w,h};
        HWND handle = NtUserCreateWindowEx(title ? title : "",bounds);
        if (!handle) return NULL;
        *win = (Window){handle,proc,{0,0,w,h-SF_TITLE_HEIGHT},FALSE};
        CREATESTRUCTA cs = {arg,instance,menu,parent,h,w,y,x,style,title,cls,extra};
        if (proc(handle,WM_CREATE,0,(LPARAM)&cs) == -1) {
            NtUserDestroyWindow(handle);
            win->handle = NULL;
            return NULL;
        }
        if (style & WS_VISIBLE) ShowWindow(handle,SW_SHOW);
        return handle;
    }
    return NULL;
}
EXPORT BOOL WINAPI ShowWindow(HWND handle, int cmd) {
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
    Window *win = find_window(handle);
    if (!win) return FALSE;
    win->proc(handle,WM_DESTROY,0,0);
    win->handle = NULL;
    return NtUserDestroyWindow(handle);
}
static MSG posted[32];
static unsigned count;
EXPORT BOOL WINAPI PostMessageA(HWND h,UINT msg,WPARAM w,LPARAM l) {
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
        PostMessageA(win->handle,m.msg,m.key,m.param);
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
    Window *win=find_window(h);
    return win?win->proc(h,msg,w,l):0;
}
EXPORT LRESULT WINAPI SendMessageW(HWND h,UINT msg,WPARAM w,LPARAM l) { return SendMessageA(h,msg,w,l); }
EXPORT LRESULT WINAPI DispatchMessageA(const MSG *m) {
    if (!m) return 0;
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
    Window *win=find_window(h); if (!win || !rect) return FALSE;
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
EXPORT int WINAPI MessageBoxW(HWND owner,LPCWSTR text,LPCWSTR title,UINT flags) {
    char t[96]="Message",s[256]={0};
    if (title && !WideCharToMultiByte(CP_UTF8,0,title,-1,t,sizeof(t),NULL,NULL)) return 0;
    if (text && !WideCharToMultiByte(CP_UTF8,0,text,-1,s,sizeof(s),NULL,NULL)) return 0;
    return MessageBoxA(owner,s,t,flags);
}
EXPORT LRESULT WINAPI DefWindowProcA(HWND handle, UINT msg, WPARAM w, LPARAM l) {
    (void)w; (void)l;
    if (msg == WM_CLOSE) DestroyWindow(handle);
    return 0;
}
EXPORT ATOM WINAPI RegisterClassW(const WNDCLASSW *wc) {
    char name[64];
    if (!wc || !WideCharToMultiByte(CP_UTF8,0,wc->lpszClassName,-1,name,sizeof(name),NULL,NULL)) return 0;
    WNDCLASSA a={.lpfnWndProc=wc->lpfnWndProc,.lpszClassName=name}; return RegisterClassA(&a);
}
EXPORT HWND WINAPI CreateWindowExW(DWORD ex,LPCWSTR cls,LPCWSTR title,DWORD style,int x,int y,int w,int h,
                                    HWND owner,HMENU menu,HINSTANCE instance,LPVOID arg) {
    char name[64],text[96]={0};
    if (!IS_INTRESOURCE(cls) && !WideCharToMultiByte(CP_UTF8,0,cls,-1,name,sizeof(name),NULL,NULL)) return NULL;
    if (title && !WideCharToMultiByte(CP_UTF8,0,title,-1,text,sizeof(text),NULL,NULL)) return NULL;
    return CreateWindowExA(ex,IS_INTRESOURCE(cls)?(LPCSTR)cls:name,text,style,x,y,w,h,owner,menu,instance,arg);
}
EXPORT LRESULT WINAPI DefWindowProcW(HWND h,UINT msg,WPARAM w,LPARAM l) { return DefWindowProcA(h,msg,w,l); }
EXPORT BOOL WINAPI SetProcessDPIAware(void) { return TRUE; }
EXPORT HDC WINAPI GetDC(HWND h) { return !h?SCREEN_DC:find_window(h)?(HDC)h:NULL; }
EXPORT int WINAPI ReleaseDC(HWND h,HDC dc) { return dc && dc==GetDC(h); }
EXPORT int WINAPI GetSystemMetrics(int index) {
    SfDisplayInfo info;
    switch (index) {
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
