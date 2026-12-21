#define _MPR_
#include <windows.h>
#include <winnetwk.h>

#define EXPORT __declspec(dllexport)

/* Network neighbourhood dialogs and provider errors have no backing service
 * in SF: the local filesystem is the only namespace, so the dialogs report
 * cancellation and provider calls report that no network is present. */
EXPORT DWORD WINAPI WNetConnectionDialog(HWND owner,DWORD type) {
    (void)owner; (void)type;
    SetLastError(ERROR_CANCELLED);
    return ERROR_CANCELLED;
}

EXPORT DWORD WINAPI WNetDisconnectDialog(HWND owner,DWORD type) {
    (void)owner; (void)type;
    SetLastError(ERROR_CANCELLED);
    return ERROR_CANCELLED;
}

EXPORT DWORD WINAPI WNetGetLastErrorW(LPDWORD code,LPWSTR description,DWORD size,LPWSTR provider,DWORD provider_size) {
    if (code) *code=ERROR_NOT_SUPPORTED;
    if (description && size) description[0]=0;
    if (provider && provider_size) provider[0]=0;
    return ERROR_NOT_SUPPORTED;
}
