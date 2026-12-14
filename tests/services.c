/* A separate MinGW service and controller in one image. The test installs
 * the service under a different path to exercise inherited policy labels. */
#include <winsock2.h>
#include <windows.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { DWORD e=GetLastError(); printf("SCM failure %d: %s (error %lu)\n",__LINE__,#x,e); ExitProcess(1); } } while (0)
#define ERROR_IS(x,e) CHECK(!(x) && GetLastError()==(e))
#define HOST "\"Z:\\worker host.exe\""
#define COMMAND HOST " --host \"fixed value\""
static SERVICE_STATUS_HANDLE handle;
static HANDLE done;
static DWORD main_thread;
static BOOL accept_shutdown;

static void report(DWORD state) {
    SERVICE_STATUS s={.dwServiceType=SERVICE_WIN32_OWN_PROCESS,.dwCurrentState=state};
    if (state==SERVICE_RUNNING || state==SERVICE_PAUSED) s.dwControlsAccepted=SERVICE_ACCEPT_STOP|SERVICE_ACCEPT_PAUSE_CONTINUE;
    if (accept_shutdown && state==SERVICE_RUNNING) s.dwControlsAccepted|=SERVICE_ACCEPT_SHUTDOWN;
    if (state==SERVICE_START_PENDING || state==SERVICE_STOP_PENDING) { s.dwCheckPoint=1; s.dwWaitHint=1000; }
    CHECK(SetServiceStatus(handle,&s));
}
static DWORD WINAPI handler(DWORD code,DWORD event,void *data,void *context) {
    CHECK(GetCurrentThreadId()!=main_thread && context==&done && !event && !data);
    switch (code) {
    case SERVICE_CONTROL_PAUSE: report(SERVICE_PAUSED); break;
    case SERVICE_CONTROL_CONTINUE: report(SERVICE_RUNNING); break;
    case SERVICE_CONTROL_INTERROGATE: break;
    case SERVICE_CONTROL_STOP: report(SERVICE_STOP_PENDING); CHECK(SetEvent(done)); break;
    case 128: return ERROR_NOT_SUPPORTED;
    case 129: ExitProcess(37);
    case 130: Sleep(30500); return ERROR_NOT_SUPPORTED;
    default: return ERROR_INVALID_SERVICE_CONTROL;
    }
    return 0;
}
static void WINAPI service_main(DWORD argc,LPWSTR *argv) {
    main_thread=GetCurrentThreadId();
    CHECK(argc==3 && !wcscmp(argv[0],L"Probe") && !wcscmp(argv[1],L"Việt Nam 🌏") && !*argv[2]);
    handle=RegisterServiceCtrlHandlerExW(argv[0],handler,&done);
    CHECK(handle);
    report(SERVICE_START_PENDING);
    WCHAR cwd[128];
    CHECK(GetCurrentDirectoryW(128,cwd) && !wcscmp(cwd,L"C:\\Windows\\System32"));
    WSADATA data;
    CHECK(!WSAStartup(0x202,&data));
    CHECK(socket(AF_INET,SOCK_DGRAM,0)==INVALID_SOCKET && WSAGetLastError()==WSAEACCES);
    done=CreateEventW(NULL,TRUE,FALSE,NULL);
    CHECK(done);
    report(SERVICE_RUNNING);
    CHECK(WaitForSingleObject(done,INFINITE)==WAIT_OBJECT_0);
    CloseHandle(done);
    report(SERVICE_STOPPED);
}
static void WINAPI simple(DWORD code) {
    if (code==SERVICE_CONTROL_SHUTDOWN && accept_shutdown) {
        report(SERVICE_STOP_PENDING);
        Sleep(100);
        HANDLE f=CreateFileA("Z:\\shutdown.txt",GENERIC_WRITE,0,NULL,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,NULL);
        DWORD n;
        CHECK(f!=INVALID_HANDLE_VALUE && WriteFile(f,"SHUTDOWN",8,&n,NULL) && n==8 && CloseHandle(f));
        CHECK(SetEvent(done));
    }
    if (code==SERVICE_CONTROL_STOP) CHECK(SetEvent(done));
}
static void WINAPI service_a(DWORD argc,LPSTR *argv) {
    accept_shutdown=!strcmp(argv[0],"Probe") && argc==1;
    if (!strncmp(argv[0],"StopOnly",8)) CHECK(argc==1);
    else CHECK(!strcmp(argv[0],"Probe") && (accept_shutdown || (argc==2 && !strcmp(argv[1],"reboot"))));
    handle=RegisterServiceCtrlHandlerA(argv[0],simple);
    CHECK(handle);
    WSADATA data;
    CHECK(!WSAStartup(0x202,&data));
    CHECK(socket(AF_INET,SOCK_DGRAM,0)==INVALID_SOCKET && WSAGetLastError()==WSAEACCES);
    CHECK(!VirtualAlloc(NULL,4096,MEM_COMMIT|MEM_RESERVE,PAGE_EXECUTE_READWRITE));
    done=CreateEventA(NULL,TRUE,FALSE,NULL);
    CHECK(done);
    report(SERVICE_RUNNING);
    CHECK(WaitForSingleObject(done,INFINITE)==WAIT_OBJECT_0);
    CloseHandle(done);
    report(SERVICE_STOPPED);
}
static SC_HANDLE create(SC_HANDLE manager,const char *name,DWORD start,const char *command) {
    return CreateServiceA(manager,name,NULL,SERVICE_ALL_ACCESS,SERVICE_WIN32_OWN_PROCESS,start,
                          SERVICE_ERROR_NORMAL,command,NULL,NULL,NULL,NULL,NULL);
}
static BOOL configure(SC_HANDLE h,DWORD start,const char *command) {
    return ChangeServiceConfigA(h,SERVICE_NO_CHANGE,start,SERVICE_NO_CHANGE,command,NULL,NULL,NULL,NULL,NULL,NULL);
}
static DWORD status(SC_HANDLE h,DWORD target,DWORD expected) {
    SERVICE_STATUS_PROCESS s;
    DWORD start=GetTickCount(),needed;
    for (;;) {
        CHECK(QueryServiceStatusEx(h,SC_STATUS_PROCESS_INFO,(BYTE *)&s,sizeof(s),&needed));
        if (s.dwCurrentState==target) break;
        if (s.dwCurrentState==SERVICE_STOPPED || GetTickCount()-start>5000) {
            printf("unexpected state %lu, exit %lu\n",s.dwCurrentState,s.dwWin32ExitCode);
            ExitProcess(1);
        }
        Sleep(10);
    }
    CHECK(s.dwWin32ExitCode==expected && (target==SERVICE_STOPPED?!s.dwProcessId:s.dwProcessId!=0));
    return s.dwProcessId;
}
static void limited(SC_HANDLE h) {
    SERVICE_STATUS s;
    CHECK(QueryServiceStatus(h,&s));
    ERROR_IS(StartServiceA(h,0,NULL),ERROR_ACCESS_DENIED);
    ERROR_IS(ControlService(h,SERVICE_CONTROL_STOP,&s),ERROR_ACCESS_DENIED);
    ERROR_IS(configure(h,SERVICE_DISABLED,NULL),ERROR_ACCESS_DENIED);
    ERROR_IS(DeleteService(h),ERROR_ACCESS_DENIED);
}
static DWORD WINAPI stalled_start(void *service) {
    ERROR_IS(StartServiceA(service,0,NULL),ERROR_SERVICE_REQUEST_TIMEOUT);
    return 0;
}
static void timeouts(SC_HANDLE manager) {
    SC_HANDLE slow=create(manager,"Slow",SERVICE_DEMAND_START,HOST " --stall");
    SC_HANDLE h=create(manager,"Probe",SERVICE_DEMAND_START,COMMAND);
    LPCWSTR args[]={L"Việt Nam 🌏",L""};
    CHECK(slow && h && StartServiceW(h,2,args));
    status(h,SERVICE_RUNNING,0);
    HANDLE thread=CreateThread(NULL,0,stalled_start,slow,0,NULL);
    CHECK(thread);
    SERVICE_STATUS reply;
    ERROR_IS(ControlService(h,130,&reply),ERROR_SERVICE_REQUEST_TIMEOUT);
    /* The original handler will return an error during this second request. */
    CHECK(ControlService(h,SERVICE_CONTROL_INTERROGATE,&reply) && reply.dwCurrentState==SERVICE_RUNNING);
    CHECK(WaitForSingleObject(thread,5000)==WAIT_OBJECT_0 && CloseHandle(thread));
    status(slow,SERVICE_STOPPED,ERROR_SERVICE_REQUEST_TIMEOUT);
    CHECK(DeleteService(slow) && CloseServiceHandle(slow));
    CHECK(ControlService(h,SERVICE_CONTROL_STOP,&reply));
    status(h,SERVICE_STOPPED,0);
    CHECK(DeleteService(h) && CloseServiceHandle(h));
    puts("[pass] startup timeout, control timeout and a new request after a late reply");
}
static void install(SC_HANDLE m) {
    SERVICE_TABLE_ENTRYW table[]={{L"Probe",service_main},{NULL,NULL}};
    ERROR_IS(StartServiceCtrlDispatcherW(table),ERROR_FAILED_SERVICE_CONTROLLER_CONNECT);
    SC_HANDLE view=OpenSCManagerW(L"localhost",NULL,SC_MANAGER_CONNECT);
    CHECK(view);
    ERROR_IS(create(view,"Probe",SERVICE_DEMAND_START,COMMAND),ERROR_ACCESS_DENIED);
    ERROR_IS(create(m,"Probe",SERVICE_SYSTEM_START,COMMAND),ERROR_NOT_SUPPORTED);
    SC_HANDLE h=CreateServiceW(m,L"Probe",L"Dịch vụ 🌏",GENERIC_ALL,SERVICE_WIN32_OWN_PROCESS,
                               SERVICE_DISABLED,SERVICE_ERROR_NORMAL,L"C:\\Apps\\missing.exe",NULL,NULL,NULL,NULL,NULL);
    CHECK(h);
    ERROR_IS(create(m,"PROBE",SERVICE_DEMAND_START,COMMAND),ERROR_SERVICE_EXISTS);
    SC_HANDLE read=OpenServiceA(view,"pRoBe",SERVICE_QUERY_STATUS);
    CHECK(read);
    limited(read);
    DWORD needed,count,cursor=0;
    ERROR_IS(QueryServiceConfigA(read,NULL,0,&needed),ERROR_ACCESS_DENIED);
    ERROR_IS(EnumServicesStatusExA(view,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_STATE_ALL,NULL,0,&needed,&count,NULL,NULL),ERROR_ACCESS_DENIED);
    CHECK(CloseServiceHandle(read) && CloseServiceHandle(view));
    ERROR_IS(StartServiceW(h,0,NULL),ERROR_SERVICE_DISABLED);
    CHECK(configure(h,SERVICE_DEMAND_START,NULL));
    ERROR_IS(StartServiceW(h,0,NULL),ERROR_FILE_NOT_FOUND);
    CHECK(ChangeServiceConfigW(h,SERVICE_NO_CHANGE,SERVICE_NO_CHANGE,SERVICE_NO_CHANGE,L"\"Z:\\worker host.exe\" --host \"fixed value\"",
                                NULL,NULL,NULL,NULL,NULL,NULL));
    ERROR_IS(QueryServiceConfigW(h,NULL,0,&needed),ERROR_INSUFFICIENT_BUFFER);
    BYTE buf[1024];
    QUERY_SERVICE_CONFIGW *cfg=(void *)buf;
    CHECK(needed<=sizeof(buf) && QueryServiceConfigW(h,cfg,needed,&needed));
    CHECK(!wcscmp(cfg->lpDisplayName,L"Dịch vụ 🌏") && cfg->dwStartType==SERVICE_DEMAND_START);
    puts("[pass] manager and service rights, disabled start, missing image and Unicode configuration");

    SC_HANDLE other=create(m,"Other",SERVICE_DEMAND_START,HOST " --exit");
    CHECK(other);
    ERROR_IS(StartServiceA(other,0,NULL),ERROR_PROCESS_ABORTED);
    status(other,SERVICE_STOPPED,ERROR_PROCESS_ABORTED);
    ERROR_IS(EnumServicesStatusExW(m,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_INACTIVE,NULL,0,&needed,&count,&cursor,NULL),ERROR_MORE_DATA);
    CHECK(!count && needed>100 && needed<=sizeof(buf));
    ERROR_IS(EnumServicesStatusExW(m,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_INACTIVE,buf,needed-1,&needed,&count,&cursor,NULL),ERROR_MORE_DATA);
    ENUM_SERVICE_STATUS_PROCESSW *row=(void *)buf;
    CHECK(count==1 && cursor && !wcscmp(row->lpServiceName,L"Probe") && !wcscmp(row->lpDisplayName,L"Dịch vụ 🌏"));
    CHECK(EnumServicesStatusExW(m,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_INACTIVE,buf,needed,&needed,&count,&cursor,NULL));
    CHECK(count==1 && !cursor && !wcscmp(row->lpServiceName,L"Other"));
    CHECK(DeleteService(other) && CloseServiceHandle(other));
    puts("[pass] exit before dispatcher and resumable service enumeration");

    LPCWSTR args[]={L"Việt Nam 🌏",L""};
    CHECK(StartServiceW(h,2,args));
    DWORD pid=status(h,SERVICE_RUNNING,0);
    CHECK(pid!=GetCurrentProcessId());
    ERROR_IS(StartServiceW(h,2,args),ERROR_SERVICE_ALREADY_RUNNING);
    SERVICE_STATUS reply;
    ERROR_IS(ControlService(h,SERVICE_CONTROL_SHUTDOWN,&reply),ERROR_INVALID_SERVICE_CONTROL);
    CHECK(ControlService(h,SERVICE_CONTROL_PAUSE,&reply) && reply.dwCurrentState==SERVICE_PAUSED);
    CHECK(ControlService(h,SERVICE_CONTROL_INTERROGATE,&reply) && reply.dwCurrentState==SERVICE_PAUSED);
    CHECK(ControlService(h,SERVICE_CONTROL_CONTINUE,&reply) && reply.dwCurrentState==SERVICE_RUNNING);
    ERROR_IS(ControlService(h,128,&reply),ERROR_NOT_SUPPORTED);
    ERROR_IS(ControlService(h,129,&reply),ERROR_PROCESS_ABORTED);
    status(h,SERVICE_STOPPED,ERROR_PROCESS_ABORTED);
    CHECK(StartServiceW(h,2,args) && status(h,SERVICE_RUNNING,0)!=pid);
    CHECK(DeleteService(h));
    ERROR_IS(OpenServiceW(m,L"Probe",GENERIC_READ),ERROR_SERVICE_MARKED_FOR_DELETE);
    CHECK(ControlService(h,SERVICE_CONTROL_STOP,&reply));
    status(h,SERVICE_STOPPED,0);
    ERROR_IS(create(m,"Probe",SERVICE_DISABLED,COMMAND),ERROR_SERVICE_MARKED_FOR_DELETE);
    CHECK(CloseServiceHandle(h));
    h=create(m,"Missing",SERVICE_AUTO_START,"C:\\Apps\\missing.exe");
    CHECK(h && CloseServiceHandle(h));
    h=create(m,"Probe",SERVICE_DISABLED,HOST " --ansi");
    CHECK(h && CloseServiceHandle(h));
    /* Fill the remaining slots except the one reserved for a stalled host. */
    for (int i=0;i<13;i++) {
        char name[24];
        snprintf(name,sizeof(name),"StopOnly%d",i);
        h=create(m,name,SERVICE_AUTO_START,HOST " --ansi");
        CHECK(h && CloseServiceHandle(h));
    }
    puts("[pass] service arguments, pause, continue, handler errors, unexpected exit, restart and deferred deletion");
}
int main(int argc,char **argv) {
    CHECK(argc>=2);
    if (!strcmp(argv[1],"--host") || !strcmp(argv[1],"--ansi")) {
        DWORD pid;
        ERROR_IS(AttachConsole(ATTACH_PARENT_PROCESS),ERROR_ACCESS_DENIED);
        ERROR_IS(AttachConsole(1),ERROR_ACCESS_DENIED);
        ERROR_IS(GetConsoleProcessList(&pid,1),ERROR_INVALID_HANDLE);
        CHECK(CreateFileW(L"Z:\\dev\\console",GENERIC_READ|GENERIC_WRITE,
                          FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE &&
              GetLastError()==ERROR_ACCESS_DENIED);
        CHECK(CreateFileW(L"Z:\\dev\\tty1",GENERIC_READ|GENERIC_WRITE,
                          FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,OPEN_EXISTING,0,NULL)==INVALID_HANDLE_VALUE &&
              GetLastError()==ERROR_ACCESS_DENIED);
        HANDLE in=CreateFileW(L"CONIN$",GENERIC_READ,FILE_SHARE_READ,NULL,OPEN_EXISTING,0,NULL);
        CHECK(in==INVALID_HANDLE_VALUE && GetLastError()==ERROR_FILE_NOT_FOUND);
    }
    if (!strcmp(argv[1],"--host")) {
        CHECK(argc==3 && !strcmp(argv[2],"fixed value"));
        SERVICE_TABLE_ENTRYW table[]={{L"Probe",service_main},{NULL,NULL}};
        return !StartServiceCtrlDispatcherW(table);
    }
    if (!strcmp(argv[1],"--ansi")) {
        SERVICE_TABLE_ENTRYA table[]={{"",service_a},{NULL,NULL}};
        return !StartServiceCtrlDispatcherA(table);
    }
    if (!strcmp(argv[1],"--exit")) return 1;
    if (!strcmp(argv[1],"--stall")) {
        /* The SCM tears this process down from another task's context. */
        HANDLE f=CreateFileA("Z:/timeout.bin",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
        CHECK(f!=INVALID_HANDLE_VALUE);
        HANDLE section=CreateFileMappingA(f,NULL,PAGE_READWRITE,0,7,NULL);
        char *view=MapViewOfFile(section,FILE_MAP_WRITE,0,0,0);
        CHECK(view && CloseHandle(section) && CloseHandle(f));
        memcpy(view,"timeout",7);
        Sleep(INFINITE);
        return 2;
    }
    SC_HANDLE m=OpenSCManagerA(NULL,NULL,GENERIC_ALL);
    CHECK(m);
    if (!strcmp(argv[1],"install")) install(m);
    else if (!strcmp(argv[1],"limited")) {
        SC_HANDLE h=OpenServiceA(m,"Probe",SERVICE_ALL_ACCESS);
        CHECK(h);
        limited(h);
        ERROR_IS(create(m,"Blocked",SERVICE_DEMAND_START,COMMAND),ERROR_ACCESS_DENIED);
        HANDLE db=CreateFileW(L"C:\\Windows\\System32\\config\\SFServices",GENERIC_WRITE,0,NULL,OPEN_EXISTING,0,NULL);
        CHECK(db==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED);
        db=CreateFileW(L"C:\\System32\\config\\SFServices",DELETE,FILE_SHARE_DELETE,NULL,OPEN_EXISTING,0,NULL);
        FILE_DISPOSITION_INFO remove={TRUE};
        CHECK(db!=INVALID_HANDLE_VALUE);
        ERROR_IS(SetFileInformationByHandle(db,FileDispositionInfo,&remove,sizeof(remove)),ERROR_ACCESS_DENIED);
        CHECK(CloseHandle(db));
        CHECK(CloseServiceHandle(h));
        puts("[pass] service-control denies mutation with full handle rights");
    } else if (!strcmp(argv[1],"removed")) {
        ERROR_IS(OpenServiceA(m,"Probe",GENERIC_READ),ERROR_SERVICE_DOES_NOT_EXIST);
        puts("[pass] deletion persisted across reboot");
        timeouts(m);
    } else return 3;
    CHECK(CloseServiceHandle(m));
    return 0;
}
