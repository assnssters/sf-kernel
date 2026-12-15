#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
/* MinGW declares the WinINet entry points dllimport unconditionally. */
#define InternetSetOptionW imported_InternetSetOptionW
#define InternetQueryOptionW imported_InternetQueryOptionW
#include <wininet.h>
#undef InternetSetOptionW
#undef InternetQueryOptionW
#define EXPORT __declspec(dllexport)

static const WCHAR settings[]=L"Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings";
static const WCHAR *option_name(DWORD option) {
    switch (option) {
    case INTERNET_PER_CONN_PROXY_SERVER: return L"ProxyServer";
    case INTERNET_PER_CONN_PROXY_BYPASS: return L"ProxyOverride";
    case INTERNET_PER_CONN_AUTOCONFIG_URL: return L"AutoConfigURL";
    default: return NULL;
    }
}
static BOOL fail(DWORD error) { SetLastError(error); return FALSE; }
static BOOL validate(INTERNET_PER_CONN_OPTION_LISTW *list,DWORD bytes,BOOL write) {
    if (!list || bytes<sizeof(*list) || list->dwSize!=sizeof(*list) || (list->dwOptionCount && !list->pOptions))
        return fail(ERROR_INVALID_PARAMETER);
    if (list->pszConnection && *list->pszConnection) return fail(ERROR_NOT_SUPPORTED);
    for (DWORD i=0;i<list->dwOptionCount;i++) {
        INTERNET_PER_CONN_OPTIONW *o=list->pOptions+i;
        if (o->dwOption==INTERNET_PER_CONN_FLAGS || o->dwOption==INTERNET_PER_CONN_FLAGS_UI) {
            if (!write || !(o->Value.dwValue&~(PROXY_TYPE_DIRECT|PROXY_TYPE_PROXY|PROXY_TYPE_AUTO_PROXY_URL|PROXY_TYPE_AUTO_DETECT))) continue;
        } else if (option_name(o->dwOption)) {
            if (!write || !o->Value.pszValue || lstrlenW(o->Value.pszValue)<128) continue;
        }
        list->dwOptionError=i;
        return fail(ERROR_INVALID_PARAMETER);
    }
    return TRUE;
}
static DWORD flag(HKEY key,LPCWSTR name,DWORD bit) {
    DWORD value,bytes=sizeof(value);
    return key && !RegGetValueW(key,NULL,name,RRF_RT_REG_DWORD,NULL,&value,&bytes) && value?bit:0;
}
EXPORT BOOL WINAPI InternetQueryOptionW(HINTERNET h,DWORD option,void *buffer,DWORD *size) {
    INTERNET_PER_CONN_OPTION_LISTW *list=buffer;
    if (h || option!=INTERNET_OPTION_PER_CONNECTION_OPTION) return fail(ERROR_INTERNET_INVALID_OPTION);
    if (!size) return fail(ERROR_INVALID_PARAMETER);
    if (!buffer || *size<sizeof(*list)) { *size=sizeof(*list); return fail(ERROR_INSUFFICIENT_BUFFER); }
    if (!validate(list,*size,FALSE)) return FALSE;
    *size=sizeof(*list);
    HKEY key=NULL;
    LONG rc=RegOpenKeyExW(HKEY_CURRENT_USER,settings,0,KEY_QUERY_VALUE,&key);
    if (rc && rc!=ERROR_FILE_NOT_FOUND) return fail(rc);
    DWORD flags=flag(key,L"ProxyEnable",PROXY_TYPE_PROXY)|flag(key,L"AutoDetect",PROXY_TYPE_AUTO_DETECT)|
                flag(key,L"AutoConfigEnable",PROXY_TYPE_AUTO_PROXY_URL);
    if (!(flags&PROXY_TYPE_PROXY)) flags|=PROXY_TYPE_DIRECT;
    for (DWORD i=0;i<list->dwOptionCount;i++) {
        INTERNET_PER_CONN_OPTIONW *o=list->pOptions+i;
        LPCWSTR name=option_name(o->dwOption);
        if (!name) { o->Value.dwValue=flags; continue; }
        o->Value.pszValue=NULL;
        if (!key) continue;
        WCHAR value[129]; DWORD n=sizeof(value);
        rc=RegGetValueW(key,NULL,name,RRF_RT_REG_SZ,NULL,value,&n);
        if (rc==ERROR_FILE_NOT_FOUND || (!rc && !*value)) continue;
        if (!rc && !(o->Value.pszValue=GlobalAlloc(GMEM_FIXED,n))) rc=ERROR_OUTOFMEMORY;
        if (rc) {
            list->dwOptionError=i;
            while (i) {
                o=list->pOptions+--i;
                if (option_name(o->dwOption)) { GlobalFree(o->Value.pszValue); o->Value.pszValue=NULL; }
            }
            RegCloseKey(key);
            return fail(rc);
        }
        lstrcpyW(o->Value.pszValue,value);
    }
    if (key) RegCloseKey(key);
    return TRUE;
}
EXPORT BOOL WINAPI InternetSetOptionW(HINTERNET h,DWORD option,void *buffer,DWORD size) {
    if (!h && (option==INTERNET_OPTION_SETTINGS_CHANGED || option==INTERNET_OPTION_REFRESH)) return TRUE;
    if (h || option!=INTERNET_OPTION_PER_CONNECTION_OPTION) return fail(ERROR_INTERNET_INVALID_OPTION);
    INTERNET_PER_CONN_OPTION_LISTW *list=buffer;
    if (!validate(list,size,TRUE)) return FALSE;
    HKEY key;
    LONG rc=RegCreateKeyExW(HKEY_CURRENT_USER,settings,0,NULL,0,KEY_SET_VALUE,NULL,&key,NULL);
    if (rc) return fail(rc);
    for (DWORD i=0;i<list->dwOptionCount;i++) {
        INTERNET_PER_CONN_OPTIONW *o=list->pOptions+i;
        LPCWSTR name=option_name(o->dwOption);
        if (name) {
            LPCWSTR value=o->Value.pszValue?o->Value.pszValue:L"";
            rc=RegSetValueExW(key,name,0,REG_SZ,(const BYTE *)value,(lstrlenW(value)+1)*sizeof(WCHAR));
        } else {
            static const struct { LPCWSTR name; DWORD mask; } bits[]={
                {L"ProxyEnable",PROXY_TYPE_PROXY},{L"AutoDetect",PROXY_TYPE_AUTO_DETECT},
                {L"AutoConfigEnable",PROXY_TYPE_AUTO_PROXY_URL}};
            for (unsigned j=0;!rc && j<ARRAYSIZE(bits);j++) {
                DWORD enabled=!!(o->Value.dwValue&bits[j].mask);
                rc=RegSetValueExW(key,bits[j].name,0,REG_DWORD,(BYTE *)&enabled,sizeof(enabled));
            }
        }
        if (rc) { list->dwOptionError=i; break; }
    }
    RegCloseKey(key);
    return !rc || fail(rc);
}
EXPORT BOOL WINAPI FreeUrlCacheSpaceW(LPCWSTR path,DWORD size,DWORD flags) {
    (void)path; (void)size;
    if (flags) return fail(ERROR_INVALID_PARAMETER);
    SetLastError(ERROR_SUCCESS);
    return TRUE;
}
