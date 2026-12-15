#include <windows.h>
#include <bcrypt.h>
#include <string.h>

typedef DWORD ulong32;
typedef ULONGLONG ulong64;
enum { CRYPT_OK, CRYPT_INVALID_ARG, CRYPT_HASH_OVERFLOW };
#define LTC_SMALL_CODE
#define LTC_ARGCHK(test) do { if (!(test)) return CRYPT_INVALID_ARG; } while (0)
#define MIN min
#define XMEMCPY memcpy
#define RORc(x,n) (((x)>>(n))|((x)<<(32-(n))))
#define LOAD32H(x,p) do { memcpy(&(x),p,4); (x)=__builtin_bswap32(x); } while (0)
#define STORE32H(x,p) do { DWORD v=__builtin_bswap32(x); memcpy(p,&v,4); } while (0)
#define STORE64H(x,p) do { ULONGLONG v=__builtin_bswap64(x); memcpy(p,&v,8); } while (0)
#include "../third_party/wine/sha256.inc"

__declspec(dllexport) NTSTATUS WINAPI BCryptHash(BCRYPT_ALG_HANDLE alg,PUCHAR secret,ULONG secret_len,
                                               PUCHAR data,ULONG len,PUCHAR out,ULONG size) {
    /* BCRYPT_SHA256_ALG_HANDLE is the predefined Windows 10 pseudo-handle. */
    if (alg!=(BCRYPT_ALG_HANDLE)0x41 || secret || secret_len) return 0xc00000bb;
    if ((!data && len) || !out) return 0xc000000d;
    if (size<32) return 0xc0000023;
    hash_state state;
    if (sha256_init(&state) || (len && sha256_process(&state,data,len)) || sha256_done(&state,out)) return 0xc0000001;
    return 0;
}
__declspec(dllimport) LONG SfRandom(void *,SIZE_T);
__declspec(dllexport) BOOL WINAPI ProcessPrng(PBYTE buf,SIZE_T n) {
    return !n || !SfRandom(buf,n);
}
__declspec(dllexport) NTSTATUS WINAPI BCryptGenRandom(BCRYPT_ALG_HANDLE alg,PUCHAR dst,ULONG size,ULONG flags) {
    if (alg || !(flags&BCRYPT_USE_SYSTEM_PREFERRED_RNG)) return 0xc000000d;
    return ProcessPrng(dst,size)?0:0xc0000001;
}
