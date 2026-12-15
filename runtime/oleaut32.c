#define _OLEAUT32_
#define COBJMACROS
#include <windows.h>
#include <oleauto.h>
#define EXPORT __declspec(dllexport)
__declspec(dllexport) HRESULT WINAPI GetErrorInfo(ULONG reserved,IErrorInfo **out) {
    if (reserved || !out) return E_INVALIDARG;
    *out=NULL; return S_FALSE;
}
/* BSTR lengths are in bytes and may include embedded NULs. */
EXPORT BSTR WINAPI SysAllocStringLen(const OLECHAR *s,UINT len) {
    if (len>UINT_MAX/2) return NULL;
    DWORD *p=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(DWORD)+((SIZE_T)len+1)*2);
    if (!p) return NULL;
    *p=len*2;
    BSTR text=(void *)(p+1);
    if (s) for (UINT i=0;i<len;i++) text[i]=s[i];
    return text;
}
EXPORT BSTR WINAPI SysAllocString(const OLECHAR *s) { return s?SysAllocStringLen(s,lstrlenW(s)):NULL; }
EXPORT UINT WINAPI SysStringByteLen(BSTR s) { return s?((DWORD *)s)[-1]:0; }
EXPORT UINT WINAPI SysStringLen(BSTR s) { return SysStringByteLen(s)/2; }
EXPORT void WINAPI SysFreeString(BSTR s) { if (s) HeapFree(GetProcessHeap(),0,(DWORD *)s-1); }

/* Single-dimensional, fixed-size arrays of owned BSTRs. */
EXPORT SAFEARRAY *WINAPI SafeArrayCreateVector(VARTYPE type,LONG lower,ULONG count) {
    if (type!=VT_BSTR || (LONGLONG)lower+count-1>LONG_MAX || (!count && lower==LONG_MIN)) return NULL;
    SAFEARRAY *a=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,sizeof(*a)+count*sizeof(BSTR));
    if (a) {
        a->cDims=1; a->fFeatures=FADF_BSTR|FADF_FIXEDSIZE;
        a->cbElements=sizeof(BSTR); a->pvData=a+1;
        a->rgsabound[0]=(SAFEARRAYBOUND){count,lower};
    }
    return a;
}
EXPORT HRESULT WINAPI SafeArrayGetUBound(SAFEARRAY *a,UINT dim,LONG *out) {
    if (!a || !out) return E_INVALIDARG;
    if (!dim || dim>a->cDims) return DISP_E_BADINDEX;
    SAFEARRAYBOUND b=a->rgsabound[a->cDims-dim];
    *out=b.lLbound+b.cElements-1;
    return S_OK;
}
static HRESULT element(SAFEARRAY *a,LONG *index,BSTR **p) {
    if (!a || !index || a->cDims!=1 || !(a->fFeatures&FADF_BSTR) || a->cbElements!=sizeof(BSTR)) return E_INVALIDARG;
    ULONG offset=(ULONG)*index-a->rgsabound[0].lLbound;
    if (offset>=a->rgsabound[0].cElements) return DISP_E_BADINDEX;
    *p=(BSTR *)a->pvData+offset;
    return S_OK;
}
static HRESULT copy_string(BSTR *dest,BSTR src) {
    *dest=src?SysAllocStringLen(src,SysStringLen(src)):NULL;
    return src && !*dest?E_OUTOFMEMORY:S_OK;
}
EXPORT HRESULT WINAPI SafeArrayGetElement(SAFEARRAY *a,LONG *index,void *out) {
    if (!out) return E_INVALIDARG;
    BSTR *p;
    HRESULT hr=element(a,index,&p);
    return FAILED(hr)?hr:copy_string(out,*p);
}
EXPORT HRESULT WINAPI SafeArrayPutElement(SAFEARRAY *a,LONG *index,void *value) {
    BSTR *p,copy;
    HRESULT hr=element(a,index,&p);
    if (SUCCEEDED(hr)) hr=copy_string(&copy,value);
    if (SUCCEEDED(hr)) { SysFreeString(*p); *p=copy; }
    return hr;
}
EXPORT HRESULT WINAPI SafeArrayDestroy(SAFEARRAY *a) {
    if (!a) return S_OK;
    if (a->cLocks) return DISP_E_ARRAYISLOCKED;
    if (a->cDims!=1 || !(a->fFeatures&FADF_BSTR) || a->pvData!=a+1) return E_NOTIMPL;
    for (ULONG i=0;i<a->rgsabound[0].cElements;i++) SysFreeString(((BSTR *)a->pvData)[i]);
    HeapFree(GetProcessHeap(),0,a);
    return S_OK;
}
EXPORT void WINAPI VariantInit(VARIANTARG *v) { V_VT(v)=VT_EMPTY; }
EXPORT HRESULT WINAPI VariantClear(VARIANTARG *v) {
    if (!v) return E_INVALIDARG;
    if (!(V_VT(v)&VT_BYREF)) {
        if (V_VT(v)&VT_ARRAY) {
            HRESULT hr=SafeArrayDestroy(V_ARRAY(v));
            if (FAILED(hr)) return hr;
        } else if (V_VT(v)==VT_BSTR) SysFreeString(V_BSTR(v));
        else if (V_VT(v)==VT_UNKNOWN && V_UNKNOWN(v)) IUnknown_Release(V_UNKNOWN(v));
        else if (V_VT(v)==VT_DISPATCH && V_DISPATCH(v)) IDispatch_Release(V_DISPATCH(v));
        else if (V_VT(v)>VT_UINT) return DISP_E_BADVARTYPE;
    }
    VariantInit(v);
    return S_OK;
}
