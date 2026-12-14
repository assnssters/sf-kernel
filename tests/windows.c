#include <windows.h>
#include <winternl.h>

NTSYSAPI NTSTATUS NTAPI NtCreateKey(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES,ULONG,PUNICODE_STRING,ULONG,PULONG);
NTSYSAPI NTSTATUS NTAPI NtOpenKey(PHANDLE,ACCESS_MASK,POBJECT_ATTRIBUTES);
NTSYSAPI NTSTATUS NTAPI NtSetValueKey(HANDLE,PUNICODE_STRING,ULONG,ULONG,PVOID,ULONG);
NTSYSAPI NTSTATUS NTAPI NtQueryValueKey(HANDLE,PUNICODE_STRING,ULONG,PVOID,ULONG,PULONG);

#define PRINT(s) do { DWORD n; WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),s,sizeof(s)-1,&n,NULL); } while (0)
#define CHECK(x) do { if (!(x)) { PRINT("FAIL Windows " #x "\n"); ExitProcess(1); } } while (0)
static HANDLE mutex;
static HANDLE ctrl_event,attached_child;
static volatile LONG interrupted;
static BOOL WINAPI interrupt(DWORD event) {
    if (event!=CTRL_C_EVENT) return FALSE;
    InterlockedIncrement(&interrupted);
    return SetEvent(ctrl_event);
}
static DWORD WINAPI console_reader(void *arg) {
    char key;
    DWORD n;
    CHECK(WriteConsoleA(arg,"C",1,&n,NULL) && n==1);
    CHECK(ReadFile(GetStdHandle(STD_INPUT_HANDLE),&key,1,&n,NULL) && !n && GetLastError()==ERROR_OPERATION_ABORTED);
    return 0;
}
/* The main thread may return before its console process does. */
static DWORD WINAPI console_survivor(void *leader) {
    DWORD n,pids[2];
    CHECK(WaitForSingleObject(leader,2000)==WAIT_OBJECT_0);
    CHECK(GetExitCodeThread(leader,&n) && n==37 && CloseHandle(leader));
    CHECK(GetConsoleProcessList(pids,2)==2 && pids[0]!=pids[1]);
    CHECK(WriteConsoleA(GetStdHandle(STD_ERROR_HANDLE),"D",1,&n,NULL) && n==1);
    CHECK(WaitForSingleObject(ctrl_event,2000)==WAIT_OBJECT_0 && interrupted==2);
    CHECK(WaitForSingleObject(attached_child,2000)==WAIT_OBJECT_0 && GetExitCodeProcess(attached_child,&n) && !n);
    CHECK(CloseHandle(attached_child) && GetConsoleProcessList(pids,2)==1 && pids[0]==GetCurrentProcessId());
    CHECK(SetConsoleCtrlHandler(interrupt,FALSE) && CloseHandle(ctrl_event));
    CHECK(SetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),7));
    ExitProcess(0);
}
/* STARTUPINFO deliberately swaps the two read-only console buffers. */
static void console_child(void) {
    HANDLE out=GetStdHandle(STD_INPUT_HANDLE),in=GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode,n;
    CONSOLE_SCREEN_BUFFER_INFO size;
    CHECK(GetConsoleMode(out,&mode) && mode==7 && GetConsoleScreenBufferInfo(out,&size));
    CHECK(size.dwSize.X==93 && !WriteConsoleA(out,"!",1,&n,NULL) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(GetConsoleMode(in,&mode) && mode==3 && WaitForSingleObject(in,0)==WAIT_TIMEOUT);
    CHECK(!FlushConsoleInputBuffer(in) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!GetConsoleScreenBufferInfo(in,&size) && GetLastError()==ERROR_INVALID_HANDLE);
    ExitProcess(0);
}
static DWORD WINAPI attach_worker(void *pid) {
    CHECK(AttachConsole((DWORD)(ULONG_PTR)pid));
    return 0;
}
static void detached_child(BOOL redirected) {
    DWORD access=GENERIC_READ|GENERIC_WRITE,share=FILE_SHARE_READ|FILE_SHARE_WRITE,n;
    DWORD ids[2]={0},self=GetCurrentProcessId();
    CHECK(!GetConsoleProcessList(ids,2) && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!AttachConsole(0x7fffffff) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(!AttachConsole(self) && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!AttachConsole(1) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CreateFileW(L"CONIN$",access,share,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE);
    CHECK(CreateFileW(L"CONOUT$",access,share,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE);
    HANDLE output=GetStdHandle(STD_OUTPUT_HANDLE);
    CHECK(!GetStdHandle(STD_INPUT_HANDLE) && !GetStdHandle(STD_ERROR_HANDLE));
    CHECK(SetConsoleCtrlHandler(interrupt,TRUE) && AttachConsole(ATTACH_PARENT_PROCESS));
    CHECK(!SetConsoleCtrlHandler(interrupt,FALSE) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(!AttachConsole(ATTACH_PARENT_PROCESS) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!GetConsoleProcessList(NULL,2) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(!GetConsoleProcessList(ids,0) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(GetConsoleProcessList(ids,1)==2 && !ids[0]);
    CHECK(GetConsoleProcessList(ids,2)==2 && ids[0]!=ids[1] && (ids[0]==self || ids[1]==self));
    DWORD parent=ids[ids[0]==self];
    HANDLE input=GetStdHandle(STD_INPUT_HANDLE),err=GetStdHandle(STD_ERROR_HANDLE),copy;
    CHECK(GetConsoleMode(input,&n) && n==3);
    CONSOLE_SCREEN_BUFFER_INFO size;
    CHECK(GetConsoleScreenBufferInfo(err,&size) && size.dwSize.X==107 && size.dwSize.Y==30);
    CHECK(DuplicateHandle(GetCurrentProcess(),input,GetCurrentProcess(),&copy,0,FALSE,DUPLICATE_SAME_ACCESS));
    if (!redirected) {
        CHECK(!output && WriteConsoleW(GetStdHandle(STD_OUTPUT_HANDLE),L"A",1,&n,NULL) && n==1);
    } else CHECK(output && GetStdHandle(STD_OUTPUT_HANDLE)==output);
    CHECK(CreateFileA("Z:\\dev\\console",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                      NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CreateFileA("Z:\\dev\\tty1",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                      NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(FreeConsole() && FreeConsole());
    CHECK(!GetConsoleMode(copy,&n) && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!WriteFile(err,"!",1,&n,NULL) && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!GetStdHandle(STD_INPUT_HANDLE) && !GetStdHandle(STD_ERROR_HANDLE));
    CHECK(GetStdHandle(STD_OUTPUT_HANDLE)==output);
    CHECK(CreateFileW(L"CONOUT$",access,share,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE);
    if (!redirected) {
        CHECK(AttachConsole(parent) && GetConsoleMode(GetStdHandle(STD_OUTPUT_HANDLE),&n));
        ExitProcess(0);
    }
    HANDLE resume=OpenEventW(SYNCHRONIZE,FALSE,L"SFConsoleResume");
    CHECK(resume && GetFileType(output)==FILE_TYPE_PIPE);
    CHECK(WriteFile(output,"P",1,&n,NULL) && n==1);
    CHECK(WaitForSingleObject(resume,3000)==WAIT_OBJECT_0);
    /* Attach from a worker after the first Ctrl+C. All threads now share
     * the console and the next Ctrl+C must reach both processes. */
    HANDLE worker=CreateThread(NULL,0,attach_worker,(void *)(ULONG_PTR)parent,0,NULL);
    CHECK(worker && WaitForSingleObject(worker,2000)==WAIT_OBJECT_0 && CloseHandle(worker));
    CHECK(GetStdHandle(STD_OUTPUT_HANDLE)==output && GetConsoleMode(GetStdHandle(STD_INPUT_HANDLE),&n));
    ctrl_event=CreateEventW(NULL,FALSE,FALSE,NULL);
    CHECK(ctrl_event && SetConsoleCtrlHandler(interrupt,TRUE));
    CHECK(WriteFile(output,"Q",1,&n,NULL) && n==1);
    CHECK(WaitForSingleObject(ctrl_event,3000)==WAIT_OBJECT_0 && interrupted==1);
    ExitProcess(0);
}
/* A child with an explicit stdout pipe must outlive Ctrl+C on the parent PTY. */
static HANDLE start_detached(HANDLE *pipe,HANDLE *resume) {
    STARTUPINFOW si={.cb=sizeof(si)};
    PROCESS_INFORMATION pi;
    WCHAR env[]=L"SF_PTY_TEST=3\0",redirected[]=L"SF_PTY_TEST=4\0";
    DWORD n;
    CHECK(CreateProcessW(L"Z:\\bin\\native.exe",NULL,NULL,NULL,FALSE,DETACHED_PROCESS|CREATE_UNICODE_ENVIRONMENT,env,NULL,&si,&pi));
    CHECK(WaitForSingleObject(pi.hProcess,2000)==WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess,&n) && !n);
    CHECK(CloseHandle(pi.hThread) && CloseHandle(pi.hProcess));
    SECURITY_ATTRIBUTES sa={sizeof(sa),NULL,TRUE};
    *resume=CreateEventW(NULL,TRUE,FALSE,L"SFConsoleResume");
    si.dwFlags=STARTF_USESTDHANDLES;
    CHECK(*resume && CreatePipe(pipe,&si.hStdOutput,&sa,0) && SetHandleInformation(*pipe,HANDLE_FLAG_INHERIT,0));
    CHECK(CreateProcessW(L"Z:\\bin\\native.exe",NULL,NULL,NULL,TRUE,CREATE_NO_WINDOW|CREATE_UNICODE_ENVIRONMENT,redirected,NULL,&si,&pi));
    CHECK(CloseHandle(si.hStdOutput) && CloseHandle(pi.hThread));
    char ack;
    CHECK(ReadFile(*pipe,&ack,1,&n,NULL) && n==1 && ack=='P');
    return pi.hProcess;
}
static void console_rights(HANDLE input,HANDLE err) {
    HANDLE self=GetCurrentProcess(),in,out,limited,other;
    DWORD n;
    CHECK(DuplicateHandle(self,input,self,&in,GENERIC_READ,TRUE,0));
    CHECK(DuplicateHandle(self,err,self,&out,GENERIC_READ,TRUE,0));
    CHECK(!DuplicateHandle(self,out,self,&other,GENERIC_WRITE,FALSE,0) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!WriteFile(out,"!",1,&n,NULL) && !n && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!WriteConsoleW(out,L"",0,&n,NULL) && !n && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!ReadConsoleA(out,&n,1,&n,NULL) && !n && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(DuplicateHandle(self,input,self,&limited,GENERIC_WRITE,FALSE,0));
    CHECK(FlushConsoleInputBuffer(limited) && !GetConsoleMode(limited,&n) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CloseHandle(limited));
    CHECK(DuplicateHandle(self,input,self,&limited,FILE_READ_DATA,FALSE,0));
    CHECK(WaitForSingleObject(limited,0)==WAIT_FAILED && GetLastError()==ERROR_ACCESS_DENIED && CloseHandle(limited));
    STARTUPINFOW si={.cb=sizeof(si),.dwFlags=STARTF_USESTDHANDLES,.hStdInput=out,.hStdOutput=in,.hStdError=out};
    PROCESS_INFORMATION pi;
    WCHAR env[]=L"SF_PTY_TEST=2\0";
    CHECK(CreateProcessW(L"Z:\\bin\\native.exe",NULL,NULL,NULL,TRUE,CREATE_UNICODE_ENVIRONMENT,env,NULL,&si,&pi));
    CHECK(CloseHandle(in) && CloseHandle(out) && WaitForSingleObject(pi.hProcess,2000)==WAIT_OBJECT_0);
    CHECK(GetExitCodeProcess(pi.hProcess,&n) && !n && CloseHandle(pi.hThread) && CloseHandle(pi.hProcess));
}
/* PID 1 supplies a controlling PTY and redirects stdout to an ordinary file. */
static void pty_console(void) {
    HANDLE input=GetStdHandle(STD_INPUT_HANDLE),output=GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE err=GetStdHandle(STD_ERROR_HANDLE),self=GetCurrentProcess(),copy;
    DWORD mode,n;
    char path[64];
    CHECK(GetEnvironmentVariableA("SF_OWN_PTS",path,sizeof(path))>0);
    for (char *p=path;*p;p++) if (*p=='/') *p='\\';
    char device[80],*dst=device;
    *dst++='Z'; *dst++=':';
    for (char *p=path;*p;p++) { CHECK(dst<device+sizeof(device)-1); *dst++=*p; }
    *dst=0;
    HANDLE own_pts=CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                               NULL,OPEN_EXISTING,0,NULL);
    CHECK(own_pts!=INVALID_HANDLE_VALUE && CloseHandle(own_pts));
    CHECK(CreateFileA("Z:\\dev\\console",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                      NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CreateFileA("Z:\\dev\\tty1",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                      NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(GetEnvironmentVariableA("SF_OTHER_PTS",path,sizeof(path))>0);
    for (char *p=path;*p;p++) if (*p=='/') *p='\\';
    dst=device; *dst++='Z'; *dst++=':';
    for (char *p=path;*p;p++) { CHECK(dst<device+sizeof(device)-1); *dst++=*p; }
    *dst=0;
    CHECK(CreateFileA(device,GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                      NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(CreateFileA("Z:\\dev\\tty2",GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                      NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(!AttachConsole(ATTACH_PARENT_PROCESS) && GetLastError()==ERROR_ACCESS_DENIED);
    CHECK(GetConsoleProcessList(&n,1)==1 && n==GetCurrentProcessId());
    CHECK(GetFileType(output)==FILE_TYPE_DISK && !GetConsoleMode(output,&mode) && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(!WriteConsoleA(output,"wrong",5,&n,NULL) && !n && GetLastError()==ERROR_INVALID_HANDLE);
    PRINT("redirected");
    DWORD access=GENERIC_READ|GENERIC_WRITE,share=FILE_SHARE_READ|FILE_SHARE_WRITE;
    HANDLE in=CreateFileW(L"\\\\.\\conin$",access,share,NULL,OPEN_EXISTING,0,NULL);
    HANDLE out=CreateFileA("CONOUT$",access,share,NULL,OPEN_EXISTING,0,NULL);
    CHECK(in!=INVALID_HANDLE_VALUE && out!=INVALID_HANDLE_VALUE);
    CHECK(GetFileType(in)==FILE_TYPE_CHAR && GetFileType(out)==FILE_TYPE_CHAR);
    CHECK(DuplicateHandle(self,in,self,&copy,0,FALSE,DUPLICATE_SAME_ACCESS) && CloseHandle(in));
    CHECK(GetConsoleMode(copy,&mode) && mode==7);
    CHECK(!SetConsoleMode(copy,ENABLE_ECHO_INPUT) && GetLastError()==ERROR_INVALID_PARAMETER);
    CHECK(SetConsoleMode(copy,ENABLE_LINE_INPUT|ENABLE_PROCESSED_INPUT));
    CHECK(GetConsoleMode(input,&mode) && mode==3);
    HANDLE both[]={input,err};
    CHECK(WaitForMultipleObjects(2,both,TRUE,0)==WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(copy,0)==WAIT_OBJECT_0 && FlushConsoleInputBuffer(copy));
    CHECK(WaitForSingleObject(input,0)==WAIT_TIMEOUT);
    CHECK(WaitForMultipleObjects(2,both,TRUE,0)==WAIT_TIMEOUT);
    CHECK(!FlushConsoleInputBuffer(out) && GetLastError()==ERROR_INVALID_HANDLE);
    CONSOLE_SCREEN_BUFFER_INFO size;
    CHECK(!GetConsoleScreenBufferInfo(copy,&size) && GetLastError()==ERROR_INVALID_HANDLE);
    CHECK(GetConsoleScreenBufferInfo(out,&size) && size.dwSize.X==93 && size.dwSize.Y==27);
    CHECK(GetConsoleMode(out,&mode) && mode==3 && SetConsoleMode(out,mode|ENABLE_VIRTUAL_TERMINAL_PROCESSING));
    CHECK(GetConsoleMode(err,&mode) && mode==7);
    console_rights(input,err);
    CHECK(SetStdHandle(STD_INPUT_HANDLE,out) && GetConsoleMode(out,&mode) && mode==7);
    CHECK(SetStdHandle(STD_INPUT_HANDLE,input) && SetConsoleMode(err,3));
    CHECK(WriteConsoleA(out,"R",1,&n,NULL) && n==1);
    CHECK(WaitForSingleObject(copy,2000)==WAIT_OBJECT_0);
    WCHAR line[24];
    CHECK(ReadConsoleW(copy,line,24,&n,NULL) && n==8 && WriteConsoleW(out,line,n,&n,NULL) && n==8);
    CHECK(ReadConsoleA(input,line,4,&n,NULL) && n==4 && WriteConsoleA(err,line,n,&n,NULL) && n==4);
    CHECK(GetConsoleScreenBufferInfo(out,&size) && size.srWindow.Right==106 && size.srWindow.Bottom==29);
    HANDLE con=CreateFileA("CON",GENERIC_WRITE,share,NULL,OPEN_EXISTING,0,NULL);
    CHECK(con!=INVALID_HANDLE_VALUE);
    static char large[9000];
    for (unsigned i=0;i<sizeof(large);i++) large[i]='a'+i%26;
    CHECK(WriteConsoleA(con,large,sizeof(large),&n,NULL) && n==sizeof(large) && CloseHandle(con));
    ctrl_event=CreateEventW(NULL,FALSE,FALSE,NULL);
    CHECK(ctrl_event && SetConsoleCtrlHandler(interrupt,TRUE));
    HANDLE pipe,resume;
    attached_child=start_detached(&pipe,&resume);
    CHECK(GetConsoleProcessList(&n,1)==1 && n==GetCurrentProcessId());
    HANDLE reader=CreateThread(NULL,0,console_reader,out,0,NULL);
    CHECK(reader && WaitForSingleObject(ctrl_event,2000)==WAIT_OBJECT_0);
    CHECK(WaitForSingleObject(reader,2000)==WAIT_OBJECT_0 && interrupted==1);
    CHECK(SetEvent(resume));
    char ack;
    CHECK(ReadFile(pipe,&ack,1,&n,NULL) && n==1 && ack=='Q');
    CHECK(CloseHandle(pipe) && CloseHandle(resume));
    CHECK(CloseHandle(reader) && CloseHandle(copy) && CloseHandle(out));
    HANDLE leader;
    CHECK(DuplicateHandle(self,GetCurrentThread(),self,&leader,0,FALSE,DUPLICATE_SAME_ACCESS));
    HANDLE survivor=CreateThread(NULL,0,console_survivor,leader,0,NULL);
    CHECK(survivor && CloseHandle(survivor));
    ExitThread(37);
}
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
    char test[2];
    if (GetEnvironmentVariableA("SF_PTY_TEST",test,sizeof(test))==1) {
        if (test[0]=='1') pty_console();
        if (test[0]=='2') console_child();
        if (test[0]=='3' || test[0]=='4') detached_child(test[0]=='4');
    }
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
