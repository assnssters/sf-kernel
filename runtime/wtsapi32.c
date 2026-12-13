#include <windows.h>
#include <wtsapi32.h>
#define EXPORT __declspec(dllexport)
EXPORT void WINAPI WTSFreeMemory(PVOID p) { LocalFree(p); }
EXPORT BOOL WINAPI WTSEnumerateSessionsW(HANDLE server,DWORD reserved,DWORD version,PWTS_SESSION_INFOW *out,DWORD *count) {
    if (server || reserved || version!=1 || !out || !count) return FALSE;
    DWORD id;
    if (!ProcessIdToSessionId(GetCurrentProcessId(),&id)) return FALSE;
    WTS_SESSION_INFOW *s=LocalAlloc(0,sizeof(*s)+16);
    if (!s) return FALSE;
    *s=(WTS_SESSION_INFOW){id,(LPWSTR)(s+1),WTSActive}; lstrcpyW(s->pWinStationName,L"Console");
    *out=s; *count=1; return TRUE;
}
EXPORT BOOL WINAPI WTSQuerySessionInformationW(HANDLE server,DWORD id,WTS_INFO_CLASS cls,LPWSTR *out,DWORD *bytes) {
    DWORD current;
    if (server || !out || !bytes || !ProcessIdToSessionId(GetCurrentProcessId(),&current) ||
        (id!=WTS_CURRENT_SESSION && id!=current)) return FALSE;
    LPCWSTR text=cls==WTSUserName?L"root":cls==WTSDomainName?L"SF":cls==WTSWinStationName?L"Console":NULL;
    if (!text && cls!=WTSSessionId && cls!=WTSConnectState) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    *bytes=text?2*(lstrlenW(text)+1):4;
    *out=LocalAlloc(0,*bytes); if (!*out) return FALSE;
    if (text) lstrcpyW(*out,text); else *(DWORD *)*out=cls==WTSSessionId?current:WTSActive;
    return TRUE;
}
EXPORT BOOL WINAPI WTSQueryUserToken(ULONG id,PHANDLE token) {
    (void)id; (void)token; SetLastError(ERROR_ACCESS_DENIED); return FALSE;
}
