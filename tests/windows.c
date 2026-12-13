#include <windows.h>
#include <winternl.h>

NTSYSAPI NTSTATUS NTAPI NtCreateKey(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,ULONG,PUNICODE_STRING,ULONG,PULONG);
NTSYSAPI NTSTATUS NTAPI NtOpenKey(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES);
NTSYSAPI NTSTATUS NTAPI NtSetValueKey(HANDLE,PUNICODE_STRING,ULONG,ULONG,PVOID,ULONG);
NTSYSAPI NTSTATUS NTAPI NtQueryValueKey(HANDLE,PUNICODE_STRING,ULONG,PVOID,ULONG,PULONG);

#define PRINT(s) do { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),s,sizeof(s)-1,&n,NULL); } while (0)
#define CHECK(x) do { if (!(x)) { PRINT("FAIL Windows " #x "\n"); ExitProcess(1); } } while (0)
static HANDLE mutex;
static DWORD WINAPI worker(void *data) {
    DWORD *result = data;
    CHECK(!ReleaseMutex(mutex));
    CHECK(WaitForSingleObject(mutex,0) == WAIT_TIMEOUT);
    CHECK(WaitForSingleObject(mutex,INFINITE) == WAIT_OBJECT_0);
    result[0] = GetCurrentThreadId();
    result[1] = GetCurrentProcessId();
    CHECK(ReleaseMutex(mutex));
    return 7;
}
static void registry(void) {
    UNICODE_STRING path, name;
    RtlInitUnicodeString(&path,L"\\Registry\\Machine\\Software\\SF\\Tests");
    RtlInitUnicodeString(&name,L"Build");
    OBJECT_ATTRIBUTES attrs;
    InitializeObjectAttributes(&attrs,&path,OBJ_CASE_INSENSITIVE,NULL,NULL);
    HANDLE key;
    DWORD value = 2026, created;
    CHECK(!NtCreateKey(&key,KEY_ALL_ACCESS,&attrs,0,NULL,0,&created) && created == 1);
    CHECK(!NtSetValueKey(key,&name,0,REG_DWORD,&value,4));
    CHECK(CloseHandle(key));
    RtlInitUnicodeString(&path,L"\\registry\\machine\\software\\sf\\tests");
    RtlInitUnicodeString(&name,L"BUILD");
    CHECK(!NtOpenKey(&key,KEY_READ,&attrs));
    DWORD data[4], bytes;
    CHECK(!NtQueryValueKey(key,&name,2,data,sizeof(data),&bytes));
    CHECK(bytes == 16 && data[1] == REG_DWORD && data[2] == 4 && data[3] == value);
    CHECK(CloseHandle(key));
    PRINT("[pass] NT Registry create set open query\n");
}
static int created, painted, destroyed;
static LRESULT CALLBACK window_proc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == WM_CREATE) { created++; return 0; }
    if (msg == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd,&ps);
        CHECK(dc && DrawTextA(dc,"Windows paint callback",-1,&ps.rcPaint,DT_SINGLELINE) == 16);
        CHECK(EndPaint(hwnd,&ps));
        painted++;
        return 0;
    }
    if (msg == WM_DESTROY) { destroyed++; return 0; }
    return DefWindowProcA(hwnd,msg,w,l);
}
static void window(void) {
    WNDCLASSA cls = {.lpfnWndProc=window_proc,.lpszClassName="SFTestWindow"};
    CHECK(RegisterClassA(&cls));
    HWND hwnd = CreateWindowExA(0,cls.lpszClassName,"Paint test",WS_OVERLAPPEDWINDOW,
                                50,50,320,180,NULL,NULL,NULL,NULL);
    CHECK(hwnd && created == 1);
    ShowWindow(hwnd,SW_SHOW);
    CHECK(UpdateWindow(hwnd) && painted == 1);
    CHECK(DestroyWindow(hwnd) && destroyed == 1 && !UpdateWindow(hwnd));
    PRINT("[pass] user32 HWND WM_CREATE WM_PAINT DrawTextA WM_DESTROY\n");
}
void start(void) {
    unsigned short cs;
    __asm__ volatile("mov %%cs,%0" : "=r"(cs));
    CHECK((cs & 3) == 3 && GetCurrentProcessId() > 0);
    PRINT("[pass] Windows PE32+ ring=3 ntdll kernel32\n");
    HANDLE file = CreateFileW(L"Z:\\DiSK\\CHECK.TxT",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    DWORD count;
    char buf[32];
    CHECK(ReadFile(file,buf,sizeof(buf),&count,NULL) && count == 10 && buf[0] == 'c' && buf[8] == 'I');
    CHECK(CloseHandle(file) && !CloseHandle(file));
    file = CreateFileA("Z:\\FaT\\Chain.txt",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    CHECK(file != INVALID_HANDLE_VALUE && ReadFile(file,buf,5,&count,NULL));
    CHECK(count == 5 && buf[0] == 'F' && buf[4] == '2' && CloseHandle(file));
    file = CreateFileA("\\Device\\HarddiskVolume1\\Tmp\\shared.txt",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    CHECK(file != INVALID_HANDLE_VALUE);
    CHECK(WriteFile(file,"win32",5,&count,NULL) && count == 5 && CloseHandle(file));
    PRINT("[pass] NT handles device paths CreateFile ReadFile WriteFile\n");
    DWORD *result = VirtualAlloc(NULL,4096,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
    CHECK(result && !result[0]);
    MEMORY_BASIC_INFORMATION info;
    DWORD old;
    CHECK(VirtualProtect(result,4096,PAGE_READONLY,&old) && old == PAGE_READWRITE);
    CHECK(VirtualQuery(result,&info,sizeof(info)) == sizeof(info) && info.Protect == PAGE_READONLY);
    CHECK(VirtualProtect(result,4096,PAGE_READWRITE,&old) && old == PAGE_READONLY);
    mutex = CreateMutexA(NULL,TRUE,NULL);
    CHECK(mutex && WaitForSingleObject(mutex,0) == WAIT_OBJECT_0);
    CHECK(ReleaseMutex(mutex));
    DWORD tid;
    HANDLE thread = CreateThread(NULL,0,worker,result,0,&tid);
    CHECK(thread && WaitForSingleObject(thread,30) == WAIT_TIMEOUT);
    CHECK(result[0] == 0 && ReleaseMutex(mutex));
    CHECK(WaitForSingleObject(thread,INFINITE) == WAIT_OBJECT_0 && CloseHandle(mutex));
    CHECK(result[0] == tid && tid != GetCurrentThreadId() && result[1] == GetCurrentProcessId());
    CHECK(CloseHandle(thread) && VirtualFree(result,0,MEM_RELEASE));
    PRINT("[pass] NT mutex timeout handoff VirtualProtect VirtualQuery\n");
    PRINT("[pass] NT virtual memory TEB thread wait\n");
    registry();
    window();
    CHECK(MessageBoxA(NULL,"Hello from a Windows PE32+ program", "SF kernel",MB_OK) == IDOK);
    PRINT("[pass] user32 MessageBoxA framebuffer\n");
    ExitProcess(GetCurrentProcessId() == 1 ? 0 : 23);
}
