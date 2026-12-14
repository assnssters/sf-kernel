#include <windows.h>
__declspec(dllimport) LONG SfStats(void *,ULONG_PTR);
typedef struct { ULONG number,max,current,limit,max_idle,idle; } ProcessorPower;
__declspec(dllexport) LONG WINAPI CallNtPowerInformation(POWER_INFORMATION_LEVEL level,PVOID in,ULONG ni,PVOID out,ULONG no) {
    if (in || ni) return 0xc000000d;
    if (level==ProcessorInformation) {
        if (!out || no<sizeof(ProcessorPower)) return 0xc0000023;
        /* SF exposes one virtual CPU with a fixed guest reference clock. */
        ULONG mhz;
        LONG rc=SfStats(&mhz,4);
        if (rc) return rc;
        *(ProcessorPower *)out=(ProcessorPower){.max=mhz,.current=mhz,.limit=mhz};
        return 0;
    }
    if (level!=SystemBatteryState || !out || no<sizeof(SYSTEM_BATTERY_STATE)) return 0xc00000bb;
    *(SYSTEM_BATTERY_STATE *)out=(SYSTEM_BATTERY_STATE){.AcOnLine=TRUE}; return 0;
}
