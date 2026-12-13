#include <windows.h>
#include <stdio.h>

int WINAPI WinMain(HINSTANCE instance, HINSTANCE previous, LPSTR args, int show) {
    if (!instance || previous || show != SW_SHOWDEFAULT || !args) return 1;
    if (MessageBoxA(NULL,"Hello from WinMain", "SF kernel",MB_OK) != IDOK) return 2;
    printf("MinGW WinMain received '%s' and displayed MessageBoxA\n",args);
    return 0;
}
