#define _USER32_
#include <windows.h>
#include <commctrl.h>
#include "display.h"
#include "controls.h"
#include "winicons.h"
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
EXPORT BOOL WINAPI EnumThreadWindows(DWORD thread,WNDENUMPROC callback,LPARAM param) {
    if (thread==GetCurrentThreadId()) return EnumWindows(callback,param);
    if (!callback) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
EXPORT BOOL WINAPI EnumChildWindows(HWND parent,WNDENUMPROC callback,LPARAM param) {
    if (!callback) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    (void)parent; (void)param;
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
static HWND foreground;
static Window *find_window(HWND handle) {
    if (handle) for (int i=0; i<8; ++i) if (windows[i].handle == handle) return &windows[i];
    return NULL;
}
EXPORT BOOL WINAPI SetForegroundWindow(HWND handle) {
    if (!find_window(handle) && !is_control(handle)) return FALSE;
    foreground=handle;
    return TRUE;
}
EXPORT HWND WINAPI GetForegroundWindow(void) { return foreground; }
EXPORT BOOL WINAPI BringWindowToTop(HWND handle) { return SetForegroundWindow(handle); }
EXPORT BOOL WINAPI AdjustWindowRect(LPRECT rect,DWORD style,BOOL menu) {
    (void)menu;
    if (!rect) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (style&WS_CAPTION) rect->top-=SF_TITLE_HEIGHT;
    if (style&WS_THICKFRAME) {
        rect->left-=4; rect->right+=4; rect->top-=4; rect->bottom+=4;
    }
    return TRUE;
}
EXPORT LRESULT WINAPI CallWindowProcW(WNDPROC proc,HWND handle,UINT message,WPARAM w,LPARAM l) {
    return proc?proc(handle,message,w,l):DefWindowProcW(handle,message,w,l);
}
EXPORT LONG WINAPI ChangeDisplaySettingsExW(LPCWSTR device,LPDEVMODEW mode,HWND owner,DWORD flags,LPVOID param) {
    (void)device; (void)owner; (void)param;
    if (mode && mode->dmSize<offsetof(DEVMODEW,dmFields)+sizeof(mode->dmFields)) return DISP_CHANGE_BADMODE;
    if (flags&~(CDS_UPDATEREGISTRY|CDS_TEST|CDS_FULLSCREEN|CDS_GLOBAL|CDS_SET_PRIMARY|CDS_RESET|CDS_NORESET))
        return DISP_CHANGE_BADPARAM;
    return DISP_CHANGE_SUCCESSFUL;
}
EXPORT BOOL WINAPI ClientToScreen(HWND handle,LPPOINT point) {
    if (!point || (!find_window(handle) && !is_control(handle) && !is_page(handle))) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (find_window(handle)) point->y+=SF_TITLE_HEIGHT;
    return TRUE;
}
EXPORT WORD WINAPI CascadeWindows(HWND parent,UINT flags,LPCRECT rect,UINT count,const HWND *windows_to_cascade) {
    (void)parent; (void)flags; (void)rect; (void)count; (void)windows_to_cascade;
    return 0;
}
EXPORT HWND WINAPI GetAncestor(HWND handle,UINT flags) {
    (void)flags;
    if (find_window(handle)) return handle;
    return is_control(handle)?GetParent(handle):NULL;
}
EXPORT HDESK WINAPI CreateDesktopW(LPCWSTR name,LPCWSTR device,LPDEVMODEW mode,DWORD flags,
                                   ACCESS_MASK access,LPSECURITY_ATTRIBUTES attributes) {
    (void)device; (void)mode; (void)flags; (void)access; (void)attributes;
    if (!name || !*name) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return (HDESK)(ULONG_PTR)2; /* SF exposes its single compositor desktop. */
}
EXPORT HDESK WINAPI GetThreadDesktop(DWORD thread) {
    return thread==GetCurrentThreadId()?(HDESK)(ULONG_PTR)2:NULL;
}
EXPORT BOOL WINAPI SetThreadDesktop(HDESK desktop) {
    if (desktop==(HDESK)(ULONG_PTR)2) return TRUE;
    SetLastError(ERROR_INVALID_HANDLE);
    return FALSE;
}
EXPORT HWINSTA WINAPI GetProcessWindowStation(void) { return (HWINSTA)(ULONG_PTR)1; }
EXPORT BOOL WINAPI GetUserObjectInformationW(HANDLE object,int index,LPVOID info,DWORD length,LPDWORD needed) {
    static const WCHAR desktop_name[]=L"SF Desktop";
    static const WCHAR station_name[]=L"SF Window Station";
    const WCHAR *name=object==(HANDLE)(ULONG_PTR)2?desktop_name:
        object==(HANDLE)(ULONG_PTR)1?station_name:NULL;
    if (!name || index!=UOI_NAME || !needed) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    DWORD bytes=(lstrlenW(name)+1)*sizeof(WCHAR);
    *needed=bytes;
    if (!info || length<bytes) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    memcpy(info,name,bytes);
    return TRUE;
}
EXPORT int WINAPI FillRect(HDC dc,const RECT *rect,HBRUSH brush) {
    if (!dc || !rect || !brush || rect->right<rect->left || rect->bottom<rect->top) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    return 1;
}
EXPORT BOOL WINAPI DrawCaptionTempW(HWND window,HDC dc,LPRECT rect,HICON icon,HICON small,
                                    LPCWSTR text,UINT flags) {
    (void)window; (void)icon; (void)small; (void)flags;
    if (!rect) return FALSE;
    if (text) DrawTextW(dc,text,-1,rect,DT_SINGLELINE|DT_VCENTER|DT_END_ELLIPSIS);
    return TRUE;
}
EXPORT HBITMAP WINAPI LoadBitmapW(HINSTANCE module,LPCWSTR name) {
    (void)module; (void)name;
    SetLastError(ERROR_NOT_SUPPORTED);
    return NULL;
}
EXPORT BOOL WINAPI DrawFrameControl(HDC dc,LPRECT rect,UINT type,UINT state) {
    if (!dc || !rect || rect->right<rect->left || rect->bottom<rect->top ||
        (type!=DFC_BUTTON && type!=DFC_CAPTION && type!=DFC_MENU && type!=DFC_SCROLL && type!=DFC_POPUPMENU)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    (void)state;
    return TRUE;
}
EXPORT BOOL WINAPI DrawIconEx(HDC dc,int x,int y,HICON icon,int width,int height,UINT step,
                              HBRUSH brush,UINT flags) {
    (void)x; (void)y; (void)step; (void)brush; (void)flags;
    if (!dc || !icon || (width<0) || (height<0) ||
        (!IS_INTRESOURCE(icon) && GlobalSize(icon)<sizeof(Icon))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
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
    if (is_page(handle)) return show_page(handle,cmd!=SW_HIDE);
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
typedef struct { HWND window; UINT_PTR id; UINT interval,next; TIMERPROC callback; BOOL used; } SfTimer;
static SfTimer timers[16];
static UINT_PTR next_timer=1;
EXPORT UINT_PTR WINAPI SetTimer(HWND window,UINT_PTR id,UINT interval,TIMERPROC callback) {
    if (!window || !IsWindow(window)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return 0; }
    SfTimer *slot=NULL;
    for (unsigned i=0;i<sizeof(timers)/sizeof(timers[0]);i++) {
        if (timers[i].used && timers[i].window==window && timers[i].id==id && id) { slot=timers+i; break; }
        if (!timers[i].used && !slot) slot=timers+i;
    }
    if (!slot) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return 0; }
    if (!id) id=next_timer++;
    *slot=(SfTimer){window,id,max(interval,10u),GetTickCount()+max(interval,10u),callback,TRUE};
    return id;
}
EXPORT BOOL WINAPI KillTimer(HWND window,UINT_PTR id) {
    for (unsigned i=0;i<sizeof(timers)/sizeof(timers[0]);i++)
        if (timers[i].used && timers[i].window==window && timers[i].id==id) {
            timers[i].used=FALSE;
            return TRUE;
        }
    return FALSE;
}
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
    DWORD now=GetTickCount();
    for (unsigned i=0;i<sizeof(timers)/sizeof(timers[0]);i++) {
        SfTimer *timer=timers+i;
        if (!timer->used || (int)(now-timer->next)<0 || (h && h!=timer->window)) continue;
        timer->next=now+timer->interval;
        PostMessageA(timer->window,WM_TIMER,timer->id,(LPARAM)timer->callback);
        if (peek_posted(out,h,low,high,flags)) return TRUE;
    }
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
EXPORT LRESULT WINAPI SendMessageTimeoutW(HWND h,UINT msg,WPARAM w,LPARAM l,UINT flags,
                                          UINT timeout,PDWORD_PTR result) {
    (void)flags; (void)timeout;
    if (!IsWindow(h) && h) return 0;
    LRESULT value=SendMessageW(h,msg,w,l);
    if (result) *result=value;
    return 1;
}
EXPORT LRESULT WINAPI DispatchMessageA(const MSG *m) {
    if (!m) return 0;
    if (m->message==WM_TIMER && m->lParam) {
        ((TIMERPROC)m->lParam)(m->hwnd,WM_TIMER,m->wParam,m->time);
        return 0;
    }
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
EXPORT int WINAPI LoadStringA(HINSTANCE module,UINT id,LPSTR out,int capacity) {
    if (!out || capacity<=0) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    WCHAR wide[512];
    int length=LoadStringW(module,id,wide,min((unsigned)capacity,512u));
    if (!length) return 0;
    int bytes=WideCharToMultiByte(CP_ACP,0,wide,length,out,capacity-1,NULL,NULL);
    if (!bytes) return 0;
    out[bytes]=0;
    return bytes;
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
EXPORT BOOL WINAPI IsWindow(HWND handle) {
    return !!(find_window(handle) || is_control(handle) || is_page(handle));
}
EXPORT BOOL WINAPI IsWindowVisible(HWND handle) {
    Window *win=find_window(handle);
    if (win) return win->visible;
    SfControl control;
    return get_control(handle,&control) && !!(control.style&WS_VISIBLE);
}
EXPORT BOOL WINAPI IsWindowEnabled(HWND handle) {
    Window *win=find_window(handle);
    if (win) return TRUE;
    SfControl control;
    return get_control(handle,&control) && !(control.style&WS_DISABLED);
}
EXPORT BOOL WINAPI GetWindowPlacement(HWND handle,WINDOWPLACEMENT *placement) {
    if (!placement || placement->length!=sizeof(*placement) || !IsWindow(handle)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    RECT rect;
    if (!GetWindowRect(handle,&rect)) return FALSE;
    placement->flags=0;
    placement->showCmd=IsWindowVisible(handle)?SW_SHOWNORMAL:SW_HIDE;
    placement->ptMinPosition=(POINT){-1,-1};
    placement->ptMaxPosition=(POINT){-1,-1};
    placement->rcNormalPosition=rect;
    return TRUE;
}
EXPORT BOOL WINAPI IsIconic(HWND handle) { return IsWindow(handle)?FALSE:FALSE; }
EXPORT BOOL WINAPI IsZoomed(HWND handle) { return IsWindow(handle)?FALSE:FALSE; }
EXPORT BOOL WINAPI IsHungAppWindow(HWND handle) { return IsWindow(handle)?FALSE:FALSE; }
EXPORT BOOL WINAPI GetWindowRect(HWND handle,LPRECT rect) {
    if (!rect) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    Window *win=find_window(handle);
    if (win) { *rect=(RECT){0,0,win->client.right,win->client.bottom+SF_TITLE_HEIGHT}; return TRUE; }
    SfControl control;
    if (get_control(handle,&control)) {
        *rect=(RECT){control.x,control.y+SF_TITLE_HEIGHT,control.x+control.w,control.y+control.h+SF_TITLE_HEIGHT};
        return TRUE;
    }
    if (is_page(handle)) { *rect=(RECT){0,SF_TITLE_HEIGHT,0,SF_TITLE_HEIGHT}; return TRUE; }
    SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    return FALSE;
}
EXPORT HWND WINAPI GetWindow(HWND handle,UINT command) {
    (void)handle;
    if (command==GW_OWNER || command==GW_CHILD || command==GW_HWNDNEXT || command==GW_HWNDPREV)
        return NULL;
    return NULL;
}
EXPORT ULONG_PTR WINAPI GetClassLongPtrW(HWND handle,int index) {
    if (!IsWindow(handle)) SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    (void)index;
    return 0;
}
EXPORT DWORD WINAPI GetGuiResources(HANDLE process,DWORD flags) {
    if (!process || flags>1) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    DWORD count=0;
    for (unsigned i=0;i<sizeof(windows)/sizeof(windows[0]);i++) count+=!!windows[i].handle;
    return count;
}
EXPORT HDC WINAPI GetDC(HWND h) { return !h?SCREEN_DC:find_window(h)?(HDC)h:NULL; }
EXPORT BOOL WINAPI GetCursorPos(LPPOINT point) {
    if (!point) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *point=(POINT){0,0};
    return TRUE;
}
EXPORT int WINAPI MapWindowPoints(HWND from,HWND to,LPPOINT points,UINT count) {
    if ((!points && count) || (from && !IsWindow(from)) || (to && !IsWindow(to))) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    POINT a={0,0},b={0,0};
    if (from) ClientToScreen(from,&a);
    if (to) ClientToScreen(to,&b);
    int dx=a.x-b.x,dy=a.y-b.y;
    for (UINT i=0;i<count;i++) { points[i].x+=dx; points[i].y+=dy; }
    return MAKELONG((SHORT)dx,(SHORT)dy);
}
EXPORT BOOL WINAPI OpenIcon(HWND handle) {
    if (!IsWindow(handle)) return FALSE;
    ShowWindow(handle,SW_RESTORE);
    return TRUE;
}
EXPORT BOOL WINAPI SetWindowPos(HWND handle,HWND after,int x,int y,int width,int height,UINT flags) {
    (void)after;
    if (!IsWindow(handle)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (is_page(handle) && !(flags&SWP_NOMOVE)) move_page(handle,x,y);
    else if (!(flags&(SWP_NOMOVE|SWP_NOOWNERZORDER)) && (x || y)) {
        SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
    }
    if (!(flags&SWP_NOSIZE) && (width<1 || height<1)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    if (flags&SWP_HIDEWINDOW) ShowWindow(handle,SW_HIDE);
    else if (flags&SWP_SHOWWINDOW) ShowWindow(handle,SW_SHOW);
    return TRUE;
}
EXPORT VOID WINAPI SwitchToThisWindow(HWND handle,BOOL alt_tab) {
    (void)alt_tab;
    BringWindowToTop(handle);
}
EXPORT WORD WINAPI TileWindows(HWND parent,UINT flags,LPCRECT rect,UINT count,const HWND *windows_to_tile) {
    (void)parent; (void)flags; (void)rect; (void)count; (void)windows_to_tile;
    return 0;
}
EXPORT BOOL WINAPI TrackPopupMenu(HMENU menu,UINT flags,int x,int y,int reserved,HWND owner,const RECT *rect) {
    (void)flags; (void)x; (void)y; (void)reserved; (void)owner; (void)rect;
    return GetMenuItemCount(menu)>=0;
}
EXPORT BOOL WINAPI TrackPopupMenuEx(HMENU menu,UINT flags,int x,int y,HWND owner,LPTPMPARAMS params) {
    return TrackPopupMenu(menu,flags,x,y,0,owner,params?&params->rcExclude:NULL);
}
EXPORT BOOL WINAPI WinHelpW(HWND window,LPCWSTR help,UINT command,ULONG_PTR data) {
    (void)window; (void)help; (void)command; (void)data;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
EXPORT BOOL WINAPI ClipCursor(const RECT *rect) {
    (void)rect;
    return TRUE;
}
EXPORT HWND WINAPI SetFocus(HWND handle) {
    HWND old=foreground;
    if (!handle || IsWindow(handle)) foreground=handle;
    return old;
}
EXPORT COLORREF WINAPI GetSysColor(int index) {
    static const COLORREF colors[]={0x00c8c8c8,0x00404040,0x00ffffff,0x00c0c0c0,
        0x00808080,0x00000000,0x00f0f0f0,0x00000000,0x00000000,0x00d77800,
        0x00ffffff,0x00000000,0x00f0f0f0,0x00000000,0x00f0f0f0,0x00000000};
    if (index<0 || (unsigned)index>=sizeof(colors)/sizeof(colors[0])) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    return colors[index];
}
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
EXPORT BOOL WINAPI EnumDisplayDevicesW(LPCWSTR device,DWORD index,PDISPLAY_DEVICEW out,DWORD flags) {
    (void)flags;
    if (!out || out->cb!=sizeof(*out) || index || (device && *device)) return FALSE;
    ZeroMemory(out,sizeof(*out));
    out->cb=sizeof(*out);
    lstrcpyW(out->DeviceName,L"\\\\.\\DISPLAY1");
    lstrcpyW(out->DeviceString,L"SF virtual display");
    lstrcpyW(out->DeviceID,L"SF\\DISPLAY\\0001");
    out->StateFlags=DISPLAY_DEVICE_ATTACHED_TO_DESKTOP|DISPLAY_DEVICE_PRIMARY_DEVICE;
    return TRUE;
}
EXPORT BOOL WINAPI EnumDisplaySettingsExW(LPCWSTR device,DWORD mode,DEVMODEW *settings,DWORD flags) {
    (void)device; (void)flags;
    SfDisplayInfo info;
    if (!settings || settings->dmSize<sizeof(*settings) ||
        (mode!=ENUM_CURRENT_SETTINGS && mode!=ENUM_REGISTRY_SETTINGS) ||
        !display_call(SF_DISPLAY_INFO,&info)) return FALSE;
    settings->dmPelsWidth=info.width;
    settings->dmPelsHeight=info.height;
    settings->dmBitsPerPel=32;
    settings->dmDisplayFrequency=60;
    settings->dmFields=DM_PELSWIDTH|DM_PELSHEIGHT|DM_BITSPERPEL|DM_DISPLAYFREQUENCY;
    return TRUE;
}
EXPORT BOOL WINAPI ExitWindowsEx(UINT flags,DWORD reason) {
    (void)flags; (void)reason;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
EXPORT BOOL WINAPI PaintDesktop(HDC dc) { (void)dc; return TRUE; }
EXPORT BOOL WINAPI SendNotifyMessageW(HWND window,UINT message,WPARAM w,LPARAM l) {
    return PostMessageW(window,message,w,l);
}
EXPORT HCURSOR WINAPI SetCursor(HCURSOR cursor) {
    static HCURSOR current;
    HCURSOR previous=current;
    current=cursor;
    return previous;
}
EXPORT HWND WINAPI SetParent(HWND child,HWND parent) {
    if (!IsWindow(child) || (parent && !IsWindow(parent))) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return NULL;
    }
    if (parent) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    return NULL;
}
static HWND shell_window;
EXPORT BOOL WINAPI SetShellWindow(HWND window) {
    if (!IsWindow(window)) return FALSE;
    shell_window=window;
    return TRUE;
}
EXPORT BOOL WINAPI UnregisterClassW(LPCWSTR name,HINSTANCE instance) {
    (void)instance;
    if (!name || IS_INTRESOURCE(name)) return FALSE;
    for (unsigned i=0;i<sizeof(classes)/sizeof(classes[0]);i++) {
        if (!classes[i].proc || lstrcmpW((LPCWSTR)name,L"")) continue;
        char narrow[64];
        if (!WideCharToMultiByte(CP_UTF8,0,name,-1,narrow,sizeof(narrow),NULL,NULL)) return FALSE;
        unsigned j=0;
        while (narrow[j] && narrow[j]==classes[i].name[j]) j++;
        if (narrow[j] || classes[i].name[j]) continue;
        for (unsigned k=0;k<sizeof(windows)/sizeof(windows[0]);k++)
            if (windows[k].proc==classes[i].proc) return FALSE;
        ZeroMemory(&classes[i],sizeof(classes[i]));
        return TRUE;
    }
    SetLastError(ERROR_CLASS_DOES_NOT_EXIST);
    return FALSE;
}
EXPORT BOOL WINAPI UpdateLayeredWindow(HWND window,HDC destination,POINT *destination_point,
        SIZE *size,HDC source,POINT *source_point,COLORREF key,BLENDFUNCTION *blend,DWORD flags) {
    (void)destination; (void)destination_point; (void)size; (void)source;
    (void)source_point; (void)key; (void)blend; (void)flags;
    if (!IsWindow(window)) SetLastError(ERROR_INVALID_WINDOW_HANDLE);
    else SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
EXPORT BOOL WINAPI SystemParametersInfoW(UINT action,UINT parameter,PVOID data,UINT flags) {
    (void)parameter; (void)flags;
    if (action==SPI_GETWORKAREA && data) return display_bounds(data);
    if (action==SPI_SETICONTITLEWRAP) return TRUE;
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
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

/* Focus, capture and accelerators stay in this process: SF routes input
 * messages to the owning window through the compositor. */
static HWND capture_window,focus_window;
static UINT last_message_pos;
EXPORT HWND WINAPI GetCapture(void) { return capture_window; }
EXPORT HWND WINAPI SetCapture(HWND handle) {
    HWND previous=capture_window;
    if (handle && !IsWindow(handle)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
    capture_window=handle;
    return previous;
}
EXPORT BOOL WINAPI ReleaseCapture(void) {
    capture_window=NULL;
    return TRUE;
}
EXPORT HWND WINAPI GetFocus(void) { return focus_window; }
EXPORT HWND WINAPI SetActiveWindow(HWND handle) {
    HWND previous=foreground;
    if (handle && !IsWindow(handle)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return NULL; }
    if (handle) foreground=handle;
    return previous;
}
EXPORT DWORD WINAPI GetMessagePos(void) { return last_message_pos; }
EXPORT SHORT WINAPI GetKeyState(int key) {
    (void)key;
    return 0;
}
EXPORT BOOL WINAPI ScreenToClient(HWND handle,LPPOINT point) {
    if (!point || (!find_window(handle) && !is_control(handle) && !is_page(handle))) {
        SetLastError(ERROR_INVALID_WINDOW_HANDLE);
        return FALSE;
    }
    if (find_window(handle)) point->y-=SF_TITLE_HEIGHT;
    return TRUE;
}
EXPORT UINT WINAPI GetDpiForWindow(HWND handle) {
    (void)handle;
    return 96;
}
EXPORT HMONITOR WINAPI MonitorFromRect(const RECT *rect,DWORD flags) {
    (void)rect; (void)flags;
    return (HMONITOR)1;
}
EXPORT HMONITOR WINAPI MonitorFromWindow(HWND handle,DWORD flags) {
    (void)handle; (void)flags;
    return (HMONITOR)1;
}
EXPORT HMONITOR WINAPI MonitorFromPoint(POINT point,DWORD flags) {
    (void)point; (void)flags;
    return (HMONITOR)1;
}
static UINT registered_message=0xc000;
EXPORT UINT WINAPI RegisterWindowMessageW(LPCWSTR name) {
    if (!name || !*name) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return registered_message++;
}
EXPORT UINT WINAPI RegisterWindowMessageA(LPCSTR name) {
    WCHAR text[128];
    if (!name || !MultiByteToWideChar(CP_ACP,0,name,-1,text,128)) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    return RegisterWindowMessageW(text);
}
static UINT clipboard_formats;
EXPORT UINT WINAPI RegisterClipboardFormatW(LPCWSTR name) {
    if (!name || !*name) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    return 0xc000+(++clipboard_formats);
}
EXPORT UINT WINAPI RegisterClipboardFormatA(LPCSTR name) {
    WCHAR text[128];
    if (!name || !MultiByteToWideChar(CP_ACP,0,name,-1,text,128)) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    return RegisterClipboardFormatW(text);
}
EXPORT BOOL WINAPI IsClipboardFormatAvailable(UINT kind) {
    return kind==CF_TEXT || kind==CF_UNICODETEXT;
}
EXPORT HWND WINAPI FindWindowExW(HWND parent,HWND after,LPCWSTR cls,LPCWSTR title) {
    (void)parent; (void)after; (void)cls; (void)title;
    return NULL;
}
EXPORT BOOL WINAPI GetWindowInfo(HWND handle,PWINDOWINFO info) {
    RECT rect,client;
    if (!info || info->cbSize!=sizeof(*info) || !IsWindow(handle) ||
        !GetWindowRect(handle,&rect) || !GetClientRect(handle,&client)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    info->rcWindow=rect;
    info->rcClient=client;
    info->dwStyle=GetWindowLongW(handle,GWL_STYLE);
    info->dwExStyle=0;
    info->dwWindowStatus=IsWindowVisible(handle)?WS_ACTIVECAPTION:0;
    info->cxWindowBorders=0;
    info->cyWindowBorders=SF_TITLE_HEIGHT;
    info->atomWindowType=0;
    info->wCreatorVersion=0x0400;
    return TRUE;
}
EXPORT BOOL WINAPI AdjustWindowRectEx(LPRECT rect,DWORD style,BOOL menu,DWORD extra) {
    (void)extra;
    return AdjustWindowRect(rect,style,menu);
}
EXPORT int WINAPI GetScrollPos(HWND handle,int bar) {
    SCROLLINFO info={.cbSize=sizeof(info),.fMask=SIF_POS};
    return GetScrollInfo(handle,bar,&info)?info.nPos:0;
}
EXPORT BOOL WINAPI GetScrollInfo(HWND handle,int bar,LPSCROLLINFO info) {
    (void)bar;
    if (!info || info->cbSize!=sizeof(*info) || !IsWindow(handle)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    if (info->fMask&(SIF_POS|SIF_RANGE|SIF_PAGE)) {
        info->nPos=0; info->nMin=0; info->nMax=0; info->nPage=0;
    }
    return TRUE;
}
EXPORT int WINAPI SetScrollPos(HWND handle,int bar,int pos,BOOL redraw) {
    (void)bar; (void)pos; (void)redraw;
    return IsWindow(handle)?0:0;
}
EXPORT int WINAPI SetScrollInfo(HWND handle,int bar,LPCSCROLLINFO info,BOOL redraw) {
    (void)bar; (void)redraw;
    if (!info || info->cbSize!=sizeof(*info) || !IsWindow(handle)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    return TRUE;
}
EXPORT BOOL WINAPI ScrollWindow(HWND handle,int dx,int dy,const RECT *rect,const RECT *update) {
    (void)dx; (void)dy; (void)rect; (void)update;
    if (!IsWindow(handle)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    return InvalidateRect(handle,NULL,TRUE);
}
EXPORT int WINAPI ScrollWindowEx(HWND handle,int dx,int dy,const RECT *rect,const RECT *update,
                                 HRGN rgn,LPRECT invalid,UINT flags) {
    (void)dx; (void)dy; (void)rect; (void)update; (void)rgn; (void)invalid; (void)flags;
    if (!IsWindow(handle)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return ERROR; }
    InvalidateRect(handle,NULL,TRUE);
    return SIMPLEREGION;
}
EXPORT BOOL WINAPI RedrawWindow(HWND handle,const RECT *rect,HRGN rgn,UINT flags) {
    (void)rgn; (void)flags;
    if (!IsWindow(handle)) { SetLastError(ERROR_INVALID_WINDOW_HANDLE); return FALSE; }
    if (rect) InvalidateRect(handle,rect,TRUE);
    return TRUE;
}
EXPORT BOOL WINAPI SetWindowPlacement(HWND handle,const WINDOWPLACEMENT *placement) {
    if (!placement || placement->length!=sizeof(*placement) || !IsWindow(handle)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    if (placement->showCmd==SW_SHOWMINIMIZED || placement->showCmd==SW_SHOWMAXIMIZED) {
        SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
    }
    return TRUE;
}
EXPORT BOOL WINAPI SetSysColors(int count,const INT *elements,const COLORREF *colors) {
    (void)count; (void)elements; (void)colors;
    return TRUE;
}
EXPORT HANDLE WINAPI GetPropW(HWND handle,LPCWSTR name) {
    (void)handle; (void)name;
    return NULL;
}
EXPORT BOOL WINAPI DrawFocusRect(HDC dc,const RECT *rect) {
    if (!dc || !rect) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return TRUE;
}
EXPORT BOOL WINAPI FrameRect(HDC dc,const RECT *rect,HBRUSH brush) {
    if (!dc || !rect || !brush) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return TRUE;
}
EXPORT BOOL WINAPI DrawEdge(HDC dc,LPRECT rect,UINT edge,UINT flags) {
    (void)edge; (void)flags;
    if (!dc || !rect) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return TRUE;
}
EXPORT HBRUSH WINAPI GetSysColorBrush(int index) {
    static struct { DWORD type,color; } brushes[16];
    if (index<0 || index>=16) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    brushes[index].type=OBJ_BRUSH;
    brushes[index].color=GetSysColor(index);
    return (HBRUSH)&brushes[index];
}
EXPORT LPWSTR WINAPI CharUpperW(LPWSTR text) {
    if (IS_INTRESOURCE(text)) return text;
    CharUpperBuffW(text,lstrlenW(text));
    return text;
}
EXPORT BOOL WINAPI CheckRadioButton(HWND dialog,int first,int last,int check) {
    if (!IsWindow(dialog) || check<first || check>last) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    for (int id=first;id<=last;id++) SendMessageW(GetDlgItem(dialog,id),BM_SETCHECK,id==check,0);
    return TRUE;
}
EXPORT BOOL WINAPI IsDialogMessageW(HWND dialog,LPMSG msg) {
    if (!IsWindow(dialog) || !msg) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    (void)dialog;
    return FALSE;
}
static void *accelerator_hook;
EXPORT HACCEL WINAPI LoadAcceleratorsW(HINSTANCE instance,LPCWSTR name) {
    (void)instance;
    if (!name) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    return (HACCEL)&accelerator_hook;
}
EXPORT HACCEL WINAPI LoadAcceleratorsA(HINSTANCE instance,LPCSTR name) {
    WCHAR text[64];
    if (!name || !MultiByteToWideChar(CP_ACP,0,name,-1,text,64)) {
        SetLastError(ERROR_INVALID_PARAMETER); return NULL;
    }
    return LoadAcceleratorsW(instance,text);
}
EXPORT int WINAPI TranslateAcceleratorW(HWND window,HACCEL table,LPMSG msg) {
    (void)window; (void)table; (void)msg;
    return 0;
}
EXPORT int WINAPI TranslateAcceleratorA(HWND window,HACCEL table,LPMSG msg) {
    (void)window; (void)table; (void)msg;
    return 0;
}
EXPORT BOOL WINAPI TranslateMDISysAccel(HWND client,LPMSG msg) {
    (void)client; (void)msg;
    return FALSE;
}
EXPORT LRESULT WINAPI DefFrameProcW(HWND frame,HWND client,UINT message,WPARAM w,LPARAM l) {
    (void)client;
    return DefWindowProcW(frame,message,w,l);
}
EXPORT LRESULT WINAPI DefMDIChildProcW(HWND child,UINT message,WPARAM w,LPARAM l) {
    return DefWindowProcW(child,message,w,l);
}
EXPORT HHOOK WINAPI SetWindowsHookExW(int id,HOOKPROC proc,HINSTANCE instance,DWORD thread) {
    (void)instance; (void)thread;
    if (!proc) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    (void)id;
    return (HHOOK)&accelerator_hook;
}
EXPORT BOOL WINAPI UnhookWindowsHookEx(HHOOK hook) {
    return hook==(HHOOK)&accelerator_hook;
}
EXPORT LRESULT WINAPI CallNextHookEx(HHOOK hook,int code,WPARAM w,LPARAM l) {
    (void)hook; (void)code; (void)w; (void)l;
    return 0;
}
EXPORT UINT WINAPI GetDlgItemInt(HWND dialog,int item,BOOL *translated,BOOL sign) {
    WCHAR text[64];
    if (translated) *translated=FALSE;
    if (!dialog) { SetLastError(ERROR_INVALID_HANDLE); return 0; }
    if (!GetDlgItemTextW(dialog,item,text,64)) return 0;
    BOOL negative=FALSE,valid=FALSE;
    unsigned long long value=0;
    const WCHAR *p=text;
    while (*p==' '||(*p>='\t'&&*p<='\r')) p++;
    if (sign && (*p=='-'||*p=='+')) negative=*p++=='-';
    for (;*p;p++) {
        if (*p<'0'||*p>'9') break;
        valid=TRUE;
        value=value*10+(*p-'0');
        if (value>0xffffffffull) { valid=FALSE; break; }
    }
    if (!valid) return 0;
    if (translated) *translated=TRUE;
    long long result=(long long)value;
    if (negative) result=-result;
    return (UINT)result;
}
EXPORT BOOL WINAPI SetDlgItemInt(HWND dialog,int item,UINT value,BOOL sign) {
    WCHAR text[24];
    if (sign && (int)value<0) wsprintfW(text,L"%d",(int)value);
    else wsprintfW(text,L"%u",value);
    return SetDlgItemTextW(dialog,item,text);
}
