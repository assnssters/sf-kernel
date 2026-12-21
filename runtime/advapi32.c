#define _ADVAPI32_
#include <windows.h>
#include <winternl.h>
#include "nt_files.h"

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
    case 0xc0000185: return ERROR_WRITE_FAULT;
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
EXPORT LONG WINAPI RegOpenKeyW(HKEY key,LPCWSTR path,PHKEY out) {
    return RegOpenKeyExW(key,path,0,MAXIMUM_ALLOWED,out);
}
EXPORT LONG WINAPI RegCreateKeyW(HKEY key,LPCWSTR path,PHKEY out) {
    return RegCreateKeyExW(key,path,0,NULL,0,MAXIMUM_ALLOWED,NULL,out,NULL);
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
    char buf[64]; LONG rc=SfEnumKey(key,index,buf,SF_ENUM_KEY);
    if ((DWORD)rc==0x8000001a) return ERROR_NO_MORE_ITEMS;
    if (rc) return error(rc);
    DWORD len=0; while (buf[len]) len++;
    if (!name || *n<=len) return ERROR_MORE_DATA;
    for (DWORD i=0;i<=len;i++) name[i]=buf[i];
    *n=len; return ERROR_SUCCESS;
}
EXPORT LONG WINAPI RegDeleteValueA(HKEY key,LPCSTR name) {
    return error(SfEnumKey(key,0,(char *)(name?name:""),SF_DELETE_VALUE));
}
EXPORT LONG WINAPI RegDeleteValueW(HKEY key,LPCWSTR name) {
    char buf[64];
    if (!WideCharToMultiByte(CP_UTF8,0,name?name:L"",-1,buf,sizeof(buf),NULL,NULL)) return ERROR_INVALID_PARAMETER;
    return RegDeleteValueA(key,buf);
}
static LONG delete_key(HKEY parent,LPCWSTR path,ULONG op) {
    HKEY key;
    LONG rc=RegOpenKeyExW(parent,path,0,DELETE,&key);
    if (rc) return rc;
    rc=error(SfEnumKey(key,0,NULL,op));
    RegCloseKey(key);
    return rc;
}
EXPORT LONG WINAPI RegDeleteKeyW(HKEY key,LPCWSTR path) {
    return path?delete_key(key,path,SF_DELETE_KEY):ERROR_INVALID_PARAMETER;
}
EXPORT LONG WINAPI RegDeleteTreeW(HKEY key,LPCWSTR path) {
    return delete_key(key,path,path && *path?SF_DELETE_TREE:SF_CLEAR_TREE);
}
EXPORT LONG WINAPI RegEnumKeyExW(HKEY key,DWORD index,LPWSTR name,LPDWORD n,LPDWORD reserved,
                                 LPWSTR cls,LPDWORD clslen,PFILETIME modified) {
    if (!n || reserved || (cls && !clslen)) return ERROR_INVALID_PARAMETER;
    char buf[64]; DWORD bytes=sizeof(buf);
    LONG rc=RegEnumKeyExA(key,index,buf,&bytes,NULL,NULL,NULL,NULL);
    if (rc) return rc;
    if (!name || !*n || (cls && !*clslen)) return ERROR_MORE_DATA;
    int len=MultiByteToWideChar(CP_UTF8,0,buf,-1,name,*n);
    if (!len) return ERROR_MORE_DATA;
    *n=len-1;
    if (cls) *cls=0;
    if (clslen) *clslen=0;
    if (modified) *modified=(FILETIME){0};
    return ERROR_SUCCESS;
}
EXPORT LONG WINAPI RegEnumValueW(HKEY key,DWORD index,LPWSTR name,LPDWORD n,LPDWORD reserved,LPDWORD type,LPBYTE data,LPDWORD size) {
    if (!n || reserved) return ERROR_INVALID_PARAMETER;
    char buf[64];
    LONG rc=SfEnumKey(key,index,buf,SF_ENUM_VALUE);
    if ((DWORD)rc==0x8000001a) return ERROR_NO_MORE_ITEMS;
    if (rc) return error(rc);
    DWORD needed=MultiByteToWideChar(CP_UTF8,0,buf,-1,NULL,0);
    if (!name || *n<needed) return ERROR_MORE_DATA;
    MultiByteToWideChar(CP_UTF8,0,buf,-1,name,*n); *n=needed-1;
    return RegQueryValueExW(key,name,NULL,type,data,size);
}
EXPORT LONG WINAPI RegQueryInfoKeyW(HKEY key,LPWSTR cls,LPDWORD clslen,LPDWORD reserved,LPDWORD subkeys,
    LPDWORD maxkey,LPDWORD maxclass,LPDWORD values,LPDWORD maxname,LPDWORD maxdata,LPDWORD security,PFILETIME modified) {
    if (reserved || (cls && !clslen)) return ERROR_INVALID_PARAMETER;
    if (cls && !*clslen) return ERROR_MORE_DATA;
    WCHAR name[64];
    DWORD nk=0,nv=0,kl=0,vl=0,dl=0;
    for (;;) {
        DWORD n=64;
        LONG rc=RegEnumKeyExW(key,nk,name,&n,NULL,NULL,NULL,NULL);
        if (rc==ERROR_NO_MORE_ITEMS) break;
        if (rc) return rc;
        nk++; kl=max(kl,n);
    }
    for (;;) {
        DWORD n=64,size=0;
        LONG rc=RegEnumValueW(key,nv,name,&n,NULL,NULL,NULL,&size);
        if (rc==ERROR_NO_MORE_ITEMS) break;
        if (rc) return rc;
        nv++; vl=max(vl,n); dl=max(dl,size);
    }
    if (cls) *cls=0;
    if (clslen) *clslen=0;
    if (maxclass) *maxclass=0;
    if (subkeys) *subkeys=nk;
    if (maxkey) *maxkey=kl;
    if (values) *values=nv;
    if (maxname) *maxname=vl;
    if (maxdata) *maxdata=dl;
    if (security) *security=0;
    if (modified) *modified=(FILETIME){0};
    return ERROR_SUCCESS;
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
EXPORT LONG WINAPI RegGetValueW(HKEY key,LPCWSTR path,LPCWSTR name,DWORD flags,LPDWORD type,PVOID data,LPDWORD size) {
    if ((data && !size) || (flags&RRF_WOW64_MASK)==RRF_WOW64_MASK) return ERROR_INVALID_PARAMETER;
    HKEY sub=key;
    DWORD cap=data?*size:0,n=256,kind=0;
    WCHAR value[130]={0};
    LONG rc=0;
    if ((path && *path) || prefix(key)) {
        REGSAM access=KEY_QUERY_VALUE;
        if (flags&RRF_SUBKEY_WOW6432KEY) access|=KEY_WOW64_32KEY;
        if (flags&RRF_SUBKEY_WOW6464KEY) access|=KEY_WOW64_64KEY;
        rc=RegOpenKeyExW(key,path,0,access,&sub);
        if (rc) goto done;
    }
    rc=RegQueryValueExW(sub,name,NULL,&kind,(BYTE *)value,&n);
    if (sub!=key) RegCloseKey(sub);
    if (rc) goto done;
    if (text(kind)) {
        if (n&1) { rc=ERROR_INVALID_DATA; goto done; }
        if (!n || value[n/2-1]) n+=2;
        if (kind==REG_MULTI_SZ && (n<4 || value[n/2-2])) n+=2;
    }
    BOOL expand=kind==REG_EXPAND_SZ && !(flags&RRF_NOEXPAND);
    if (expand) {
        n=2*ExpandEnvironmentStringsW(value,NULL,0);
        kind=REG_SZ;
    }
    if (type) *type=kind;
    if (size) *size=n;
    static const DWORD types[]={[REG_NONE]=RRF_RT_REG_NONE,[REG_SZ]=RRF_RT_REG_SZ,[REG_EXPAND_SZ]=RRF_RT_REG_EXPAND_SZ,
        [REG_BINARY]=RRF_RT_REG_BINARY,[REG_DWORD]=RRF_RT_REG_DWORD,[REG_MULTI_SZ]=RRF_RT_REG_MULTI_SZ,[REG_QWORD]=RRF_RT_REG_QWORD};
    DWORD mask=flags&RRF_RT_ANY;
    if (mask && mask!=RRF_RT_ANY && (kind>REG_QWORD || !(mask&types[kind]))) rc=ERROR_UNSUPPORTED_TYPE;
    else if (kind==REG_BINARY && ((mask==RRF_RT_DWORD && n!=4) || (mask==RRF_RT_QWORD && n!=8))) rc=ERROR_DATATYPE_MISMATCH;
    else if (data && cap<n) rc=ERROR_MORE_DATA;
    else if (data && expand) {
        if (ExpandEnvironmentStringsW(value,data,cap/2)>cap/2) rc=ERROR_MORE_DATA;
    } else if (data) for (DWORD i=0;i<n;i++) ((BYTE *)data)[i]=((BYTE *)value)[i];
done:
    if (rc && (flags&RRF_ZEROONFAILURE)) for (DWORD i=0;i<cap;i++) ((BYTE *)data)[i]=0;
    return rc;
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
/* Legacy RegQueryValue*: read the default (unnamed) value of `name`, or of
   `key` itself when `name` is NULL or empty. On success *size is the number of
   bytes stored; when the buffer is too small the needed size is written and
   ERROR_MORE_DATA is returned. */
EXPORT LONG WINAPI RegQueryValueW(HKEY key,LPCWSTR name,LPWSTR data,LPLONG size) {
    if (!size || *size<0) return ERROR_INVALID_PARAMETER;
    HKEY sub=key;
    DWORD n=(DWORD)*size,kind=0;
    LONG rc=0;
    if (name && *name) {
        if ((rc=RegOpenKeyExW(key,name,0,KEY_QUERY_VALUE,&sub))) return rc;
    }
    rc=RegQueryValueExW(sub,NULL,NULL,&kind,(LPBYTE)data,&n);
    if (sub!=key) RegCloseKey(sub);
    if (rc && rc!=ERROR_MORE_DATA) return rc;
    *size=(LONG)n;
    return rc;
}
EXPORT LONG WINAPI RegQueryValueA(HKEY key,LPCSTR name,LPSTR data,LPLONG size) {
    WCHAR w[192],buf[256];
    if (!size || *size<0) return ERROR_INVALID_PARAMETER;
    DWORD cap=(DWORD)*size;
    LONG rc=0;
    if (name && *name && !wide(name,w)) return ERROR_INVALID_PARAMETER;
    if (!name || !*name) w[0]=0;
    LONG need=(LONG)sizeof(buf);
    rc=RegQueryValueW(key,w[0]?w:NULL,buf,&need);
    if (rc && rc!=ERROR_MORE_DATA) return rc;
    int len=need?WideCharToMultiByte(CP_UTF8,0,buf,need/2,NULL,0,NULL,NULL):0;
    if (data && cap<(DWORD)len) { *size=len; return ERROR_MORE_DATA; }
    if (data && len) WideCharToMultiByte(CP_UTF8,0,buf,need/2,data,cap,NULL,NULL);
    *size=len;
    return rc==ERROR_MORE_DATA?ERROR_MORE_DATA:ERROR_SUCCESS;
}
EXPORT LONG WINAPI RegSetValueW(HKEY key,LPCWSTR name,DWORD type,LPCWSTR data,DWORD len) {
    HKEY sub=key;
    LONG rc=0;
    if (name && *name) {
        if ((rc=RegCreateKeyExW(key,name,0,NULL,0,KEY_SET_VALUE,NULL,&sub,NULL))) return rc;
    }
    rc=RegSetValueExW(sub,NULL,0,type,(const BYTE *)data,len);
    if (sub!=key) RegCloseKey(sub);
    return rc;
}
EXPORT LONG WINAPI RegSetValueA(HKEY key,LPCSTR name,DWORD type,LPCSTR data,DWORD len) {
    WCHAR w[192];
    if (name && *name && !wide(name,w)) return ERROR_INVALID_PARAMETER;
    return RegSetValueExA(key,name&&*name?name:NULL,0,type,(const BYTE *)data,len);
}
EXPORT LONG WINAPI RegDeleteKeyExW(HKEY key,LPCWSTR path,REGSAM access,DWORD reserved) {
    if (reserved || (access&~(KEY_WOW64_64KEY|KEY_WOW64_32KEY))) return ERROR_INVALID_PARAMETER;
    return path?delete_key(key,path,SF_DELETE_KEY):ERROR_INVALID_PARAMETER;
}
/* IsTextUnicode votes over the bytes a caller is about to interpret. */
EXPORT BOOL WINAPI IsTextUnicode(const void *data,int length,LPINT flags)
{
    const unsigned char *p=data;
    int result=0;
    if (!data || length<0) return FALSE;
    if (flags) {
        int requested=*flags;
        if (requested&IS_TEXT_UNICODE_ODD_LENGTH) result|=length&1?IS_TEXT_UNICODE_ODD_LENGTH:0;
        if (requested&IS_TEXT_UNICODE_STATISTICS) {
            int ascii=0,zeros=0;
            for (int i=0;i<length;i++) {
                if (p[i]==0) zeros++;
                else if (i&1) ascii++;
            }
            if (zeros*2>length/2 || ascii*2>length/2) result|=IS_TEXT_UNICODE_STATISTICS;
        }
        if (requested&IS_TEXT_UNICODE_CONTROLS) {
            int wide=0;
            for (int i=0;i+1<length;i+=2) {
                unsigned c=p[i]|p[i+1]<<8;
                if (c<32 && c!='\t' && c!='\r' && c!='\n') wide++;
            }
            if (wide) result|=IS_TEXT_UNICODE_CONTROLS;
        }
        if (requested&IS_TEXT_UNICODE_NULL_BYTES) {
            for (int i=0;i<length;i++) if (!p[i]) { result|=IS_TEXT_UNICODE_NULL_BYTES; break; }
        }
        if (requested&IS_TEXT_UNICODE_ILLEGAL_CHARS) {
            BOOL bad=FALSE;
            for (int i=0;i+1<length;i+=2) {
                unsigned c=p[i]|p[i+1]<<8;
                if (c>=0xfffe || (c>=0xd800 && c<=0xdfff)) { bad=TRUE; break; }
            }
            if (bad) result|=IS_TEXT_UNICODE_ILLEGAL_CHARS;
        }
        *flags=result;
    }
    return result!=0 && !(result&IS_TEXT_UNICODE_ILLEGAL_CHARS);
}
