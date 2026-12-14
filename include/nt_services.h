/* SF service numbers. The user-mode call signatures follow the AMD64 NT ABI. */
#define NT_SERVICES(X) \
    X(NtWaitForSingleObject, 0x04) \
    X(NtReadFile, 0x06) \
    X(NtWriteFile, 0x08) \
    X(NtClose, 0x0f) \
    X(NtOpenKey, 0x12) \
    X(NtQueryValueKey, 0x17) \
    X(NtAllocateVirtualMemory, 0x18) \
    X(NtFreeVirtualMemory, 0x1e) \
    X(NtTerminateProcess, 0x2c) \
    X(NtTerminateThread, 0x53) \
    X(NtCreateFile, 0x55) \
    X(NtCreateThreadEx, 0xc1) \
    X(NtCreateMutant, 0x9e) \
    X(NtReleaseMutant, 0x20) \
    X(NtCreateKey, 0x1d) \
    X(NtSetValueKey, 0x60) \
    X(NtQueryInformationThread, 0x25) \
    X(NtQueryVirtualMemory, 0x23) \
    X(NtProtectVirtualMemory, 0x50) \
    X(NtDelayExecution, 0x34) \
    X(NtUserMessageBox, 0x1001) \
    X(NtUserCreateWindowEx, 0x1002) \
    X(NtUserShowWindow, 0x1003) \
    X(NtUserDrawText, 0x1004) \
    X(NtUserDestroyWindow, 0x1005)
