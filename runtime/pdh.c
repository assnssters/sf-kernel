#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#define EXPORT __declspec(dllexport)
EXPORT PDH_STATUS WINAPI PdhOpenQueryA(LPCSTR source,DWORD_PTR arg,PDH_HQUERY *out) {
    (void)arg;
    if (source || !out) return PDH_INVALID_ARGUMENT;
    *out=LocalAlloc(LPTR,8); return *out?0:PDH_MEMORY_ALLOCATION_FAILURE;
}
EXPORT PDH_STATUS WINAPI PdhCloseQuery(PDH_HQUERY q) { return q && !LocalFree(q)?0:PDH_INVALID_HANDLE; }
EXPORT PDH_STATUS WINAPI PdhAddEnglishCounterW(PDH_HQUERY q,LPCWSTR path,DWORD_PTR data,PDH_HCOUNTER *out) {
    (void)q; (void)path; (void)data; (void)out; return PDH_CSTATUS_NO_COUNTER;
}
EXPORT PDH_STATUS WINAPI PdhCollectQueryData(PDH_HQUERY q) { (void)q; return PDH_NO_DATA; }
EXPORT PDH_STATUS WINAPI PdhGetFormattedCounterValue(PDH_HCOUNTER c,DWORD flags,LPDWORD type,PPDH_FMT_COUNTERVALUE val) {
    (void)c; (void)flags; (void)type; (void)val; return PDH_INVALID_HANDLE;
}
EXPORT PDH_STATUS WINAPI PdhRemoveCounter(PDH_HCOUNTER c) { (void)c; return PDH_INVALID_HANDLE; }
EXPORT PDH_STATUS WINAPI PdhEnumObjectsA(LPCSTR src,LPCSTR host,LPSTR names,LPDWORD n,DWORD level,BOOL refresh) {
    (void)src; (void)host; (void)names; (void)n; (void)level; (void)refresh; return PDH_NO_DATA;
}
