#define _USER32_
#define _COMCTL32_
#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include "controls.h"

#define EXPORT __declspec(dllexport)
#ifndef ID_APPLY_NOW
#define ID_APPLY_NOW 0x3021
#endif
__declspec(dllimport) HWND NtUserCreateWindowEx(const char *,const int *);
__declspec(dllimport) int NtUserShowWindow(HWND,int);
__declspec(dllimport) int NtUserDestroyWindow(HWND);
__declspec(dllimport) int SfWindowMessage(HWND,void *,int);

/* Dialog resources are WORD streams with DWORD-aligned control headers.
 * Strings and ordinals point into the loaded PE and never leave this process. */
typedef struct { const WORD *p,*end; BOOL error; } Reader;
static WORD word(Reader *r) {
    if (r->p==r->end) { r->error=TRUE; return 0; }
    return *r->p++;
}
static DWORD dword(Reader *r) { WORD low=word(r); return MAKELONG(low,word(r)); }
static LPCWSTR field(Reader *r) {
    const WORD *s=r->p;
    WORD first=word(r);
    if (first==0xffff) return MAKEINTRESOURCEW(word(r));
    if (first) while (word(r)) {}
    return r->error?NULL:s;
}
typedef struct {
    DLGPROC proc;
    BOOL done,sheet,modeless;
    INT_PTR result;
    HWND tab,apply;
    UINT count,active;
    struct { HWND window; const PROPSHEETPAGEW *page; BOOL initialized,dirty; } pages[16];
} Dialog;
static ATOM dialog_atom;
static LRESULT CALLBACK dialog_proc(HWND h,UINT msg,WPARAM w,LPARAM l);
static Dialog *dialog(HWND h) { return (Dialog *)GetWindowLongPtrW(h,GWLP_USERDATA); }
/* Read only the header style, for deciding how a dialog should be hosted. */
static DWORD template_style(HINSTANCE module,LPCWSTR name) {
    HRSRC res=FindResourceW(module,name,MAKEINTRESOURCEW(5));
    const WORD *data=res?LockResource(LoadResource(module,res)):NULL;
    if (!data) return 0;
    Reader r={.p=data,.end=data+SizeofResource(module,res)/2};
    DWORD style=dword(&r);
    if (style==0xffff0001) { dword(&r); dword(&r); style=dword(&r); }
    return r.error?0:style;
}
static BOOL parse_template(HINSTANCE module,LPCWSTR name,HWND parent,int top,
                           int *width,int *height,LPCWSTR *caption) {
    HRSRC res=FindResourceW(module,name,MAKEINTRESOURCEW(5));
    const WORD *data=res?LockResource(LoadResource(module,res)):NULL;
    if (!data) return FALSE;
    Reader r={.p=data,.end=data+SizeofResource(module,res)/2};
    DWORD style=dword(&r);
    BOOL extended=style==0xffff0001;
    if (extended) { dword(&r); dword(&r); style=dword(&r); }
    else dword(&r);
    unsigned count=word(&r);
    word(&r); word(&r);
    int w=word(&r)*2,h=word(&r)*2;
    LPCWSTR menu=field(&r);
    field(&r);
    LPCWSTR title=field(&r);
    if (style&DS_SETFONT) { word(&r); if (extended) dword(&r); field(&r); }
    if (r.error || count>SF_CONTROL_COUNT || w<1 || h<1) return FALSE;
    if (width) *width=w;
    if (height) *height=h;
    if (caption) *caption=title;
    if (!parent) return TRUE;
    for (unsigned i=0;i<count;i++) {
        if ((UINT_PTR)r.p&2) word(&r);
        DWORD flags,ex;
        if (extended) { dword(&r); ex=dword(&r); flags=dword(&r); }
        else { flags=dword(&r); ex=dword(&r); }
        int x=(short)word(&r)*2,y=(short)word(&r)*2+top;
        int cx=word(&r)*2,cy=word(&r)*2;
        DWORD id=extended?dword(&r):word(&r);
        LPCWSTR cls=field(&r),text=field(&r);
        unsigned extra=word(&r);
        if (r.error || !cls || extra) return FALSE;
        /* An unsupported child control must not abort the whole dialog;
         * keep the frame/window so the application can still run. */
        CreateWindowExW(ex,cls,text,flags|WS_CHILD,x,y,cx,cy,parent,(HMENU)(UINT_PTR)id,module,NULL);
    }
    /* Attach the template's menu after the children so its bar control is
     * the last child and the client area is measured without it. */
    if (!r.error && menu && (IS_INTRESOURCE(menu) || *menu)) {
        HMENU bar=LoadMenuW(module,menu);
        if (bar) SetMenu(parent,bar);
    }
    return !r.error;
}
static LONG_PTR notify_page(HWND page,UINT code,LPARAM param) {
    PSHNOTIFY n={{GetParent(page),0,code},param};
    SetWindowLongPtrW(page,DWLP_MSGRESULT,0);
    SendMessageW(page,WM_NOTIFY,0,(LPARAM)&n);
    return GetWindowLongPtrW(page,DWLP_MSGRESULT);
}
static BOOL select_page(Dialog *d,unsigned selected) {
    if (selected>=d->count) return FALSE;
    if (selected==d->active) return TRUE;
    HWND old=d->active<d->count?d->pages[d->active].window:NULL;
    HWND page=d->pages[selected].window;
    if (old && notify_page(old,PSN_KILLACTIVE,0)) goto veto;
    if (!d->pages[selected].initialized) {
        SendMessageW(page,WM_INITDIALOG,0,(LPARAM)d->pages[selected].page);
        d->pages[selected].initialized=TRUE;
    }
    if (notify_page(page,PSN_SETACTIVE,0)) goto veto;
    if (old) show_page(old,FALSE);
    d->active=selected;
    SendMessageW(d->tab,TCM_SETCURSEL,selected,0);
    return show_page(page,TRUE);
veto:
    if (old) SendMessageW(d->tab,TCM_SETCURSEL,d->active,0);
    return FALSE;
}
static BOOL sheet_notify(Dialog *d,UINT code,BOOL closing) {
    if (d->active>=d->count) return FALSE;
    HWND active=d->pages[d->active].window;
    if (notify_page(active,code==PSN_APPLY?PSN_KILLACTIVE:PSN_QUERYCANCEL,0)) return FALSE;
    for (unsigned i=0;i<d->count;i++) if (d->pages[i].initialized) {
        LONG_PTR result=notify_page(d->pages[i].window,code,closing);
        if (code==PSN_APPLY && result) {
            if (result==PSNRET_INVALID) select_page(d,i);
            return FALSE;
        }
        d->pages[i].dirty=FALSE;
    }
    if (d->apply) EnableWindow(d->apply,FALSE);
    return TRUE;
}
EXPORT BOOL WINAPI EndDialog(HWND h,INT_PTR result) {
    Dialog *d=dialog(h);
    if (!d) return FALSE;
    d->done=TRUE; d->result=result;
    if (d->modeless) { DestroyWindow(h); LocalFree(d); }
    return TRUE;
}
static LRESULT CALLBACK dialog_proc(HWND h,UINT msg,WPARAM w,LPARAM l) {
    if (msg==WM_CREATE) {
        SetWindowLongPtrW(h,GWLP_USERDATA,(LONG_PTR)((CREATESTRUCTW *)l)->lpCreateParams);
        return 0;
    }
    Dialog *d=dialog(h);
    if (!d) return 0;
    if (msg==WM_CLOSE || (msg==WM_KEYDOWN && w==VK_ESCAPE)) {
        if (d->modeless) { EndDialog(h,IDCANCEL); return 0; }
        if (d->sheet) { if (sheet_notify(d,PSN_RESET,TRUE)) EndDialog(h,IDCANCEL); }
        else if (!d->proc(h,WM_COMMAND,IDCANCEL,0)) EndDialog(h,IDCANCEL);
        return 0;
    }
    if (!d->sheet) return d->proc(h,msg,w,l);
    if (msg==PSM_CHANGED || msg==PSM_UNCHANGED) {
        BOOL dirty=FALSE;
        for (unsigned i=0;i<d->count;i++) {
            if (d->pages[i].window==(HWND)w && d->pages[i].initialized) d->pages[i].dirty=msg==PSM_CHANGED;
            dirty|=d->pages[i].dirty;
        }
        if (d->apply) EnableWindow(d->apply,dirty);
        return 0;
    }
    if (msg==PSM_GETTABCONTROL) return (LRESULT)d->tab;
    if (msg==PSM_GETCURRENTPAGEHWND) return d->active<d->count?(LRESULT)d->pages[d->active].window:0;
    if (msg==PSM_SETCURSEL && !l) return select_page(d,w);
    if (msg==PSM_APPLY) return sheet_notify(d,PSN_APPLY,FALSE);
    if (msg==WM_COMMAND && (LOWORD(w)==IDOK || LOWORD(w)==IDCANCEL || LOWORD(w)==ID_APPLY_NOW)) {
        BOOL close=LOWORD(w)!=ID_APPLY_NOW;
        if (sheet_notify(d,LOWORD(w)==IDCANCEL?PSN_RESET:PSN_APPLY,close) && close) EndDialog(h,LOWORD(w));
        return 0;
    }
    if (msg==WM_NOTIFY) {
        NMHDR *n=(NMHDR *)l;
        if (n && n->hwndFrom==d->tab && n->code==TCN_SELCHANGE) {
            LRESULT selected=SendMessageW(d->tab,TCM_GETCURSEL,0,0);
            if (selected>=0) select_page(d,selected);
            return 0;
        }
    }
    return 0;
}
EXPORT HWND WINAPI CreateDialogParamW(HINSTANCE module,LPCWSTR name,HWND owner,DLGPROC proc,LPARAM param) {
    int w,height;
    LPCWSTR title=NULL;
    if (!proc || !parse_template(module,name,NULL,0,&w,&height,&title)) return NULL;
    if (!dialog_atom) {
        WNDCLASSW wc={.lpfnWndProc=dialog_proc,.lpszClassName=L"#32770"};
        dialog_atom=RegisterClassW(&wc);
        if (!dialog_atom) return NULL;
    }
    Dialog *d=LocalAlloc(LPTR,sizeof(*d));
    if (!d) return NULL;
    d->proc=proc; d->modeless=TRUE;
    WCHAR caption[128]={0};
    if (IS_INTRESOURCE(title)) {
        if (LoadStringW(module,(UINT_PTR)title,caption,128)) title=caption;
        else title=L"";
    }
    /* DS_CONTROL pages (taskmgr's tab pages, notepad's edit page) are child
     * dialogs meant to be embedded in an owner, never shown as top-level
     * windows. Keep them in the owner's control stack so their controls are
     * clipped to it and hidden/shown with the tab. */
    if (owner && IsWindow(owner) && (template_style(module,name)&(WS_CHILD|DS_CONTROL))) {
        HWND page=create_page(owner,proc);
        if (!page) { LocalFree(d); return NULL; }
        if (!parse_template(module,name,page,0,NULL,NULL,NULL)) {
            destroy_page(page); LocalFree(d); return NULL;
        }
        proc(page,WM_INITDIALOG,0,param);
        /* A DS_CONTROL page starts hidden unless the template says otherwise;
         * the tab's selection decides which page is visible. */
        if (template_style(module,name)&WS_VISIBLE) show_page(page,TRUE);
        return page;
    }
    HWND h=CreateWindowExW(0,MAKEINTRESOURCEW(dialog_atom),title,
        WS_CAPTION|WS_SYSMENU|WS_POPUP|WS_VISIBLE,CW_USEDEFAULT,CW_USEDEFAULT,w,height+SF_TITLE_HEIGHT,
        owner,NULL,module,d);
    if (!h) { LocalFree(d); return NULL; }
    if (!parse_template(module,name,h,0,NULL,NULL,NULL)) {
        DestroyWindow(h); LocalFree(d); return NULL;
    }
    proc(h,WM_INITDIALOG,0,param);
    return h;
}
static INT_PTR run(HINSTANCE module,LPCWSTR name,HWND owner,DLGPROC proc,LPARAM param,const PROPSHEETHEADERW *sheet) {
    int w,height;
    LPCWSTR title=NULL;
    if (!proc || !parse_template(module,name,NULL,0,&w,&height,&title)) return -1;
    if (!dialog_atom) {
        WNDCLASSW wc={.lpfnWndProc=dialog_proc,.lpszClassName=L"#32770"};
        dialog_atom=RegisterClassW(&wc);
        if (!dialog_atom) return -1;
    }
    Dialog d={.proc=proc,.sheet=sheet!=NULL,.result=-1};
    WCHAR caption[128]={0};
    LPCWSTR window_title=title;
    if (IS_INTRESOURCE(title)) {
        if (LoadStringW(module,(UINT_PTR)title,caption,128)) window_title=caption;
        else window_title=L"";
    }
    if (sheet) {
        if (sheet->pszCaption && IS_INTRESOURCE(sheet->pszCaption)) {
            if (!LoadStringW(sheet->hInstance,(UINT_PTR)sheet->pszCaption,caption,128)) return -1;
            window_title=caption;
        } else if (sheet->pszCaption) window_title=sheet->pszCaption;
        d.count=sheet->nPages;
        d.active=d.count;
        const PROPSHEETPAGEW *page=sheet->ppsp;
        for (unsigned i=0;i<d.count;i++) {
            int cx,cy;
            if (page->dwSize<PROPSHEETPAGEW_V1_SIZE || !page->pfnDlgProc || (page->dwFlags&PSP_DLGINDIRECT) ||
                !parse_template(page->hInstance,page->pszTemplate,NULL,0,&cx,&cy,NULL)) return -1;
            w=max(w,cx); height=max(height,cy);
            d.pages[i].page=page;
            page=(const void *)((const BYTE *)page+page->dwSize);
        }
    }
    int top=sheet?36:0;
    HWND h=CreateWindowExW(0,MAKEINTRESOURCEW(dialog_atom),window_title,
        WS_CAPTION|WS_SYSMENU|WS_POPUP,CW_USEDEFAULT,CW_USEDEFAULT,w,height+top+(sheet?48:0)+SF_TITLE_HEIGHT,
        owner,NULL,module,&d);
    if (!h) {
        return -1;
    }
    if (sheet) {
        d.tab=create_control(h,0,"SYSTABCONTROL32",L"",TRUE,WS_CHILD|WS_VISIBLE,0,0,w,top);
        if (!d.tab) goto done;
        for (unsigned i=0;i<d.count;i++) {
            const PROPSHEETPAGEW *page=d.pages[i].page;
            d.pages[i].window=create_page(h,page->pfnDlgProc);
            if (!d.pages[i].window) goto done;
            LPCWSTR page_caption=NULL;
            if (!parse_template(page->hInstance,page->pszTemplate,d.pages[i].window,top,NULL,NULL,&page_caption)) goto done;
            if (page->dwFlags&PSP_USETITLE) page_caption=page->pszTitle;
            if (IS_INTRESOURCE(page_caption)) {
                if (!LoadStringW(page->hInstance,(UINT_PTR)page_caption,caption,128)) goto done;
                page_caption=caption;
            }
            TCITEMW item={.mask=TCIF_TEXT,.pszText=(WCHAR *)page_caption};
            if (SendMessageW(d.tab,TCM_INSERTITEMW,i,(LPARAM)&item)<0) goto done;
        }
        int right=w-104,y=top+height+6;
        if (!(sheet->dwFlags&PSH_NOAPPLYNOW)) {
            d.apply=create_control(h,ID_APPLY_NOW,"BUTTON",L"Apply",TRUE,WS_CHILD|WS_VISIBLE|WS_DISABLED,right,y,90,30);
            if (!d.apply) goto done;
            right-=98;
        }
        if (!create_control(h,IDOK,"BUTTON",L"OK",TRUE,WS_CHILD|WS_VISIBLE|BS_DEFPUSHBUTTON,right-98,y,90,30) ||
            !create_control(h,IDCANCEL,"BUTTON",L"Cancel",TRUE,WS_CHILD|WS_VISIBLE,right,y,90,30)) goto done;
        if ((sheet->dwFlags&PSH_USECALLBACK) && sheet->pfnCallback) sheet->pfnCallback(h,PSCB_INITIALIZED,0);
        if (!select_page(&d,sheet->nStartPage<d.count?sheet->nStartPage:0)) goto done;
    } else {
        if (!parse_template(module,name,h,0,NULL,NULL,NULL)) goto done;
        proc(h,WM_INITDIALOG,0,param);
    }
    if (!d.done) ShowWindow(h,SW_SHOW);
    while (!d.done) {
        MSG msg;
        int rc=GetMessageW(&msg,NULL,0,0);
        if (rc<=0) {
            if (!rc) PostQuitMessage(msg.wParam);
            break;
        }
        TranslateMessage(&msg); DispatchMessageW(&msg);
    }
done:
    for (unsigned i=0;i<d.count;i++) {
        HWND page=d.pages[i].window;
        if (d.pages[i].initialized) {
            SendMessageW(page,WM_DESTROY,0,0);
            SendMessageW(page,WM_NCDESTROY,0,0);
        }
        if (page) destroy_page(page);
    }
    DestroyWindow(h);
    return d.result;
}
EXPORT INT_PTR WINAPI DialogBoxParamW(HINSTANCE module,LPCWSTR name,HWND owner,DLGPROC proc,LPARAM param) {
    return run(module,name,owner,proc,param,NULL);
}
EXPORT INT_PTR WINAPI SfPropertySheetW(const PROPSHEETHEADERW *sheet) {
    if (!sheet || !(sheet->dwFlags&PSH_PROPSHEETPAGE) || !sheet->nPages || sheet->nPages>16 || !sheet->ppsp ||
        (sheet->dwFlags&PSH_MODELESS)) {
        SetLastError(ERROR_NOT_SUPPORTED); return -1;
    }
    const PROPSHEETPAGEW *p=sheet->ppsp;
    if (!p->pfnDlgProc || (p->dwFlags&PSP_DLGINDIRECT)) { SetLastError(ERROR_NOT_SUPPORTED); return -1; }
    return run(p->hInstance,p->pszTemplate,sheet->hwndParent,p->pfnDlgProc,(LPARAM)p,sheet);
}
EXPORT DWORD WINAPI MsgWaitForMultipleObjects(DWORD count,const HANDLE *handles,BOOL all,DWORD ms,DWORD mask) {
    if (count>=MAXIMUM_WAIT_OBJECTS || (count && (!handles || all))) {
        SetLastError(ERROR_NOT_SUPPORTED); return WAIT_FAILED;
    }
    DWORD start=GetTickCount();
    for (;;) {
        if (count) {
            DWORD rc=WaitForMultipleObjects(count,handles,FALSE,0);
            if (rc!=WAIT_TIMEOUT) return rc;
        }
        MSG msg;
        if (mask && PeekMessageW(&msg,NULL,0,0,PM_NOREMOVE)) return WAIT_OBJECT_0+count;
        DWORD elapsed=GetTickCount()-start;
        if (ms!=INFINITE && elapsed>=ms) return WAIT_TIMEOUT;
        Sleep(ms==INFINITE?10:min(10ul,ms-elapsed));
    }
}

EXPORT BOOL WINAPI SfOpenFileNameW(OPENFILENAMEW *ofn) {
    if (!ofn || !ofn->lpstrFile || !ofn->nMaxFile || (ofn->Flags&(OFN_ALLOWMULTISELECT|OFN_ENABLEHOOK))) {
        SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
    }
    char title[96]="Open";
    if (ofn->lpstrTitle && !WideCharToMultiByte(CP_UTF8,0,ofn->lpstrTitle,-1,title,sizeof(title),NULL,NULL)) return FALSE;
    SfControl c={.token=1,.kind=SF_FILE,.id=ofn->nFilterIndex};
    unsigned n=0;
    for (LPCWSTR p=ofn->lpstrFilter;p && *p;) {
        unsigned len=lstrlenW(p)+1;
        if (len>=SF_CONTROL_TEXT-n) break;
        lstrcpyW((WCHAR *)c.text+n,p); p+=len; n+=len;
    }
    int bounds[]={-1,-1,700,460};
    HWND h=NtUserCreateWindowEx(title,bounds);
    BOOL ok=FALSE;
    if (!h) return FALSE;
    if (SfWindowControl(h,SF_CONTROL_SET,&c,page_window(ofn->hwndOwner)) && NtUserShowWindow(h,SW_SHOW)) {
        SfMessage m;
        for (;;) {
            int rc=SfWindowMessage(h,&m,1);
            if (rc<0 || (rc && m.msg==WM_CLOSE)) break;
            if (!rc || m.msg!=WM_COMMAND) { Sleep(10); continue; }
            if (m.key!=IDOK || !SfWindowControl(h,SF_CONTROL_GET,&c,NULL)) break;
            LPCWSTR path=(WCHAR *)c.text;
            if ((DWORD)lstrlenW(path)>=ofn->nMaxFile || GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES) break;
            lstrcpyW(ofn->lpstrFile,path);
            ofn->nFileOffset=ofn->nFileExtension=0;
            for (unsigned i=0;path[i];i++) {
                if (path[i]=='\\' || path[i]=='/') { ofn->nFileOffset=i+1; ofn->nFileExtension=0; }
                else if (path[i]=='.') ofn->nFileExtension=i+1;
            }
            if (ofn->lpstrFileTitle && ofn->nMaxFileTitle) lstrcpynW(ofn->lpstrFileTitle,path+ofn->nFileOffset,ofn->nMaxFileTitle);
            ok=TRUE; break;
        }
    }
    NtUserDestroyWindow(h); return ok;
}
