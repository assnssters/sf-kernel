#define _OLE32_
#include <windows.h>
#include <objbase.h>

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
