#define _SHELL32_
#include <windows.h>
#include <winternl.h>
#include <shlobj.h>
#include <shellapi.h>
NTSYSAPI NTSTATUS NTAPI RtlGetVersion(PRTL_OSVERSIONINFOW);

BOOL WINAPI Shell_NotifyIconW(DWORD message,PNOTIFYICONDATAW data) {
    if (!data || (message!=NIM_ADD && message!=NIM_MODIFY && message!=NIM_DELETE &&
                  message!=NIM_SETFOCUS && message!=NIM_SETVERSION)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

INT WINAPI ShellAboutW(HWND owner,LPCWSTR name,LPCWSTR extra,HICON icon) {
    (void)icon;
    RTL_OSVERSIONINFOW info={.dwOSVersionInfoSize=sizeof(info)};
    if (!name || RtlGetVersion(&info)) return 0;
    WCHAR text[512],title[96];
    if (lstrlenW(name)>80 || lstrlenW(extra)>320) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return 0; }
    wsprintfW(title,L"About %s",name);
    wsprintfW(text,L"%s\nSF Kernel\nWindows API %u.%u (build %u)\n%s",name,
              info.dwMajorVersion,info.dwMinorVersion,info.dwBuildNumber,extra?extra:L"");
    return MessageBoxW(owner,text,title,MB_OK|MB_ICONINFORMATION);
}
INT WINAPI ShellAboutA(HWND owner,LPCSTR name,LPCSTR extra,HICON icon) {
    WCHAR app[96],text[321];
    if (!MultiByteToWideChar(CP_ACP,0,name,-1,app,96) ||
        (extra && !MultiByteToWideChar(CP_ACP,0,extra,-1,text,321))) return 0;
    return ShellAboutW(owner,app,extra?text:NULL,icon);
}

BOOL WINAPI IsUserAnAdmin(void) { return FALSE; }
BOOL WINAPI SHGetSpecialFolderPathW(HWND owner,LPWSTR path,int csidl,BOOL create) {
    (void)owner; (void)create;
    const WCHAR *value;
    switch (csidl&~CSIDL_FLAG_MASK) {
    case CSIDL_APPDATA: value=L"C:\\Users\\root\\AppData\\Roaming"; break;
    case CSIDL_LOCAL_APPDATA: value=L"C:\\Users\\root\\AppData\\Local"; break;
    case CSIDL_COOKIES: value=L"C:\\Users\\root\\AppData\\Local\\Microsoft\\Windows\\INetCookies"; break;
    case CSIDL_HISTORY: value=L"C:\\Users\\root\\AppData\\Local\\Microsoft\\Windows\\History"; break;
    case CSIDL_INTERNET_CACHE: value=L"C:\\Users\\root\\AppData\\Local\\Microsoft\\Windows\\INetCache"; break;
    case CSIDL_PERSONAL: value=L"C:\\Users\\root\\Documents"; break;
    case CSIDL_DESKTOPDIRECTORY: value=L"C:\\Users\\root\\Desktop"; break;
    default: SetLastError(ERROR_PATH_NOT_FOUND); return FALSE;
    }
    if (!path) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (lstrlenW(value)>=MAX_PATH) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    lstrcpyW(path,value); return TRUE;
}
HINSTANCE WINAPI FindExecutableW(LPCWSTR file,LPCWSTR directory,LPWSTR result) {
    (void)directory;
    DWORD type;
    if (!file || !result || !GetBinaryTypeW(file,&type)) {
        SetLastError(ERROR_NO_ASSOCIATION); return (HINSTANCE)SE_ERR_NOASSOC;
    }
    if (lstrlenW(file)>=MAX_PATH) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return (HINSTANCE)SE_ERR_ACCESSDENIED; }
    lstrcpyW(result,file);
    return (HINSTANCE)33;
}
DWORD_PTR WINAPI SHGetFileInfoW(LPCWSTR path,DWORD attributes,SHFILEINFOW *info,UINT size,UINT flags) {
    (void)attributes;
    if ((flags&SHGFI_EXETYPE) && path) {
        DWORD type;
        return GetBinaryTypeW(path,&type)?0x4550:0;
    }
    if (!info || size<sizeof(*info) || (flags&~SHGFI_USEFILEATTRIBUTES)) {
        SetLastError(ERROR_INVALID_PARAMETER); return 0;
    }
    ZeroMemory(info,sizeof(*info));
    if (!path || GetFileAttributesW(path)==INVALID_FILE_ATTRIBUTES) return 0;
    return 1;
}
int WINAPI SHFileOperationW(LPSHFILEOPSTRUCTW op) {
    if (!op || !op->pFrom) { SetLastError(ERROR_INVALID_PARAMETER); return ERROR_INVALID_PARAMETER; }
    op->fAnyOperationsAborted=FALSE;
    for (LPCWSTR src=op->pFrom;*src;src+=lstrlenW(src)+1) {
        BOOL ok=FALSE;
        switch (op->wFunc) {
        case FO_DELETE: {
            DWORD attr=GetFileAttributesW(src);
            if (attr!=INVALID_FILE_ATTRIBUTES)
                ok=attr&FILE_ATTRIBUTE_DIRECTORY?RemoveDirectoryW(src):DeleteFileW(src);
            break;
        }
        case FO_MOVE: case FO_RENAME:
            ok=op->pTo && MoveFileW(src,op->pTo); break;
        case FO_COPY:
            ok=op->pTo && CopyFileW(src,op->pTo,TRUE); break;
        default:
            SetLastError(ERROR_NOT_SUPPORTED); op->fAnyOperationsAborted=TRUE; return ERROR_NOT_SUPPORTED;
        }
        if (!ok) { DWORD error=GetLastError(); op->fAnyOperationsAborted=TRUE; return error?error:ERROR_GEN_FAILURE; }
        if (op->wFunc==FO_MOVE || op->wFunc==FO_RENAME || op->wFunc==FO_COPY) break;
    }
    return 0;
}
static HINSTANCE execute(LPCWSTR verb,LPCWSTR file,LPCWSTR args,LPCWSTR dir,INT show,HANDLE *process) {
    BOOL cpl=verb && CompareStringOrdinal(verb,-1,L"cplopen",-1,TRUE)==CSTR_EQUAL;
    if (!file || !*file || (!cpl && verb && *verb && CompareStringOrdinal(verb,-1,L"open",-1,TRUE)!=CSTR_EQUAL))
        return (HINSTANCE)SE_ERR_NOASSOC;
    LPCWSTR program=cpl?L"C:\\Apps\\control.exe":file;
    DWORD size=lstrlenW(file)+lstrlenW(args)+lstrlenW(program)+8;
    WCHAR *line=LocalAlloc(0,size*2);
    if (!line) return (HINSTANCE)SE_ERR_OOM;
    WCHAR *p=line;
    if (cpl) { lstrcpyW(p,program); p+=lstrlenW(program); *p++=' '; }
    *p++='"';
    for (LPCWSTR q=file;*q;q++) *p++=*q;
    *p++='"';
    if (args) { *p++=' '; while (*args) *p++=*args++; }
    *p=0;
    STARTUPINFOW si={.cb=sizeof(si),.dwFlags=STARTF_USESHOWWINDOW,.wShowWindow=show};
    PROCESS_INFORMATION pi;
    BOOL ok=CreateProcessW(program,line,NULL,NULL,FALSE,0,NULL,dir,&si,&pi);
    LocalFree(line);
    if (!ok) return (HINSTANCE)SE_ERR_FNF;
    CloseHandle(pi.hThread);
    if (process) *process=pi.hProcess;
    else CloseHandle(pi.hProcess);
    return (HINSTANCE)33;
}
HINSTANCE WINAPI ShellExecuteW(HWND owner,LPCWSTR verb,LPCWSTR file,LPCWSTR args,LPCWSTR dir,INT show) {
    (void)owner;
    return execute(verb,file,args,dir,show,NULL);
}
BOOL WINAPI ShellExecuteExW(SHELLEXECUTEINFOW *info) {
    if (!info || info->cbSize!=sizeof(*info)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    info->hProcess=NULL;
    info->hInstApp=execute(info->lpVerb,info->lpFile,info->lpParameters,info->lpDirectory,info->nShow,
                           info->fMask&SEE_MASK_NOCLOSEPROCESS?&info->hProcess:NULL);
    return (UINT_PTR)info->hInstApp>32;
}
typedef struct { int index; UINT count,used,capacity; HICON *large,*small; } Icons;
static BOOL CALLBACK group(HMODULE module,LPCWSTR type,LPWSTR name,LONG_PTR param) {
    (void)type;
    Icons *icons=(Icons *)param;
    int index=icons->count++;
    if (index<icons->index || icons->used==icons->capacity) return TRUE;
    HICON large=NULL,small=NULL;
    if (icons->large) large=LoadImageW(module,name,IMAGE_ICON,32,32,0);
    if (icons->small) small=LoadImageW(module,name,IMAGE_ICON,16,16,0);
    if (large || small) {
        if (icons->large) icons->large[icons->used]=large;
        if (icons->small) icons->small[icons->used]=small;
        icons->used++;
    }
    return TRUE;
}
UINT WINAPI ExtractIconExW(LPCWSTR file,int index,HICON *large,HICON *small,UINT count) {
    /* Inspect resources without running an arbitrary DLL's entry point. */
    HMODULE module=GetModuleHandleW(file);
    if (!module || !file || index==INT_MIN) return 0;
    Icons icons={.index=index,.capacity=count,.large=large,.small=small};
    if (index<0 && (large || small)) group(module,NULL,MAKEINTRESOURCEW(-index),(LONG_PTR)&icons);
    else EnumResourceNamesW(module,MAKEINTRESOURCEW(14),group,(LONG_PTR)&icons);
    return index==-1 && !large && !small?icons.count:icons.used;
}
