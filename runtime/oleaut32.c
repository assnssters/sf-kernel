#define WIN32_LEAN_AND_MEAN
#include <windows.h>
typedef struct IErrorInfo IErrorInfo;
__declspec(dllexport) HRESULT WINAPI GetErrorInfo(ULONG reserved,IErrorInfo **out) {
    if (reserved || !out) return E_INVALIDARG;
    *out=NULL; return S_FALSE;
}
