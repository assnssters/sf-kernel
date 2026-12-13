#include <windows.h>
#include <stdio.h>

__declspec(dllimport) int plugin_status(void);
static DWORD WINAPI worker(void *result) {
    *(int *)result = plugin_status();
    return 0;
}
int main(void) {
    if (plugin_status() != 1101) return 1;
    int result = 0;
    HANDLE thread = CreateThread(NULL,0,worker,&result,0,NULL);
    if (!thread || WaitForSingleObject(thread,INFINITE) != WAIT_OBJECT_0 || !CloseHandle(thread)) return 2;
    if (result != 2102 || plugin_status() != 3101) return 3;
    printf("[pass] DLL ordinal import DllMain TLS main=%d worker=%d\n",plugin_status(),result);
    return 0;
}
