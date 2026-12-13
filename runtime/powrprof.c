#include <windows.h>
__declspec(dllexport) LONG WINAPI CallNtPowerInformation(POWER_INFORMATION_LEVEL level,PVOID in,ULONG ni,PVOID out,ULONG no) {
    (void)in; (void)ni;
    if (level!=SystemBatteryState || !out || no<sizeof(SYSTEM_BATTERY_STATE)) return 0xc00000bb;
    *(SYSTEM_BATTERY_STATE *)out=(SYSTEM_BATTERY_STATE){.AcOnLine=TRUE}; return 0;
}
