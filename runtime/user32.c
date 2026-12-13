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
