#include <windows.h>
__declspec(dllexport) BOOL WINAPI CreateEnvironmentBlock(LPVOID *out,HANDLE token,BOOL inherit) {
    (void)inherit;
    if (token || !out) { SetLastError(ERROR_NOT_SUPPORTED); return FALSE; }
    *out=GetEnvironmentStringsW(); return !!*out;
}
__declspec(dllexport) BOOL WINAPI DestroyEnvironmentBlock(LPVOID p) { return FreeEnvironmentStringsW(p); }
