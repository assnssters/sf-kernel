#define PSAPI_VERSION 1
#include <windows.h>
#include <psapi.h>
__declspec(dllimport) DWORD WINAPI K32GetModuleFileNameExW(HANDLE,HMODULE,LPWSTR,DWORD);
__declspec(dllimport) BOOL WINAPI K32GetProcessMemoryInfo(HANDLE,PPROCESS_MEMORY_COUNTERS,DWORD);
__declspec(dllimport) BOOL WINAPI K32GetPerformanceInfo(PPERFORMANCE_INFORMATION,DWORD);
__declspec(dllexport) DWORD WINAPI GetModuleFileNameExW(HANDLE h,HMODULE m,LPWSTR out,DWORD len) {
    return K32GetModuleFileNameExW(h,m,out,len);
}
__declspec(dllexport) BOOL WINAPI GetProcessMemoryInfo(HANDLE h,PPROCESS_MEMORY_COUNTERS out,DWORD n) {
    return K32GetProcessMemoryInfo(h,out,n);
}
__declspec(dllexport) BOOL WINAPI GetPerformanceInfo(PPERFORMANCE_INFORMATION out,DWORD n) {
    return K32GetPerformanceInfo(out,n);
}
