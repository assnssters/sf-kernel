#define _SHELL32_
#include <windows.h>

BOOL WINAPI IsUserAnAdmin(void) { return FALSE; }
HINSTANCE WINAPI ShellExecuteW(HWND owner,LPCWSTR verb,LPCWSTR file,LPCWSTR args,LPCWSTR dir,INT show) {
    (void)owner;
    if (!file || (verb && CompareStringOrdinal(verb,-1,L"open",-1,TRUE)!=CSTR_EQUAL))
        return (HINSTANCE)SE_ERR_NOASSOC;
    DWORD size=lstrlenW(file)+lstrlenW(args)+4;
    WCHAR *line=LocalAlloc(0,size*2);
    if (!line) return (HINSTANCE)SE_ERR_OOM;
    WCHAR *p=line;
    *p++='"';
    for (LPCWSTR q=file;*q;q++) *p++=*q;
    *p++='"';
    if (args) { *p++=' '; while (*args) *p++=*args++; }
    *p=0;
    STARTUPINFOW si={.cb=sizeof(si),.dwFlags=STARTF_USESHOWWINDOW,.wShowWindow=show};
    PROCESS_INFORMATION pi;
    BOOL ok=CreateProcessW(file,line,NULL,NULL,FALSE,0,NULL,dir,&si,&pi);
    LocalFree(line);
    if (!ok) return (HINSTANCE)SE_ERR_FNF;
    CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
    return (HINSTANCE)33;
}
