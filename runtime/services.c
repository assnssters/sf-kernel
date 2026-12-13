#define _ADVAPI32_
#include <windows.h>
#define EXPORT __declspec(dllexport)
__declspec(dllimport) LONG SfRandom(void *,SIZE_T);
EXPORT BOOLEAN WINAPI SystemFunction036(PVOID p,ULONG n) { return !SfRandom(p,n); }
static BOOL denied(void) { SetLastError(ERROR_ACCESS_DENIED); return FALSE; }

/* Single-process service hosts are launched with SF_SERVICE set to their
 * registered service name. Console launches retain the normal SCM error. */
static SERVICE_STATUS status;
static LPHANDLER_FUNCTION_EX handler;
static void *context;
static WCHAR name[128];
static BOOL running;
static BOOL WINAPI signal_service(DWORD code) {
    if (!handler || (code!=CTRL_C_EVENT && code!=CTRL_BREAK_EVENT && code!=CTRL_CLOSE_EVENT)) return FALSE;
    return handler(SERVICE_CONTROL_STOP,0,NULL,context)==NO_ERROR;
}
EXPORT BOOL WINAPI StartServiceCtrlDispatcherW(const SERVICE_TABLE_ENTRYW *table) {
    if (running) { SetLastError(ERROR_SERVICE_ALREADY_RUNNING); return FALSE; }
    DWORD n=GetEnvironmentVariableW(L"SF_SERVICE",name,128);
    if (!n || n>=128) { SetLastError(ERROR_FAILED_SERVICE_CONTROLLER_CONNECT); return FALSE; }
    for (;table && table->lpServiceProc;table++) {
        if (table->lpServiceName && *table->lpServiceName && CompareStringOrdinal(name,-1,table->lpServiceName,-1,TRUE)!=CSTR_EQUAL) continue;
        running=TRUE;
        LPWSTR args[]={name,NULL};
        table->lpServiceProc(1,args);
        if (handler) SetConsoleCtrlHandler(signal_service,FALSE);
        handler=NULL; running=FALSE; return TRUE;
    }
    SetLastError(ERROR_SERVICE_NOT_IN_EXE); return FALSE;
}
EXPORT SERVICE_STATUS_HANDLE WINAPI RegisterServiceCtrlHandlerExW(LPCWSTR service,LPHANDLER_FUNCTION_EX fn,LPVOID arg) {
    if (!running || !fn || CompareStringOrdinal(name,-1,service,-1,TRUE)!=CSTR_EQUAL) {
        SetLastError(ERROR_SERVICE_DOES_NOT_EXIST); return NULL;
    }
    if (!SetConsoleCtrlHandler(signal_service,TRUE)) return NULL;
    handler=fn; context=arg; return (SERVICE_STATUS_HANDLE)&status;
}
EXPORT BOOL WINAPI SetServiceStatus(SERVICE_STATUS_HANDLE h,LPSERVICE_STATUS data) {
    if (!running || h!=(SERVICE_STATUS_HANDLE)&status || !data || !data->dwCurrentState || data->dwCurrentState>SERVICE_PAUSED) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    status=*data; return TRUE;
}
EXPORT BOOL WINAPI GetUserNameW(LPWSTR out,LPDWORD size) {
    if (!size) return FALSE;
    DWORD cap=*size; *size=5;
    if (!out || cap<5) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    lstrcpyW(out,L"root"); return TRUE;
}
EXPORT BOOL WINAPI IsValidSid(PSID sid) {
    SID *s=sid;
    return s && s->Revision==SID_REVISION && s->SubAuthorityCount<=SID_MAX_SUB_AUTHORITIES;
}
EXPORT DWORD WINAPI GetLengthSid(PSID sid) { return IsValidSid(sid)?8+4*((SID *)sid)->SubAuthorityCount:0; }
EXPORT BOOL WINAPI CopySid(DWORD n,PSID dst,PSID src) {
    DWORD size=GetLengthSid(src);
    if (!size || !dst || n<size) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    for (DWORD i=0;i<size;i++) ((BYTE *)dst)[i]=((BYTE *)src)[i];
    return TRUE;
}
EXPORT BOOL WINAPI IsWellKnownSid(PSID sid,WELL_KNOWN_SID_TYPE type) {
    SID *s=sid;
    if (!IsValidSid(sid) || !s->SubAuthorityCount) return FALSE;
    for (int i=0;i<5;i++) if (s->IdentifierAuthority.Value[i]) return FALSE;
    if (type==WinWorldSid) return s->IdentifierAuthority.Value[5]==1 && s->SubAuthorityCount==1 && !s->SubAuthority[0];
    if (s->IdentifierAuthority.Value[5]!=5 || s->SubAuthorityCount!=1) return FALSE;
    return (type==WinLocalSystemSid && s->SubAuthority[0]==18) || (type==WinAuthenticatedUserSid && s->SubAuthority[0]==11);
}
/* Only query handles for the current identity. No impersonation. */
static SID account={SID_REVISION,1,{SECURITY_NT_AUTHORITY},{1000}};
EXPORT BOOL WINAPI OpenProcessToken(HANDLE process,DWORD access,PHANDLE token) {
    if (!token || GetProcessId(process)!=GetCurrentProcessId() || (access&~TOKEN_QUERY)) return denied();
    *token=CreateEventW(NULL,FALSE,FALSE,NULL); return !!*token;
}
EXPORT BOOL WINAPI GetTokenInformation(HANDLE h,TOKEN_INFORMATION_CLASS cls,LPVOID data,DWORD n,PDWORD need) {
    DWORD flags;
    if (!need || !GetHandleInformation(h,&flags)) return FALSE;
    if (cls==TokenUser) *need=sizeof(TOKEN_USER)+sizeof(account);
    else if (cls==TokenElevation || cls==TokenType || cls==TokenSessionId) *need=4;
    else { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    if (!data || n<*need) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    if (cls==TokenUser) {
        TOKEN_USER *user=data; user->User.Sid=user+1; user->User.Attributes=0;
        return CopySid(sizeof(account),user+1,&account);
    }
    if (cls==TokenSessionId) return ProcessIdToSessionId(GetCurrentProcessId(),data);
    *(DWORD *)data=cls==TokenType?TokenPrimary:0; return TRUE;
}
EXPORT BOOL WINAPI LookupAccountSidW(LPCWSTR system,PSID sid,LPWSTR user,LPDWORD nu,LPWSTR domain,LPDWORD nd,PSID_NAME_USE use) {
    if (system || !nu || !nd || !use || !IsValidSid(sid) || ((SID *)sid)->SubAuthorityCount!=1 || ((SID *)sid)->SubAuthority[0]!=1000) {
        SetLastError(ERROR_NONE_MAPPED); return FALSE;
    }
    if (!user || !domain || *nu<5 || *nd<3) { *nu=5; *nd=3; SetLastError(ERROR_INSUFFICIENT_BUFFER); return FALSE; }
    *nu=4; *nd=2; *use=SidTypeUser; lstrcpyW(user,L"root"); lstrcpyW(domain,L"SF"); return TRUE;
}
EXPORT BOOL WINAPI AdjustTokenPrivileges(HANDLE h,BOOL all,PTOKEN_PRIVILEGES p,DWORD n,PTOKEN_PRIVILEGES prev,PDWORD used) {
    (void)h; (void)all; (void)p; (void)n; (void)prev; (void)used; return denied();
}
EXPORT BOOL WINAPI LookupPrivilegeValueW(LPCWSTR host,LPCWSTR key,PLUID id) {
    (void)host; (void)key; (void)id; SetLastError(ERROR_NO_SUCH_PRIVILEGE); return FALSE;
}
EXPORT BOOL WINAPI DuplicateTokenEx(HANDLE h,DWORD access,LPSECURITY_ATTRIBUTES sa,SECURITY_IMPERSONATION_LEVEL level,TOKEN_TYPE type,PHANDLE out) {
    (void)h; (void)access; (void)sa; (void)level; (void)type; (void)out; return denied();
}
EXPORT BOOL WINAPI CreateProcessAsUserW(HANDLE h,LPCWSTR app,LPWSTR cmd,LPSECURITY_ATTRIBUTES p,LPSECURITY_ATTRIBUTES t,
        BOOL inherit,DWORD flags,LPVOID env,LPCWSTR dir,LPSTARTUPINFOW si,LPPROCESS_INFORMATION pi) {
    if (h) return denied();
    return CreateProcessW(app,cmd,p,t,inherit,flags,env,dir,si,pi);
}
EXPORT BOOL WINAPI CreateProcessWithTokenW(HANDLE h,DWORD logon,LPCWSTR app,LPWSTR cmd,DWORD flags,LPVOID env,
        LPCWSTR dir,LPSTARTUPINFOW si,LPPROCESS_INFORMATION pi) {
    (void)h; (void)logon; (void)app; (void)cmd; (void)flags; (void)env; (void)dir; (void)si; (void)pi;
    return denied();
}
