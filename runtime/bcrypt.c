#include <windows.h>
#include <bcrypt.h>
__declspec(dllimport) LONG SfRandom(void *,SIZE_T);
__declspec(dllexport) BOOL WINAPI ProcessPrng(PBYTE buf,SIZE_T n) {
    return !n || !SfRandom(buf,n);
}
__declspec(dllexport) NTSTATUS WINAPI BCryptGenRandom(BCRYPT_ALG_HANDLE alg,PUCHAR dst,ULONG size,ULONG flags) {
    if (alg || !(flags&BCRYPT_USE_SYSTEM_PREFERRED_RNG)) return 0xc000000d;
    return ProcessPrng(dst,size)?0:0xc0000001;
}
