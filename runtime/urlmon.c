#include <windows.h>
#define COBJMACROS
#define CONST_VTABLE
#include <objbase.h>
#include <urlmon.h>
#include <string.h>
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))

/* The SF COM runtime has no asynchronous protocol provider. Let the caller
 * handle a failed bind, including Wine's optional Gecko/Mono downloader. */
__declspec(dllexport) HRESULT WINAPI CreateURLMoniker(IMoniker *base,LPCWSTR url,IMoniker **out) {
    (void)base;
    if (!out || !url) return E_INVALIDARG;
    *out=NULL;
    return INET_E_UNKNOWN_PROTOCOL;
}
__declspec(dllexport) HRESULT WINAPI CreateAsyncBindCtx(DWORD reserved,IBindStatusCallback *callback,
                                                      IEnumFORMATETC *formats,IBindCtx **out) {
    (void)callback; (void)formats;
    if (reserved || !out) return E_INVALIDARG;
    *out=NULL;
    return E_NOTIMPL;
}

typedef struct { const IInternetSecurityManagerVtbl *vtbl; LONG refs; } SecurityManager;
typedef struct { const IInternetZoneManagerVtbl *vtbl; LONG refs; } ZoneManager;
static HRESULT STDMETHODCALLTYPE manager_query(IInternetSecurityManager *,REFIID,void **);
static ULONG STDMETHODCALLTYPE manager_addref(IInternetSecurityManager *);
static ULONG STDMETHODCALLTYPE manager_release(IInternetSecurityManager *);
static HRESULT STDMETHODCALLTYPE manager_set_site(IInternetSecurityManager *,IInternetSecurityMgrSite *);
static HRESULT STDMETHODCALLTYPE manager_get_site(IInternetSecurityManager *,IInternetSecurityMgrSite **);
static HRESULT STDMETHODCALLTYPE manager_map(IInternetSecurityManager *,LPCWSTR,DWORD *,DWORD);
static HRESULT STDMETHODCALLTYPE manager_security_id(IInternetSecurityManager *,LPCWSTR,BYTE *,DWORD *,DWORD_PTR);
static HRESULT STDMETHODCALLTYPE manager_action(IInternetSecurityManager *,LPCWSTR,DWORD,BYTE *,DWORD,BYTE *,DWORD,DWORD,DWORD);
static HRESULT STDMETHODCALLTYPE manager_custom(IInternetSecurityManager *,LPCWSTR,REFGUID,BYTE **,DWORD *,BYTE *,DWORD,DWORD);
static HRESULT STDMETHODCALLTYPE manager_set_mapping(IInternetSecurityManager *,DWORD,LPCWSTR,DWORD);
static HRESULT STDMETHODCALLTYPE manager_get_mappings(IInternetSecurityManager *,DWORD,IEnumString **,DWORD);
static const IInternetSecurityManagerVtbl security_vtbl={
    manager_query,manager_addref,manager_release,manager_set_site,manager_get_site,manager_map,
    manager_security_id,manager_action,manager_custom,manager_set_mapping,manager_get_mappings
};
static HRESULT STDMETHODCALLTYPE zone_query(IInternetZoneManager *,REFIID,void **);
static ULONG STDMETHODCALLTYPE zone_addref(IInternetZoneManager *);
static ULONG STDMETHODCALLTYPE zone_release(IInternetZoneManager *);
static HRESULT STDMETHODCALLTYPE zone_attributes(IInternetZoneManager *,DWORD,ZONEATTRIBUTES *);
static HRESULT STDMETHODCALLTYPE zone_set_attributes(IInternetZoneManager *,DWORD,ZONEATTRIBUTES *);
static HRESULT STDMETHODCALLTYPE zone_get_custom(IInternetZoneManager *,DWORD,REFGUID,BYTE **,DWORD *,URLZONEREG);
static HRESULT STDMETHODCALLTYPE zone_set_custom(IInternetZoneManager *,DWORD,REFGUID,BYTE *,DWORD,URLZONEREG);
static HRESULT STDMETHODCALLTYPE zone_get_action(IInternetZoneManager *,DWORD,DWORD,BYTE *,DWORD,URLZONEREG);
static HRESULT STDMETHODCALLTYPE zone_set_action(IInternetZoneManager *,DWORD,DWORD,BYTE *,DWORD,URLZONEREG);
static HRESULT STDMETHODCALLTYPE zone_prompt(IInternetZoneManager *,DWORD,HWND,LPCWSTR,LPCWSTR,DWORD);
static HRESULT STDMETHODCALLTYPE zone_log(IInternetZoneManager *,DWORD,LPCWSTR,LPCWSTR,DWORD);
static HRESULT STDMETHODCALLTYPE zone_create_enum(IInternetZoneManager *,DWORD *,DWORD *,DWORD);
static HRESULT STDMETHODCALLTYPE zone_at(IInternetZoneManager *,DWORD,DWORD,DWORD *);
static HRESULT STDMETHODCALLTYPE zone_destroy_enum(IInternetZoneManager *,DWORD);
static HRESULT STDMETHODCALLTYPE zone_copy_template(IInternetZoneManager *,DWORD,DWORD,DWORD);
static const IInternetZoneManagerVtbl zone_vtbl={
    zone_query,zone_addref,zone_release,zone_attributes,zone_set_attributes,zone_get_custom,
    zone_set_custom,zone_get_action,zone_set_action,zone_prompt,zone_log,zone_create_enum,
    zone_at,zone_destroy_enum,zone_copy_template
};

static BOOL guid_is(REFIID guid,DWORD a,WORD b,WORD c,const BYTE tail[8]) {
    static const BYTE unknown[8]={0xc0,0,0,0,0,0,0,0x46};
    if (!guid) return FALSE;
    return (guid->Data1==a && guid->Data2==b && guid->Data3==c && !memcmp(guid->Data4,tail,8)) ||
        (guid->Data1==0 && guid->Data2==0 && guid->Data3==0 && !memcmp(guid->Data4,unknown,8));
}
static HRESULT STDMETHODCALLTYPE manager_query(IInternetSecurityManager *self,REFIID iid,void **out) {
    if (!out) return E_POINTER;
    *out=NULL;
    if (!guid_is(iid,0x79eac9ee,0xbaf9,0x11ce,(const BYTE[]){0x8c,0x82,0,0xaa,0,0x4b,0xa9,0x0b})) return E_NOINTERFACE;
    *out=self; manager_addref(self); return S_OK;
}
static ULONG STDMETHODCALLTYPE manager_addref(IInternetSecurityManager *self) {
    return __atomic_add_fetch(&((SecurityManager *)self)->refs,1,__ATOMIC_RELAXED);
}
static ULONG STDMETHODCALLTYPE manager_release(IInternetSecurityManager *self) {
    SecurityManager *obj=(void *)self;
    ULONG refs=__atomic_sub_fetch(&obj->refs,1,__ATOMIC_ACQ_REL);
    if (!refs) HeapFree(GetProcessHeap(),0,obj);
    return refs;
}
static HRESULT STDMETHODCALLTYPE manager_set_site(IInternetSecurityManager *self,IInternetSecurityMgrSite *site) {
    (void)self; (void)site; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE manager_get_site(IInternetSecurityManager *self,IInternetSecurityMgrSite **site) {
    (void)self; if (site) *site=NULL; return site?E_FAIL:E_POINTER;
}
static HRESULT STDMETHODCALLTYPE manager_map(IInternetSecurityManager *self,LPCWSTR url,DWORD *zone,DWORD flags) {
    (void)self; (void)flags;
    if (!url||!zone) return E_INVALIDARG;
    *zone=URLZONE_INTERNET;
    if ((lstrlenW(url)>=7 && CompareStringOrdinal(url,7,L"file://",7,TRUE)==CSTR_EQUAL) ||
        CompareStringOrdinal(url,-1,L"about:blank",-1,TRUE)==CSTR_EQUAL)
        *zone=URLZONE_LOCAL_MACHINE;
    else {
        const WCHAR *host=url;
        for (;host[0]&&host[1]&&host[2];host++) if (host[0]==':'&&host[1]=='/'&&host[2]=='/') { host+=3; break; }
        if (CompareStringOrdinal(host,9,L"localhost",9,TRUE)==CSTR_EQUAL) *zone=URLZONE_INTRANET;
    }
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE manager_security_id(IInternetSecurityManager *self,LPCWSTR url,BYTE *id,DWORD *size,DWORD_PTR reserved) {
    (void)self; (void)url; (void)id; (void)size; (void)reserved; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE manager_action(IInternetSecurityManager *self,LPCWSTR url,DWORD action,BYTE *policy,DWORD size,
        BYTE *context,DWORD context_size,DWORD flags,DWORD reserved) {
    (void)self; (void)url; (void)action; (void)policy; (void)size; (void)context; (void)context_size; (void)flags; (void)reserved;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE manager_custom(IInternetSecurityManager *self,LPCWSTR url,REFGUID key,BYTE **policy,DWORD *size,
        BYTE *context,DWORD context_size,DWORD reserved) {
    (void)self; (void)url; (void)key; (void)context; (void)context_size; (void)reserved;
    if (policy) *policy=NULL;
    if (size) *size=0;
    return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE manager_set_mapping(IInternetSecurityManager *self,DWORD zone,LPCWSTR pattern,DWORD flags) {
    (void)self; (void)zone; (void)pattern; (void)flags; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE manager_get_mappings(IInternetSecurityManager *self,DWORD zone,IEnumString **out,DWORD flags) {
    (void)self; (void)zone; (void)flags; if (out) *out=NULL; return out?E_NOTIMPL:E_POINTER;
}
static HRESULT STDMETHODCALLTYPE zone_query(IInternetZoneManager *self,REFIID iid,void **out) {
    if (!out) return E_POINTER;
    *out=NULL;
    if (!guid_is(iid,0x79eac9ef,0xbaf9,0x11ce,(const BYTE[]){0x8c,0x82,0,0xaa,0,0x4b,0xa9,0x0b})) return E_NOINTERFACE;
    *out=self; zone_addref(self); return S_OK;
}
static ULONG STDMETHODCALLTYPE zone_addref(IInternetZoneManager *self) {
    return __atomic_add_fetch(&((ZoneManager *)self)->refs,1,__ATOMIC_RELAXED);
}
static ULONG STDMETHODCALLTYPE zone_release(IInternetZoneManager *self) {
    ZoneManager *obj=(void *)self;
    ULONG refs=__atomic_sub_fetch(&obj->refs,1,__ATOMIC_ACQ_REL);
    if (!refs) HeapFree(GetProcessHeap(),0,obj);
    return refs;
}
static HRESULT STDMETHODCALLTYPE zone_attributes(IInternetZoneManager *self,DWORD zone,ZONEATTRIBUTES *attr) {
    (void)self;
    static const WCHAR *names[]={L"Local machine",L"Local intranet",L"Trusted sites",L"Internet",L"Restricted sites"};
    static const WCHAR *descs[]={L"Sites on your local computer.",L"Sites on your local intranet.",L"Sites you trust.",
        L"Internet sites.",L"Sites you do not trust."};
    if (!attr || zone>URLZONE_UNTRUSTED || attr->cbSize<sizeof(*attr)) return E_INVALIDARG;
    DWORD bytes=attr->cbSize;
    memset(attr,0,sizeof(*attr)); attr->cbSize=bytes;
    lstrcpynW(attr->szDisplayName,names[zone],ARRAY_SIZE(attr->szDisplayName));
    lstrcpynW(attr->szDescription,descs[zone],ARRAY_SIZE(attr->szDescription));
    attr->dwTemplateMinLevel=URLTEMPLATE_LOW;
    attr->dwTemplateRecommended=URLTEMPLATE_MEDIUM;
    attr->dwTemplateCurrentLevel=zone==URLZONE_TRUSTED?URLTEMPLATE_LOW:
        zone==URLZONE_UNTRUSTED?URLTEMPLATE_HIGH:URLTEMPLATE_MEDIUM;
    attr->dwFlags=zone==URLZONE_LOCAL_MACHINE?ZAFLAGS_NO_UI:0;
    lstrcpynW(attr->szIconPath,L"C:\\Windows\\System32\\inetcpl.cpl#1313",ARRAY_SIZE(attr->szIconPath));
    return S_OK;
}
static HRESULT STDMETHODCALLTYPE zone_set_attributes(IInternetZoneManager *self,DWORD zone,ZONEATTRIBUTES *attr) {
    (void)self; (void)attr; return zone<=URLZONE_UNTRUSTED?E_NOTIMPL:E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE zone_get_custom(IInternetZoneManager *self,DWORD zone,REFGUID key,BYTE **policy,DWORD *size,URLZONEREG reg) {
    (void)self; (void)zone; (void)key; (void)reg; if(policy)*policy=NULL; if(size)*size=0; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE zone_set_custom(IInternetZoneManager *self,DWORD zone,REFGUID key,BYTE *policy,DWORD size,URLZONEREG reg) {
    (void)self;(void)zone;(void)key;(void)policy;(void)size;(void)reg; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE zone_get_action(IInternetZoneManager *self,DWORD zone,DWORD action,BYTE *policy,DWORD size,URLZONEREG reg) {
    (void)self;(void)zone;(void)action;(void)policy;(void)size;(void)reg; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE zone_set_action(IInternetZoneManager *self,DWORD zone,DWORD action,BYTE *policy,DWORD size,URLZONEREG reg) {
    (void)self;(void)zone;(void)action;(void)policy;(void)size;(void)reg; return E_NOTIMPL;
}
static HRESULT STDMETHODCALLTYPE zone_prompt(IInternetZoneManager *self,DWORD action,HWND parent,LPCWSTR url,LPCWSTR text,DWORD flags) {
    (void)self;(void)action;(void)parent;(void)url;(void)text;(void)flags; return E_ACCESSDENIED;
}
static HRESULT STDMETHODCALLTYPE zone_log(IInternetZoneManager *self,DWORD action,LPCWSTR url,LPCWSTR text,DWORD flags) {
    (void)self;(void)action;(void)url;(void)text;(void)flags; return S_OK;
}
static HRESULT STDMETHODCALLTYPE zone_create_enum(IInternetZoneManager *self,DWORD *id,DWORD *count,DWORD flags) {
    (void)self;
    if (!id||!count||flags) return E_INVALIDARG;
    *id=1; *count=URLZONE_UNTRUSTED+1; return S_OK;
}
static HRESULT STDMETHODCALLTYPE zone_at(IInternetZoneManager *self,DWORD id,DWORD index,DWORD *zone) {
    (void)self;
    if (!zone||id!=1||index>URLZONE_UNTRUSTED) return E_INVALIDARG;
    *zone=index; return S_OK;
}
static HRESULT STDMETHODCALLTYPE zone_destroy_enum(IInternetZoneManager *self,DWORD id) {
    (void)self; return id==1?S_OK:E_INVALIDARG;
}
static HRESULT STDMETHODCALLTYPE zone_copy_template(IInternetZoneManager *self,DWORD level,DWORD zone,DWORD reserved) {
    (void)self;
    return !reserved&&zone<=URLZONE_UNTRUSTED&&level>=URLTEMPLATE_LOW&&level<=URLTEMPLATE_HIGH?S_OK:E_INVALIDARG;
}
__declspec(dllexport) HRESULT WINAPI CoInternetCreateSecurityManager(IServiceProvider *provider,IInternetSecurityManager **out,DWORD reserved) {
    (void)provider;
    if (!out||reserved) return E_INVALIDARG;
    SecurityManager *obj=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*obj));
    if (!obj) { *out=NULL; return E_OUTOFMEMORY; }
    obj->vtbl=&security_vtbl; obj->refs=1; *out=(void *)obj; return S_OK;
}
__declspec(dllexport) HRESULT WINAPI CoInternetCreateZoneManager(IServiceProvider *provider,IInternetZoneManager **out,DWORD reserved) {
    (void)provider;
    if (!out||reserved) return E_INVALIDARG;
    ZoneManager *obj=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*obj));
    if (!obj) { *out=NULL; return E_OUTOFMEMORY; }
    obj->vtbl=&zone_vtbl; obj->refs=1; *out=(void *)obj; return S_OK;
}
