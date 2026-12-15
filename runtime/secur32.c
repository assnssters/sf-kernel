#define SECURITY_WIN32
#include <windows.h>
#include <secext.h>

__declspec(dllexport) BOOLEAN SEC_ENTRY GetUserNameExW(EXTENDED_NAME_FORMAT format,LPWSTR out,PULONG size) {
    if (!size) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (format!=NameSamCompatible && format!=NameDisplay) { SetLastError(ERROR_NONE_MAPPED); return FALSE; }
    WCHAR name[MAX_COMPUTERNAME_LENGTH+1+257];
    DWORD user=257,domain=0;
    if (format==NameSamCompatible) {
        domain=MAX_COMPUTERNAME_LENGTH+1;
        if (!GetComputerNameW(name,&domain)) return FALSE;
        name[domain++]='\\';
    }
    if (!GetUserNameW(name+domain,&user)) return FALSE;
    if (!out || *size<domain+user) {
        *size=domain+user; SetLastError(ERROR_MORE_DATA); return FALSE;
    }
    lstrcpyW(out,name); *size=domain+user-1;
    return TRUE;
}
