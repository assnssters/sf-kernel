#define _USER32_
#include <windows.h>

#define EXPORT __declspec(dllexport)
__declspec(dllimport) int NtUserMessageBox(const char *, const char *);
__declspec(dllimport) HWND NtUserCreateWindowEx(const char *, const int *);
__declspec(dllimport) int NtUserShowWindow(HWND, int);
__declspec(dllimport) int NtUserDrawText(HDC, const char *, int);
__declspec(dllimport) int NtUserDestroyWindow(HWND);
static int display(const char *title, const char *text) {
    return NtUserMessageBox(title,text);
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
        if (w < 160 || w > 634) w = 400;
        if (h < 120 || h > 474) h = 160;
        int bounds[] = {x,y,w,h};
        HWND handle = NtUserCreateWindowEx(title ? title : "",bounds);
        if (!handle) return NULL;
        *win = (Window){handle,proc,{0,0,w,h-36},FALSE};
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
EXPORT HDC WINAPI GetDC(HWND h) { return !h?(HDC)1:find_window(h)?(HDC)h:NULL; }
EXPORT int WINAPI ReleaseDC(HWND h,HDC dc) { return dc && dc==GetDC(h); }
EXPORT BOOL WINAPI EnumDisplayMonitors(HDC dc,LPCRECT clip,MONITORENUMPROC fn,LPARAM arg) {
    RECT bounds={0,0,640,480};
    if (clip) {
        if (clip->left>0) bounds.left=clip->left;
        if (clip->top>0) bounds.top=clip->top;
        if (clip->right<640) bounds.right=clip->right;
        if (clip->bottom<480) bounds.bottom=clip->bottom;
        if (bounds.bottom<=bounds.top || bounds.right<=bounds.left) return TRUE;
    }
    return fn && fn((HMONITOR)1,dc,&bounds,arg);
}
EXPORT BOOL WINAPI GetMonitorInfoW(HMONITOR h,LPMONITORINFO info) {
    if (h!=(HMONITOR)1 || !info || info->cbSize<sizeof(*info)) return FALSE;
    info->rcMonitor=info->rcWork=(RECT){0,0,640,480}; info->dwFlags=MONITORINFOF_PRIMARY;
    if (info->cbSize>=sizeof(MONITORINFOEXW)) lstrcpyW(((MONITORINFOEXW *)info)->szDevice,L"\\\\.\\DISPLAY1");
    return TRUE;
}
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
