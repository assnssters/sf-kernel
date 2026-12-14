#define _ADVAPI32_
#include <windows.h>
#include <winternl.h>

#define EXPORT __declspec(dllexport)
NTSYSAPI NTSTATUS NTAPI NtCreateKey(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,ULONG,PUNICODE_STRING,ULONG,PULONG);
NTSYSAPI NTSTATUS NTAPI NtOpenKey(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES);
NTSYSAPI NTSTATUS NTAPI NtSetValueKey(HANDLE,PUNICODE_STRING,ULONG,ULONG,PVOID,ULONG);
NTSYSAPI NTSTATUS NTAPI NtQueryValueKey(HANDLE,PUNICODE_STRING,ULONG,PVOID,ULONG,PULONG);

static LONG error(NTSTATUS rc) {
    switch ((ULONG)rc) {
    case 0: return ERROR_SUCCESS;
    case 0xc0000008: return ERROR_INVALID_HANDLE;
    case 0xc0000034: return ERROR_FILE_NOT_FOUND;
    case 0xc0000017: return ERROR_NOT_ENOUGH_MEMORY;
    case 0xc0000023: return ERROR_MORE_DATA;
    case 0xc000000d: return ERROR_INVALID_PARAMETER;
    default: return ERROR_ACCESS_DENIED;
    }
}
static const WCHAR *prefix(HKEY key) {
    if (key==HKEY_CURRENT_USER) return L"\\Registry\\User\\Current";
    if (key==HKEY_LOCAL_MACHINE) return L"\\Registry\\Machine";
    if (key==HKEY_USERS) return L"\\Registry\\User";
    return NULL;
}
static LONG open_key(HKEY parent,LPCWSTR name,REGSAM access,PHKEY out,BOOL create,LPDWORD disposition) {
    if (!out || !parent) return ERROR_INVALID_PARAMETER;
    const WCHAR *base=prefix(parent);
    WCHAR path[192]; unsigned n=0;
    if (base) {
        while (*base) path[n++]=*base++;
        path[n++]='\\'; parent=NULL;
    }
    if (name) while (*name) {
        if (n>=191) return ERROR_FILENAME_EXCED_RANGE;
        path[n++]=*name++;
    }
    path[n]=0;
    UNICODE_STRING key; RtlInitUnicodeString(&key,path);
    OBJECT_ATTRIBUTES attr;
    InitializeObjectAttributes(&attr,&key,OBJ_CASE_INSENSITIVE,parent,NULL);
    HANDLE h;
    LONG rc=error(create?NtCreateKey(&h,access,&attr,0,NULL,0,disposition):NtOpenKey(&h,access,&attr));
    if (!rc) *out=h;
    return rc;
}
EXPORT LONG WINAPI RegOpenKeyExW(HKEY key,LPCWSTR path,DWORD opts,REGSAM access,PHKEY out) {
    return opts?ERROR_NOT_SUPPORTED:open_key(key,path,access,out,FALSE,NULL);
}
EXPORT LONG WINAPI RegCreateKeyExW(HKEY key,LPCWSTR path,DWORD reserved,LPWSTR cls,DWORD opts,
                                    REGSAM access,LPSECURITY_ATTRIBUTES sa,PHKEY out,LPDWORD disposition) {
    if (reserved || cls || sa || (opts&~REG_OPTION_VOLATILE)) return ERROR_NOT_SUPPORTED;
    return open_key(key,path,access,out,TRUE,disposition);
}
EXPORT LONG WINAPI RegCloseKey(HKEY key) {
    return prefix(key) || CloseHandle(key)?ERROR_SUCCESS:ERROR_INVALID_HANDLE;
}
__declspec(dllimport) LONG SfEnumKey(HKEY,ULONG,char *,ULONG);
EXPORT LONG WINAPI RegEnumKeyExA(HKEY key,DWORD index,LPSTR name,LPDWORD n,LPDWORD reserved,
                                LPSTR cls,LPDWORD clslen,PFILETIME modified) {
    if (!n || reserved) return ERROR_INVALID_PARAMETER;
    if (cls || clslen || modified) return ERROR_NOT_SUPPORTED;
    char buf[64]; LONG rc=SfEnumKey(key,index,buf,1);
    if ((DWORD)rc==0x8000001a) return ERROR_NO_MORE_ITEMS;
    if (rc) return error(rc);
    DWORD len=0; while (buf[len]) len++;
    if (!name || *n<=len) return ERROR_MORE_DATA;
    for (DWORD i=0;i<=len;i++) name[i]=buf[i];
    *n=len; return ERROR_SUCCESS;
}
EXPORT LONG WINAPI RegDeleteValueA(HKEY key,LPCSTR name) {
    return error(SfEnumKey(key,0,(char *)(name?name:""),2));
}
EXPORT LONG WINAPI RegEnumValueW(HKEY key,DWORD index,LPWSTR name,LPDWORD n,LPDWORD reserved,LPDWORD type,LPBYTE data,LPDWORD size) {
    if (!n || reserved) return ERROR_INVALID_PARAMETER;
    char buf[64];
    LONG rc=SfEnumKey(key,index,buf,0);
    if ((DWORD)rc==0x8000001a) return ERROR_NO_MORE_ITEMS;
    if (rc) return error(rc);
    DWORD needed=MultiByteToWideChar(CP_UTF8,0,buf,-1,NULL,0);
    if (!name || *n<needed) return ERROR_MORE_DATA;
    MultiByteToWideChar(CP_UTF8,0,buf,-1,name,*n); *n=needed-1;
    return RegQueryValueExW(key,name,NULL,type,data,size);
}
EXPORT LONG WINAPI RegSetValueExW(HKEY key,LPCWSTR name,DWORD reserved,DWORD type,const BYTE *data,DWORD len) {
    if (reserved || (!data && len)) return ERROR_INVALID_PARAMETER;
    UNICODE_STRING value; RtlInitUnicodeString(&value,name);
    return error(NtSetValueKey(key,&value,0,type,(void *)data,len));
}
static BOOL text(DWORD type) { return type==REG_SZ || type==REG_MULTI_SZ || type==REG_EXPAND_SZ; }
static LONG query(HKEY key,LPCWSTR name,LPDWORD type,LPBYTE data,LPDWORD size,BOOL ansi) {
    if (data && !size) return ERROR_INVALID_PARAMETER;
    UNICODE_STRING value; RtlInitUnicodeString(&value,name);
    struct { DWORD title,type,len; WCHAR bytes[128]; } v;
    DWORD used;
    LONG rc=error(NtQueryValueKey(key,&value,2,&v,sizeof(v),&used));
    if (rc) return rc;
    if (type) *type=v.type;
    if (!size) return 0;
    DWORD n=v.len;
    BOOL convert=ansi && text(v.type) && n;
    if (convert) {
        if (n%2) return ERROR_INVALID_DATA;
        n=WideCharToMultiByte(CP_UTF8,0,v.bytes,n/2,NULL,0,NULL,NULL);
    }
    DWORD cap=data?*size:0; *size=n;
    if (!data) return 0;
    if (cap<n) return ERROR_MORE_DATA;
    if (convert) WideCharToMultiByte(CP_UTF8,0,v.bytes,v.len/2,(char *)data,n,NULL,NULL);
    else for (DWORD i=0;i<n;i++) data[i]=((BYTE *)v.bytes)[i];
    return 0;
}
EXPORT LONG WINAPI RegQueryValueExW(HKEY key,LPCWSTR name,LPDWORD reserved,LPDWORD type,LPBYTE data,LPDWORD size) {
    return reserved?ERROR_INVALID_PARAMETER:query(key,name,type,data,size,FALSE);
}
static BOOL wide(LPCSTR name,WCHAR *out) {
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name?name:"",-1,out,192)>0;
}
EXPORT LONG WINAPI RegOpenKeyExA(HKEY key,LPCSTR path,DWORD opts,REGSAM access,PHKEY out) {
    WCHAR w[192]; return wide(path,w)?RegOpenKeyExW(key,w,opts,access,out):ERROR_INVALID_PARAMETER;
}
EXPORT LONG WINAPI RegCreateKeyExA(HKEY key,LPCSTR path,DWORD reserved,LPSTR cls,DWORD opts,
                                    REGSAM access,LPSECURITY_ATTRIBUTES sa,PHKEY out,LPDWORD disposition) {
    WCHAR w[192];
    if (cls || !wide(path,w)) return ERROR_INVALID_PARAMETER;
    return RegCreateKeyExW(key,w,reserved,NULL,opts,access,sa,out,disposition);
}
EXPORT LONG WINAPI RegSetValueExA(HKEY key,LPCSTR name,DWORD reserved,DWORD type,const BYTE *data,DWORD len) {
    WCHAR w[192],s[128];
    if (!wide(name,w)) return ERROR_INVALID_PARAMETER;
    if (text(type) && len) {
        if (len>512) return ERROR_INVALID_DATA;
        int n=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,(const char *)data,len,s,128);
        if (!n) return ERROR_INVALID_DATA;
        data=(BYTE *)s; len=n*2;
    }
    return RegSetValueExW(key,w,reserved,type,data,len);
}
EXPORT LONG WINAPI RegQueryValueExA(HKEY key,LPCSTR name,LPDWORD reserved,LPDWORD type,LPBYTE data,LPDWORD size) {
    WCHAR w[192];
    return !reserved && wide(name,w)?query(key,w,type,data,size,TRUE):ERROR_INVALID_PARAMETER;
}
