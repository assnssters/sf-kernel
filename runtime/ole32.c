#define _OLE32_
#include <windows.h>
#include <objbase.h>

#define EXPORT __declspec(dllexport)

__declspec(dllexport) LPVOID WINAPI CoTaskMemAlloc(SIZE_T size) {
    return HeapAlloc(GetProcessHeap(),0,size);
}
__declspec(dllexport) void WINAPI CoTaskMemFree(LPVOID p) {
    if (p) HeapFree(GetProcessHeap(),0,p);
}
__declspec(dllexport) LPVOID WINAPI CoTaskMemRealloc(LPVOID p,SIZE_T size) {
    if (!p) return CoTaskMemAlloc(size);
    if (!size) { CoTaskMemFree(p); return NULL; }
    return HeapReAlloc(GetProcessHeap(),0,p,size);
}
__declspec(dllexport) HRESULT WINAPI CoInitialize(LPVOID reserved) {
    return reserved?E_INVALIDARG:S_OK;
}
__declspec(dllexport) HRESULT WINAPI CoInitializeEx(LPVOID reserved,DWORD model) {
    (void)model;
    return reserved?E_INVALIDARG:S_OK;
}
__declspec(dllexport) HRESULT WINAPI OleInitialize(LPVOID reserved) {
    return CoInitialize(reserved);
}
__declspec(dllexport) void WINAPI CoUninitialize(void) {}
__declspec(dllexport) void WINAPI OleUninitialize(void) {}
__declspec(dllexport) HRESULT WINAPI CoInitializeSecurity(PSECURITY_DESCRIPTOR descriptor,LONG services,
        SOLE_AUTHENTICATION_SERVICE *auth,void *reserved, DWORD level,DWORD impersonation,
        void *authlist,DWORD capabilities,void *context) {
    (void)descriptor; (void)services; (void)auth; (void)reserved; (void)level; (void)impersonation;
    (void)authlist; (void)capabilities; (void)context;
    return S_OK;
}

/* A single COM task allocator serves the process heap. */
typedef struct { void **vtbl; } Malloc;
static HRESULT WINAPI malloc_query(IMalloc *self,REFIID iid,void **out) {
    (void)self;
    if (!out) return E_INVALIDARG;
    if (!IsEqualIID(iid,&IID_IUnknown) && !IsEqualIID(iid,&IID_IMalloc)) { *out=NULL; return E_NOINTERFACE; }
    *out=self;
    return S_OK;
}
static ULONG WINAPI malloc_addref(IMalloc *self) { (void)self; return 2; }
static ULONG WINAPI malloc_release(IMalloc *self) { (void)self; return 1; }
static void *WINAPI malloc_alloc(IMalloc *self,SIZE_T size) { (void)self; return CoTaskMemAlloc(size); }
static void *WINAPI malloc_realloc(IMalloc *self,void *p,SIZE_T size) { (void)self; return CoTaskMemRealloc(p,size); }
static void WINAPI malloc_free(IMalloc *self,void *p) { (void)self; CoTaskMemFree(p); }
static SIZE_T WINAPI malloc_size(IMalloc *self,void *p) {
    (void)self;
    return p?HeapSize(GetProcessHeap(),0,p):0;
}
static int WINAPI malloc_did_alloc(IMalloc *self,void *p) { (void)self; return p?1:0; }
static void WINAPI malloc_heap_min(IMalloc *self,SIZE_T *min,SIZE_T *max) {
    (void)self; (void)min; (void)max;
}
static void WINAPI malloc_heap_commit(IMalloc *self,SIZE_T *commit,SIZE_T *total) {
    (void)self; (void)commit; (void)total;
}
static void *malloc_vtbl[]={malloc_query,malloc_addref,malloc_release,malloc_alloc,malloc_realloc,
    malloc_free,malloc_size,malloc_did_alloc,malloc_heap_min,malloc_heap_commit};
static Malloc task_malloc={malloc_vtbl};
EXPORT HRESULT WINAPI CoGetMalloc(DWORD reserved,LPMALLOC *out) {
    if (reserved || !out) return E_INVALIDARG;
    *out=(LPMALLOC)&task_malloc;
    return S_OK;
}
static int digit(unsigned c) {
    if (c>='0' && c<='9') return (int)(c-'0');
    if ((c|32)>='a' && (c|32)<='f') return (int)((c|32)-'a')+10;
    return -1;
}
EXPORT HRESULT WINAPI CLSIDFromString(LPCOLESTR text,LPCLSID id) {
    if (!text || !id) return E_INVALIDARG;
    if (*text=='{') text++;
    unsigned char bytes[16];
    for (int i=0;i<16;i++) {
        int hi=digit(text[0]),lo=digit(text[1]);
        if (hi<0 || lo<0) return CO_E_CLASSSTRING;
        bytes[i]=hi*16+lo;
        text+=2;
        if (i==3 || i==5 || i==7 || i==9) { if (*text!='-') return CO_E_CLASSSTRING; text++; }
    }
    id->Data1=(DWORD)bytes[0]<<24|(DWORD)bytes[1]<<16|(DWORD)bytes[2]<<8|bytes[3];
    id->Data2=(WORD)(bytes[4]<<8|bytes[5]);
    id->Data3=(WORD)(bytes[6]<<8|bytes[7]);
    for (int i=0;i<8;i++) id->Data4[i]=bytes[8+i];
    return S_OK;
}
EXPORT HRESULT WINAPI PropVariantClear(PROPVARIANT *value) {
    if (!value) return S_OK;
    switch (value->vt) {
    case VT_BSTR: if (value->bstrVal) SysFreeString(value->bstrVal); break;
    case VT_LPSTR: if (value->pszVal) CoTaskMemFree(value->pszVal); break;
    case VT_LPWSTR: if (value->pwszVal) CoTaskMemFree(value->pwszVal); break;
    case VT_BLOB: case VT_STREAM: case VT_STORAGE:
        if (value->blob.pBlobData) CoTaskMemFree(value->blob.pBlobData);
        break;
    case VT_DISPATCH: case VT_UNKNOWN:
        if (value->punkVal) value->punkVal->lpVtbl->Release(value->punkVal);
        break;
    default: break;
    }
    value->vt=VT_EMPTY;
    return S_OK;
}
