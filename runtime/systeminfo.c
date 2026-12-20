#include <windows.h>
#include <winternl.h>

static void zero(void *buffer,ULONG length) {
    BYTE *p=buffer;
    while (length--) *p++=0;
}

NTSYSAPI NTSTATUS NTAPI NtQuerySystemInformation(SYSTEM_INFORMATION_CLASS cls,
        PVOID buffer,ULONG length,PULONG returned) {
    ULONG required=0;
    switch (cls) {
    case SystemBasicInformation: required=sizeof(SYSTEM_BASIC_INFORMATION); break;
    case SystemTimeOfDayInformation: required=sizeof(SYSTEM_TIMEOFDAY_INFORMATION); break;
    case SystemPerformanceInformation: required=sizeof(SYSTEM_PERFORMANCE_INFORMATION); break;
    case SystemProcessorPerformanceInformation: required=sizeof(SYSTEM_PROCESSOR_PERFORMANCE_INFORMATION); break;
    case SystemProcessInformation: required=sizeof(SYSTEM_PROCESS_INFORMATION); break;
    case SystemHandleInformation: required=sizeof(ULONG); break;
    default: return (NTSTATUS)0xc0000002;
    }
    if ((ULONG)cls==21) required=32; /* SystemFileCacheInformation */
    if (returned) *returned=required;
    if (!buffer || length<required) return (NTSTATUS)0xc0000004;
    zero(buffer,length);
    switch (cls) {
    case SystemBasicInformation: {
        SYSTEM_BASIC_INFORMATION *info=buffer;
        info->MaximumIncrement=156250;
        info->PhysicalPageSize=4096;
        info->NumberOfPhysicalPages=65536;
        info->HighestPhysicalPage=65535;
        info->AllocationGranularity=65536;
        info->LowestUserAddress=(ULONG_PTR)0x10000;
        info->HighestUserAddress=(ULONG_PTR)0x00007fffffffffff;
        info->ActiveProcessors=1;
        info->NumberOfProcessors=1;
        break;
    }
    case SystemProcessInformation: {
        ULONG pid;
        __asm__("movl %%gs:0x40,%0" : "=r"(pid));
        ((SYSTEM_PROCESS_INFORMATION *)buffer)->UniqueProcessId=(HANDLE)(ULONG_PTR)pid;
        break;
    }
    default:
        break;
    }
    return 0;
}

NTSTATUS NTAPI NtSetInformationProcess(HANDLE process,PROCESSINFOCLASS cls,PVOID info,ULONG length) {
    (void)cls;
    /* Wine's desktop-only admin-token request is a no-op for SF's single root account. */
    if (process==(HANDLE)(LONG_PTR)-1 && !info && !length) return 0;
    return (NTSTATUS)0xc0000002;
}
