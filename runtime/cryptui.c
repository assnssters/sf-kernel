#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <prsht.h>
#include <cryptuiapi.h>

__declspec(dllexport) BOOL WINAPI CryptUIDlgCertMgr(PCCRYPTUI_CERT_MGR_STRUCT dialog) {
    if (!dialog || dialog->dwSize!=sizeof(*dialog)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    SetLastError(ERROR_NOT_SUPPORTED);
    return FALSE;
}
