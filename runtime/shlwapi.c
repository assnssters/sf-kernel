#include <windows.h>
#include <pathcch.h>
#define _SHLWAPI_
#include <shlwapi.h>
#include <winreg.h>
#include <shlobj.h>
#include <stdarg.h>
#include <string.h>

#define EXPORT __declspec(dllexport)
static LPWSTR format_size(ULONGLONG value,LPWSTR out,UINT cap,BOOL kilobytes) {
    static const WCHAR *units[]={L"B",L"KB",L"MB",L"GB",L"TB",L"PB"};
    if (!out || !cap) return NULL;
    if (kilobytes) value*=1024;
    unsigned unit=0;
    while (value>=1024 && unit<5) { value/=1024; unit++; }
    WCHAR digits[24];
    unsigned n=0;
    do { digits[n++]=(WCHAR)('0'+value%10); value/=10; } while (value && n<23);
    unsigned suffix=0;
    while (units[unit][suffix]) suffix++;
    if (n+suffix+2>cap) { SetLastError(ERROR_INSUFFICIENT_BUFFER); return NULL; }
    unsigned at=0;
    while (n) out[at++]=digits[--n];
    out[at++]=' ';
    for (unsigned i=0;i<suffix;i++) out[at++]=units[unit][i];
    out[at]=0;
    return out;
}
EXPORT LPWSTR WINAPI StrFormatByteSizeW(LONGLONG bytes,LPWSTR out,UINT cap) {
    return format_size(bytes<0?0:(ULONGLONG)bytes,out,cap,FALSE);
}
EXPORT LPWSTR WINAPI StrFormatKBSizeW(LONGLONG kilobytes,LPWSTR out,UINT cap) {
    return format_size(kilobytes<0?0:(ULONGLONG)kilobytes,out,cap,TRUE);
}
EXPORT LPWSTR WINAPI StrChrW(LPCWSTR s,WCHAR c) {
    if (s) while (*s && *s!=c) s++;
    return s && *s==c?(LPWSTR)s:NULL;
}
EXPORT int WINAPI StrCmpIW(LPCWSTR a,LPCWSTR b) {
    if (!a || !b) return !!a-!!b;
    return CompareStringOrdinal(a,-1,b,-1,TRUE)-CSTR_EQUAL;
}
#define PATH_HELPERS(suffix,type) \
EXPORT BOOL WINAPI PathIsRelative##suffix(const type *s) { \
    return !s || !*s || (*s!='/' && *s!='\\' && s[1]!=':'); \
} \
EXPORT type *WINAPI PathFindFileName##suffix(const type *path) { \
    const type *name=path; \
    for (const type *s=path;*s;s++) if (*s=='/' || *s=='\\' || *s==':') name=s+1; \
    return (type *)name; \
} \
EXPORT type *WINAPI PathFindExtension##suffix(const type *path) { \
    type *s=PathFindFileName##suffix(path),*dot=NULL; \
    for (;*s;s++) if (*s=='.') dot=s; \
    return dot?dot:s; \
} \
EXPORT BOOL WINAPI PathFileExists##suffix(const type *s) { \
    return GetFileAttributes##suffix(s)!=INVALID_FILE_ATTRIBUTES; \
} \
EXPORT BOOL WINAPI PathIsDirectory##suffix(const type *s) { \
    DWORD attr=GetFileAttributes##suffix(s); \
    return attr!=INVALID_FILE_ATTRIBUTES && (attr&FILE_ATTRIBUTE_DIRECTORY); \
}
PATH_HELPERS(A,char)
PATH_HELPERS(W,WCHAR)
EXPORT LPWSTR WINAPI PathCombineW(LPWSTR out,LPCWSTR dir,LPCWSTR file) {
    if (!out || FAILED(PathCchCombine(out,MAX_PATH,dir,file))) return NULL;
    return out;
}
EXPORT BOOL WINAPI PathIsURLW(LPCWSTR s) {
    if (!s || !((*s>='A'&&*s<='Z')||(*s>='a'&&*s<='z'))) return FALSE;
    for (s++;*s;s++) {
        if (*s==':') return TRUE;
        if (!((*s>='A'&&*s<='Z')||(*s>='a'&&*s<='z')||(*s>='0'&&*s<='9')||*s=='+'||*s=='.'||*s=='-')) return FALSE;
    }
    return FALSE;
}
EXPORT int WINAPI StrToIntW(LPCWSTR s) {
    if (!s) return 0;
    while (*s==' '||(*s>='\t'&&*s<='\r')) s++;
    BOOL negative=*s=='-';
    if (*s=='-'||*s=='+') s++;
    unsigned base=10;
    if (s[0]=='0'&&(s[1]=='x'||s[1]=='X')) { s+=2; base=16; }
    unsigned long value=0;
    for (;;) {
        WCHAR c=*s,lower=c|32;
        unsigned digit=c>='0'&&c<='9'?(unsigned)(c-'0'):lower>='a'&&lower<='f'?(unsigned)(lower-'a'+10):base;
        if (digit>=base) break;
        value=value*base+digit; s++;
    }
    return negative?-(int)value:(int)value;
}
EXPORT HRESULT WINAPI UrlApplySchemeW(LPCWSTR in,LPWSTR out,LPDWORD size,DWORD flags) {
    if (!in || !out || !size || flags&~(URL_APPLY_DEFAULT|URL_APPLY_GUESSSCHEME|URL_APPLY_GUESSFILE|URL_APPLY_FORCEAPPLY))
        return E_INVALIDARG;
    const WCHAR *prefix=L"";
    if (!PathIsURLW(in)) {
        if (!(flags&(URL_APPLY_DEFAULT|URL_APPLY_GUESSSCHEME|URL_APPLY_FORCEAPPLY))) return S_FALSE;
        prefix=(in[0]=='/'||in[0]=='\\')?L"file:///":L"http://";
    }
    unsigned p=0,n=0;
    while (prefix[p]) p++;
    while (in[n]) n++;
    DWORD need=p+n+1,cap=*size;
    *size=need;
    if (cap<need) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    for (unsigned i=0;i<p;i++) out[i]=prefix[i];
    for (unsigned i=0;i<=n;i++) out[p+i]=in[i];
    return S_OK;
}
EXPORT HRESULT WINAPI UrlCanonicalizeW(LPCWSTR in,LPWSTR out,LPDWORD size,DWORD flags) {
    if (!in || !size) return E_INVALIDARG;
    if (flags&~(URL_ESCAPE_SPACES_ONLY|URL_DONT_ESCAPE_EXTRA_INFO|URL_DONT_SIMPLIFY|URL_ESCAPE_UNSAFE|URL_ESCAPE_PERCENT))
        return E_INVALIDARG;
    DWORD need=1;
    for (const WCHAR *p=in;*p;p++) need+=(*p==' '&&(flags&(URL_ESCAPE_SPACES_ONLY|URL_ESCAPE_UNSAFE)))?3:1;
    DWORD cap=*size; *size=need;
    if (!out || cap<need) return HRESULT_FROM_WIN32(ERROR_INSUFFICIENT_BUFFER);
    WCHAR *dst=out;
    for (const WCHAR *p=in;*p;p++) {
        if (*p==' '&&(flags&(URL_ESCAPE_SPACES_ONLY|URL_ESCAPE_UNSAFE))) {
            *dst++='%'; *dst++='2'; *dst++='0';
        } else *dst++=*p;
    }
    *dst=0;
    return S_OK;
}
EXPORT LONG WINAPI SHRegGetUSValueW(LPCWSTR key,LPCWSTR name,LPDWORD type,void *data,LPDWORD bytes,
                                     BOOL ignore_user,void *fallback,DWORD fallback_bytes) {
    if (!key || !name || (!data && bytes && *bytes)) return ERROR_INVALID_PARAMETER;
    LONG rc=ERROR_FILE_NOT_FOUND;
    HKEY roots[]={HKEY_CURRENT_USER,HKEY_LOCAL_MACHINE};
    for (unsigned i=ignore_user?1:0;i<2;i++) {
        HKEY h;
        rc=RegOpenKeyExW(roots[i],key,0,KEY_QUERY_VALUE,&h);
        if (rc) continue;
        DWORD actual=bytes?*bytes:0;
        rc=RegQueryValueExW(h,name,NULL,type,data,bytes?&actual:NULL);
        RegCloseKey(h);
        if (bytes) *bytes=actual;
        if (!rc) return ERROR_SUCCESS;
        if (rc!=ERROR_FILE_NOT_FOUND) return rc;
    }
    if (fallback) {
        if (bytes) {
            DWORD capacity=*bytes; *bytes=fallback_bytes;
            if (!data || capacity<fallback_bytes) return ERROR_MORE_DATA;
        }
        if (data && fallback_bytes) memcpy(data,fallback,fallback_bytes);
        if (type) *type=REG_SZ;
        return ERROR_SUCCESS;
    }
    return rc;
}
EXPORT int WINAPI StrCmpNW(LPCWSTR a,LPCWSTR b,int n) {
    if (!a || !b || n<=0) return !n?0:!!a-!!b;
    return CompareStringOrdinal(a,n,b,n,FALSE)-CSTR_EQUAL;
}
EXPORT int WINAPI StrCmpNIW(LPCWSTR a,LPCWSTR b,int n) {
    if (!a || !b || n<=0) return !n?0:!!a-!!b;
    return CompareStringOrdinal(a,n,b,n,TRUE)-CSTR_EQUAL;
}
EXPORT LPWSTR WINAPI StrStrW(LPCWSTR text,LPCWSTR find) {
    if (!text || !find) return NULL;
    if (!*find) return (LPWSTR)text;
    for (;*text;text++) {
        const WCHAR *a=text,*b=find;
        while (*a && *b && *a==*b) { a++; b++; }
        if (!*b) return (LPWSTR)text;
    }
    return NULL;
}
EXPORT LPWSTR WINAPI StrStrIW(LPCWSTR text,LPCWSTR find) {
    if (!text || !find) return NULL;
    int n=lstrlenW(find);
    if (!n) return (LPWSTR)text;
    for (;*text;text++)
        if (CompareStringOrdinal(text,n,find,n,TRUE)==CSTR_EQUAL) return (LPWSTR)text;
    return NULL;
}
EXPORT LPWSTR WINAPI StrRStrIW(LPCWSTR text,LPCWSTR find,LPCWSTR last) {
    if (!text || !find) return NULL;
    if (!last || last<text) last=text+lstrlenW(text);
    int n=lstrlenW(find);
    LPWSTR found=NULL;
    if (!n) return (LPWSTR)last;
    for (const WCHAR *p=text;p+n<=last;p++)
        if (CompareStringOrdinal(p,n,find,n,TRUE)==CSTR_EQUAL) found=(LPWSTR)p;
    return found;
}
EXPORT int WINAPI wnsprintfW(LPWSTR out,int cap,LPCWSTR format,...) {
    va_list ap;
    if (!out || cap<0 || !format) return -1;
    va_start(ap,format);
    int n=wvsprintfW(out,format,ap);
    va_end(ap);
    return n;
}
EXPORT LPWSTR WINAPI StrDupW(LPCWSTR text) {
    if (!text) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    int n=lstrlenW(text)+1;
    LPWSTR copy=HeapAlloc(GetProcessHeap(),0,n*sizeof(WCHAR));
    if (copy) memcpy(copy,text,n*sizeof(WCHAR));
    return copy;
}
EXPORT void WINAPI PathRemoveExtensionW(LPWSTR path) {
    LPWSTR ext=PathFindExtensionW(path);
    if (path && ext && *ext=='.') *ext=0;
}
static HRESULT strret_text(STRRET *str,LPCITEMIDLIST pidl,LPWSTR buf,UINT cap,LPWSTR *allocated) {
    *allocated=NULL;
    switch (str->uType) {
    case STRRET_WSTR: {
        LPCWSTR text=str->pOleStr;
        if (!text) return E_FAIL;
        UINT n=lstrlenW(text);
        if (buf && cap>n) { memcpy(buf,text,(n+1)*sizeof(WCHAR)); HeapFree(GetProcessHeap(),0,str->pOleStr); str->pOleStr=NULL; return S_OK; }
        *allocated=StrDupW(text);
        HeapFree(GetProcessHeap(),0,str->pOleStr); str->pOleStr=NULL;
        return *allocated?S_OK:E_OUTOFMEMORY;
    }
    case STRRET_CSTR: {
        UINT n=0;
        while (n<sizeof(str->cStr) && str->cStr[n]) n++;
        if (!MultiByteToWideChar(CP_ACP,0,str->cStr,n+1,buf?buf:NULL,buf?cap:0) && buf) return E_FAIL;
        if (buf && cap>n) return S_OK;
        WCHAR *text=HeapAlloc(GetProcessHeap(),0,(n+1)*sizeof(WCHAR));
        if (!text) return E_OUTOFMEMORY;
        if (!MultiByteToWideChar(CP_ACP,0,str->cStr,n+1,text,n+1)) { HeapFree(GetProcessHeap(),0,text); return E_FAIL; }
        *allocated=text;
        return S_OK;
    }
    case STRRET_OFFSET: {
        LPCWSTR text=pidl?(LPCWSTR)((const BYTE *)pidl+str->uOffset):NULL;
        if (!text) return E_INVALIDARG;
        UINT n=lstrlenW(text);
        if (buf && cap>n) { memcpy(buf,text,(n+1)*sizeof(WCHAR)); return S_OK; }
        *allocated=StrDupW(text);
        return *allocated?S_OK:E_OUTOFMEMORY;
    }
    default: return E_FAIL;
    }
}
EXPORT HRESULT WINAPI StrRetToBufW(STRRET *str,LPCITEMIDLIST pidl,LPWSTR buf,UINT cap) {
    LPWSTR allocated;
    if (!str || !buf || !cap) return E_INVALIDARG;
    HRESULT rc=strret_text(str,pidl,buf,cap,&allocated);
    if (allocated) {
        UINT n=lstrlenW(allocated);
        if (rc!=S_OK || n>=cap) { HeapFree(GetProcessHeap(),0,allocated); return E_FAIL; }
        memcpy(buf,allocated,(n+1)*sizeof(WCHAR));
        HeapFree(GetProcessHeap(),0,allocated);
    }
    return rc;
}
EXPORT HRESULT WINAPI StrRetToStrW(STRRET *str,LPCITEMIDLIST pidl,LPWSTR *out) {
    LPWSTR allocated;
    if (!str || !out) return E_INVALIDARG;
    *out=NULL;
    HRESULT rc=strret_text(str,pidl,NULL,0,&allocated);
    if (rc==S_OK) *out=allocated;
    return rc;
}
