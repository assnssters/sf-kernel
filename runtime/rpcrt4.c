#define _RPCRT4_
#include <windows.h>
#include <rpc.h>

#define EXPORT __declspec(dllexport)

EXPORT RPC_STATUS RPC_ENTRY UuidCreate(UUID *uuid) {
    static volatile LONG sequence;
    if (!uuid) return RPC_S_INVALID_ARG;
    ULONG n=(ULONG)__atomic_add_fetch(&sequence,1,__ATOMIC_RELAXED);
    uuid->Data1=n;
    uuid->Data2=0x5346;
    uuid->Data3=0x4000;
    uuid->Data4[0]=0x80;
    uuid->Data4[1]=0;
    uuid->Data4[2]=0;
    uuid->Data4[3]=0;
    uuid->Data4[4]=0;
    uuid->Data4[5]=0;
    uuid->Data4[6]=0;
    uuid->Data4[7]=(BYTE)GetCurrentProcessId();
    return RPC_S_OK;
}
