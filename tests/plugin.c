#include <windows.h>

/* Inspect the actual PE TLS template through the TEB, independent of GCC emutls. */
extern DWORD _tls_index;
extern char _tls_start;
static DWORD initial __attribute__((section(".tls$B"))) = 42;
static DWORD *tls_word(void) {
    char **slots;
    __asm__("movq %%gs:0x58,%0" : "=r"(slots));
    return (DWORD *)(slots[_tls_index] + ((ULONG_PTR)&initial - (ULONG_PTR)&_tls_start));
}
static void NTAPI on_tls(void *module, DWORD reason, void *reserved) {
    (void)module; (void)reserved;
    DWORD *word = tls_word();
    if (reason == DLL_PROCESS_ATTACH || reason == DLL_THREAD_ATTACH) {
        if (*word == 42) *word = 100 + reason;
    }
}
static PIMAGE_TLS_CALLBACK callback __attribute__((section(".CRT$XLB"),used)) = on_tls;
static volatile int phase;
BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, void *reserved) {
    (void)instance; (void)reserved;
    DWORD *word = tls_word();
    if (reason == DLL_PROCESS_ATTACH && *word == 101) phase = 1;
    if (reason == DLL_THREAD_ATTACH && phase == 1 && *word == 102) phase = 2;
    if (reason == DLL_THREAD_DETACH && phase == 2 && *word == 102) phase = 3;
    if (reason == DLL_PROCESS_DETACH && phase == 3 && *word == 101) {
        const char text[] = "[pass] DLL process detach\n";
        DWORD written;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),text,sizeof(text)-1,&written,NULL);
    }
    return TRUE;
}
int plugin_status(void) {
    return phase * 1000 + *tls_word();
}
