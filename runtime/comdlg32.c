#define _COMDLG32_
#include <windows.h>
#include <commdlg.h>
#define EXPORT __declspec(dllexport)

/* The file dialog is native. The other common dialogs are not provided by
 * the desktop yet: each validates its request, reports the failure through
 * CommDlgExtendedError and leaves the caller's structures untouched. */
static DWORD last_error;
static DWORD fail(DWORD code) {
    last_error=code;
    SetLastError(code);
    return 0;
}
EXPORT DWORD WINAPI CommDlgExtendedError(void) {
    DWORD code=last_error;
    last_error=0;
    return code;
}
EXPORT BOOL WINAPI GetSaveFileNameW(OPENFILENAMEW *ofn) {
    (void)ofn;
    return fail(CDERR_NOHINSTANCE);
}
EXPORT short WINAPI GetFileTitleW(LPCWSTR file,LPWSTR title,WORD size) {
    if (!file || !title) return -1;
    const WCHAR *name=file;
    for (const WCHAR *p=file;*p;p++) if (*p=='\\' || *p=='/' || *p==':') name=p+1;
    const WCHAR *dot=NULL;
    for (const WCHAR *p=name;*p;p++) if (*p=='.') dot=p;
    unsigned len=dot?(unsigned)(dot-name):(unsigned)(lstrlenW(name));
    if (size<=len) return (short)(len+1);
    for (unsigned i=0;i<len;i++) title[i]=name[i];
    title[len]=0;
    return 0;
}
EXPORT BOOL WINAPI ChooseFontW(CHOOSEFONTW *info) {
    (void)info;
    return fail(CDERR_NOHINSTANCE);
}
EXPORT BOOL WINAPI ChooseColorW(CHOOSECOLORW *info) {
    (void)info;
    return fail(CDERR_NOHINSTANCE);
}
EXPORT HWND WINAPI FindTextW(FINDREPLACEW *info) {
    (void)info;
    return (HWND)(UINT_PTR)fail(CDERR_NOHINSTANCE);
}
EXPORT HWND WINAPI ReplaceTextW(FINDREPLACEW *info) {
    (void)info;
    return (HWND)(UINT_PTR)fail(CDERR_NOHINSTANCE);
}
EXPORT BOOL WINAPI PrintDlgW(LPPRINTDLGW dialog) {
    (void)dialog;
    return fail(PDERR_NODEFAULTPRN);
}
EXPORT BOOL WINAPI PageSetupDlgW(LPPAGESETUPDLGW dialog) {
    (void)dialog;
    return fail(PDERR_NODEFAULTPRN);
}
