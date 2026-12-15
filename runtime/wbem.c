/* Synchronous, read-only local CIM provider. SF has one CPU, at most one
 * network interface and no swap or Windows hotfix database. */
#define _OLE32_
#define CONST_VTABLE
#include <winsock2.h>
#include <iphlpapi.h>
#include <winternl.h>
#include <wbemcli.h>
#include <cpuid.h>

NTSYSAPI NTSTATUS NTAPI RtlGetVersion(PRTL_OSVERSIONINFOW);
__declspec(dllimport) LONG SfStats(void *,ULONG_PTR);

enum Class { COMPUTER, OS, CPU, NIC, HOTFIX, PAGEFILE, UNKNOWN_CLASS };
static enum Class class_id(LPCWSTR name) {
    static const WCHAR *const classes[]={L"Win32_ComputerSystem",L"Win32_OperatingSystem",
        L"Win32_Processor",L"Win32_NetworkAdapterConfiguration",L"Win32_QuickFixEngineering",L"Win32_PageFileUsage"};
    for (unsigned i=0;name && i<ARRAYSIZE(classes);i++) if (!lstrcmpiW(name,classes[i])) return i;
    return UNKNOWN_CLASS;
}

typedef struct { IWbemLocator iface; LONG refs; } Locator;
typedef struct { IWbemServices iface; LONG refs; } Services;
typedef struct { IWbemClassObject iface; LONG refs; enum Class id; } Instance;
typedef struct { IEnumWbemClassObject iface; LONG refs; enum Class id; ULONG count,pos; } Enumerator;

#define COM_OBJECT(T,I) \
    static const I##Vtbl T##_vtbl; \
    static T *T##_new(void) { \
        T *p=CoTaskMemAlloc(sizeof(*p)); \
        if (p) *p=(T){.iface={&T##_vtbl},.refs=1}; \
        return p; \
    } \
    static ULONG WINAPI T##_add(I *self) { return InterlockedIncrement(&((T *)self)->refs); } \
    static ULONG WINAPI T##_release(I *self) { \
        ULONG n=InterlockedDecrement(&((T *)self)->refs); \
        if (!n) CoTaskMemFree(self); \
        return n; \
    } \
    static HRESULT WINAPI T##_query(I *self,REFIID iid,void **out) { \
        if (!out) return E_POINTER; \
        *out=NULL; \
        if (!iid || (!IsEqualIID(iid,&IID_##I) && !IsEqualIID(iid,&IID_IUnknown))) return E_NOINTERFACE; \
        *out=self; T##_add(self); return S_OK; \
    }
COM_OBJECT(Locator,IWbemLocator)
COM_OBJECT(Services,IWbemServices)
COM_OBJECT(Instance,IWbemClassObject)
COM_OBJECT(Enumerator,IEnumWbemClassObject)

__declspec(dllexport) HRESULT WINAPI CoCreateInstance(REFCLSID cls,IUnknown *outer,DWORD context,REFIID iid,void **out) {
    if (!out) return E_POINTER;
    *out=NULL;
    if (!cls || !iid) return E_INVALIDARG;
    if (!(context&CLSCTX_INPROC_SERVER) || !IsEqualCLSID(cls,&CLSID_WbemLocator)) return REGDB_E_CLASSNOTREG;
    if (outer) return CLASS_E_NOAGGREGATION;
    Locator *obj=Locator_new();
    if (!obj) return E_OUTOFMEMORY;
    HRESULT hr=Locator_query(&obj->iface,iid,out);
    Locator_release(&obj->iface);
    return hr;
}

static HRESULT WINAPI connect_server(IWbemLocator *,BSTR path,BSTR user,BSTR password,BSTR,LONG,BSTR authority,
                                     IWbemContext *,IWbemServices **out) {
    if (!out) return E_POINTER;
    *out=NULL;
    if (!path || (lstrcmpiW(path,L"ROOT\\CIMV2") && lstrcmpiW(path,L"\\\\.\\ROOT\\CIMV2")))
        return WBEM_E_INVALID_NAMESPACE;
    if ((user && *user) || (password && *password) || (authority && *authority)) return WBEM_E_LOCAL_CREDENTIALS;
    Services *obj=Services_new();
    if (!obj) return E_OUTOFMEMORY;
    *out=&obj->iface;
    return S_OK;
}

static HRESULT adapter(IP_ADAPTER_ADDRESSES **out) {
    ULONG size=0;
    *out=NULL;
    if (GetAdaptersAddresses(AF_INET,0,NULL,NULL,&size)!=ERROR_BUFFER_OVERFLOW) return WBEM_E_NOT_FOUND;
    IP_ADAPTER_ADDRESSES *p=CoTaskMemAlloc(size);
    if (!p) return E_OUTOFMEMORY;
    if (GetAdaptersAddresses(AF_INET,0,NULL,p,&size)) { CoTaskMemFree(p); return WBEM_E_NOT_FOUND; }
    *out=p;
    return S_OK;
}

static HRESULT instance_count(enum Class id,ULONG *count) {
    if (id==UNKNOWN_CLASS) return WBEM_E_INVALID_CLASS;
    *count=id!=HOTFIX && id!=PAGEFILE;
    if (id==NIC) {
        IP_ADAPTER_ADDRESSES *p;
        HRESULT hr=adapter(&p);
        if (hr==E_OUTOFMEMORY) return hr;
        *count=p!=NULL;
        CoTaskMemFree(p);
    }
    return S_OK;
}
static HRESULT instance(enum Class id,IWbemClassObject **out) {
    Instance *p=Instance_new();
    if (!p) return E_OUTOFMEMORY;
    p->id=id; *out=&p->iface;
    return S_OK;
}
static HRESULT WINAPI get_object(IWbemServices *,BSTR path,LONG flags,IWbemContext *,IWbemClassObject **out,
                                 IWbemCallResult **result) {
    if (result) *result=NULL;
    if (!out) return E_POINTER;
    *out=NULL;
    if (flags&WBEM_FLAG_RETURN_IMMEDIATELY) return WBEM_E_NOT_SUPPORTED;
    enum Class id=class_id(path);
    ULONG n;
    HRESULT hr=instance_count(id,&n);
    if (FAILED(hr)) return hr;
    return n?instance(id,out):(HRESULT)WBEM_E_NOT_FOUND;
}
static HRESULT WINAPI enumerate(IWbemServices *,BSTR path,LONG,IWbemContext *,IEnumWbemClassObject **out) {
    if (!out) return E_POINTER;
    *out=NULL;
    enum Class id=class_id(path);
    ULONG n;
    HRESULT hr=instance_count(id,&n);
    if (FAILED(hr)) return hr;
    Enumerator *p=Enumerator_new();
    if (!p) return E_OUTOFMEMORY;
    p->id=id; p->count=n; *out=&p->iface;
    return S_OK;
}
static HRESULT WINAPI reset(IEnumWbemClassObject *self) { ((Enumerator *)self)->pos=0; return S_OK; }
static HRESULT WINAPI skip(IEnumWbemClassObject *self,LONG,ULONG n) {
    Enumerator *p=(void *)self;
    ULONG step=min(n,p->count-p->pos);
    p->pos+=step;
    return step==n?S_OK:S_FALSE;
}
static HRESULT WINAPI next(IEnumWbemClassObject *self,LONG,ULONG n,IWbemClassObject **out,ULONG *returned) {
    Enumerator *p=(void *)self;
    if (!returned || (n && !out)) return E_POINTER;
    *returned=0;
    while (*returned<n && p->pos<p->count) {
        HRESULT hr=instance(p->id,out+*returned);
        if (FAILED(hr)) return hr;
        p->pos++; (*returned)++;
    }
    return *returned==n?S_OK:S_FALSE;
}
static HRESULT WINAPI clone_enum(IEnumWbemClassObject *self,IEnumWbemClassObject **out) {
    if (!out) return E_POINTER;
    *out=NULL;
    Enumerator *p=Enumerator_new(),*src=(void *)self;
    if (!p) return E_OUTOFMEMORY;
    p->id=src->id; p->pos=src->pos; p->count=src->count; *out=&p->iface;
    return S_OK;
}

static HRESULT string(VARIANT *v,LPCWSTR text) {
    if (!(V_BSTR(v)=SysAllocString(text))) return E_OUTOFMEMORY;
    V_VT(v)=VT_BSTR;
    return S_OK;
}
#define PROPERTY(s) (!lstrcmpiW(name,L##s))
static HRESULT network(LPCWSTR name,VARIANT *v,CIMTYPE *type) {
    IP_ADAPTER_ADDRESSES *nic;
    HRESULT hr=adapter(&nic);
    if (FAILED(hr)) return hr;
    if (PROPERTY("Description")) hr=string(v,nic->Description);
    else if (PROPERTY("DHCPEnabled")) {
        *type=CIM_BOOLEAN; V_VT(v)=VT_BOOL;
        V_BOOL(v)=nic->Flags&IP_ADAPTER_DHCP_ENABLED?VARIANT_TRUE:VARIANT_FALSE;
    } else if (PROPERTY("IPAddress")) {
        *type=CIM_STRING|CIM_FLAG_ARRAY;
        IP_ADAPTER_UNICAST_ADDRESS *a=nic->FirstUnicastAddress;
        SAFEARRAY *array=SafeArrayCreateVector(VT_BSTR,0,a?1:0);
        if (!array) hr=E_OUTOFMEMORY;
        else {
            if (a) {
                WCHAR ip[16];
                const BYTE *b=(void *)&((SOCKADDR_IN *)a->Address.lpSockaddr)->sin_addr;
                wsprintfW(ip,L"%u.%u.%u.%u",b[0],b[1],b[2],b[3]);
                BSTR value=SysAllocString(ip);
                LONG index=0;
                hr=value?SafeArrayPutElement(array,&index,value):E_OUTOFMEMORY;
                SysFreeString(value);
            }
            if (FAILED(hr)) SafeArrayDestroy(array);
            else { V_VT(v)=VT_ARRAY|VT_BSTR; V_ARRAY(v)=array; }
        }
    } else hr=WBEM_E_NOT_FOUND;
    CoTaskMemFree(nic);
    return hr;
}
static HRESULT processor(LPCWSTR name,VARIANT *v,CIMTYPE *type) {
    unsigned a,b,c,d;
    WCHAR buf[80];
    if (PROPERTY("MaxClockSpeed")) {
        ULONG mhz=0;
        *type=CIM_UINT32;
        if (SfStats(&mhz,4)) V_VT(v)=VT_NULL;
        else { V_VT(v)=VT_I4; V_I4(v)=mhz; }
        return S_OK;
    }
    if (PROPERTY("Manufacturer")) {
        __cpuid(0,a,b,c,d);
        unsigned vendor[]={b,d,c,0};
        MultiByteToWideChar(CP_ACP,0,(char *)vendor,-1,buf,ARRAYSIZE(buf));
    } else if (PROPERTY("Caption") || PROPERTY("Name")) {
        if (__get_cpuid_max(0x80000000,NULL)<0x80000004) return string(v,L"x86-64");
        unsigned brand[13]={0};
        for (unsigned i=0;i<12;i+=4) __cpuid(0x80000002+i/4,brand[i],brand[i+1],brand[i+2],brand[i+3]);
        MultiByteToWideChar(CP_ACP,0,(char *)brand,-1,buf,ARRAYSIZE(buf));
    } else return WBEM_E_NOT_FOUND;
    return string(v,buf);
}
static HRESULT property(enum Class id,LPCWSTR name,VARIANT *v,CIMTYPE *type) {
    WCHAR text[128];
    DWORD size=ARRAYSIZE(text);
    *type=CIM_STRING;
    if (id==NIC) return network(name,v,type);
    if (id==CPU) return processor(name,v,type);
    if (id==COMPUTER) {
        if (PROPERTY("SystemType")) return string(v,L"x64-based PC");
        if (PROPERTY("Name") && GetComputerNameW(text,&size)) return string(v,text);
        return WBEM_E_NOT_FOUND;
    }
    if (id!=OS) return WBEM_E_NOT_FOUND;
    if (PROPERTY("Caption")) return string(v,L"SF Kernel (Windows ABI)");
    if (PROPERTY("WindowsDirectory")) return string(v,L"C:\\Windows");
    if (PROPERTY("SystemDirectory")) return string(v,L"C:\\Windows\\System32");
    if (PROPERTY("Locale")) return string(v,L"0409");
    if (PROPERTY("RegisteredUser") && GetUserNameW(text,&size)) return string(v,text);
    if (PROPERTY("Version")) {
        RTL_OSVERSIONINFOW info={.dwOSVersionInfoSize=sizeof(info)};
        if (RtlGetVersion(&info)) return WBEM_E_FAILED;
        wsprintfW(text,L"%u.%u.%u",info.dwMajorVersion,info.dwMinorVersion,info.dwBuildNumber);
    } else if (PROPERTY("LastBootUpTime")) {
        FILETIME ft;
        SYSTEMTIME t;
        GetSystemTimeAsFileTime(&ft);
        ULARGE_INTEGER time={.LowPart=ft.dwLowDateTime,.HighPart=ft.dwHighDateTime};
        time.QuadPart-=GetTickCount64()*10000;
        ft=(FILETIME){time.LowPart,time.HighPart};
        if (!FileTimeToSystemTime(&ft,&t)) return WBEM_E_FAILED;
        *type=CIM_DATETIME;
        wsprintfW(text,L"%04u%02u%02u%02u%02u%02u.%03u000+000",t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds);
    } else {
        MEMORYSTATUSEX m={.dwLength=sizeof(m)};
        if (!GlobalMemoryStatusEx(&m)) return WBEM_E_FAILED;
        ULONGLONG kb;
        if (PROPERTY("FreePhysicalMemory")) kb=m.ullAvailPhys/1024;
        else if (PROPERTY("TotalVisibleMemorySize")) kb=m.ullTotalPhys/1024;
        else if (PROPERTY("FreeVirtualMemory")) kb=m.ullAvailPageFile/1024;
        else if (PROPERTY("TotalVirtualMemorySize")) kb=m.ullTotalPageFile/1024;
        else return WBEM_E_NOT_FOUND;
        *type=CIM_UINT64;
        WCHAR *p=text+ARRAYSIZE(text);
        *--p=0;
        do { *--p='0'+kb%10; kb/=10; } while (kb);
        return string(v,p);
    }
    return string(v,text);
}
static HRESULT WINAPI get(IWbemClassObject *self,LPCWSTR name,LONG flags,VARIANT *v,CIMTYPE *type,LONG *flavor) {
    if (!name || flags || (!v && !type && !flavor)) return WBEM_E_INVALID_PARAMETER;
    VARIANT value={0};
    CIMTYPE kind;
    HRESULT hr=property(((Instance *)self)->id,name,&value,&kind);
    if (FAILED(hr)) return hr;
    if (v) *v=value; else VariantClear(&value);
    if (type) *type=kind;
    if (flavor) *flavor=0;
    return S_OK;
}

/* Keep every COM slot callable, even for unsupported async and write methods. */
#define UNSUPPORTED(fn,...) static HRESULT WINAPI fn(__VA_ARGS__) { return WBEM_E_NOT_SUPPORTED; }
#define SERVICE(fn,...) UNSUPPORTED(fn,IWbemServices *,__VA_ARGS__)
SERVICE(open_namespace,BSTR,LONG,IWbemContext *,IWbemServices **,IWbemCallResult **)
SERVICE(cancel,IWbemObjectSink *)
SERVICE(sink,LONG,IWbemObjectSink **)
SERVICE(async_path,BSTR,LONG,IWbemContext *,IWbemObjectSink *)
SERVICE(put,IWbemClassObject *,LONG,IWbemContext *,IWbemCallResult **)
SERVICE(async_put,IWbemClassObject *,LONG,IWbemContext *,IWbemObjectSink *)
SERVICE(remove_path,BSTR,LONG,IWbemContext *,IWbemCallResult **)
SERVICE(classes,BSTR,LONG,IWbemContext *,IEnumWbemClassObject **)
SERVICE(query,BSTR,BSTR,LONG,IWbemContext *,IEnumWbemClassObject **)
SERVICE(async_query,BSTR,BSTR,LONG,IWbemContext *,IWbemObjectSink *)
SERVICE(method,BSTR,BSTR,LONG,IWbemContext *,IWbemClassObject *,IWbemClassObject **,IWbemCallResult **)
SERVICE(async_method,BSTR,BSTR,LONG,IWbemContext *,IWbemClassObject *,IWbemObjectSink *)
UNSUPPORTED(async_next,IEnumWbemClassObject *,ULONG,IWbemObjectSink *)
#define OBJECT(fn,...) UNSUPPORTED(fn,IWbemClassObject *,##__VA_ARGS__)
OBJECT(qualifiers,IWbemQualifierSet **)
OBJECT(set_property,LPCWSTR,LONG,VARIANT *,CIMTYPE)
OBJECT(named,LPCWSTR)
OBJECT(names,LPCWSTR,LONG,VARIANT *,SAFEARRAY **)
OBJECT(begin,LONG)
OBJECT(next_property,LONG,BSTR *,VARIANT *,CIMTYPE *,LONG *)
OBJECT(end)
OBJECT(named_qualifiers,LPCWSTR,IWbemQualifierSet **)
OBJECT(clone_object,IWbemClassObject **)
OBJECT(text,LONG,BSTR *)
OBJECT(spawn,LONG,IWbemClassObject **)
OBJECT(compare,LONG,IWbemClassObject *)
OBJECT(origin,LPCWSTR,BSTR *)
OBJECT(get_method,LPCWSTR,LONG,IWbemClassObject **,IWbemClassObject **)
OBJECT(put_method,LPCWSTR,LONG,IWbemClassObject *,IWbemClassObject *)
OBJECT(next_method,LONG,BSTR *,IWbemClassObject **,IWbemClassObject **)
#define UNKNOWN(T) T##_query,T##_add,T##_release
static const IWbemLocatorVtbl Locator_vtbl={UNKNOWN(Locator),connect_server};
static const IWbemServicesVtbl Services_vtbl={UNKNOWN(Services),open_namespace,cancel,sink,get_object,async_path,
    put,async_put,remove_path,async_path,classes,async_path,put,async_put,remove_path,async_path,enumerate,async_path,
    query,async_query,query,async_query,method,async_method};
static const IEnumWbemClassObjectVtbl Enumerator_vtbl={UNKNOWN(Enumerator),reset,next,async_next,clone_enum,skip};
static const IWbemClassObjectVtbl Instance_vtbl={UNKNOWN(Instance),qualifiers,get,set_property,named,names,begin,
    next_property,end,named_qualifiers,clone_object,text,spawn,spawn,compare,origin,named,get_method,put_method,
    named,begin,next_method,end,named_qualifiers,origin};
