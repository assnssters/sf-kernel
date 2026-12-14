/* Local service control from either Bash or a Windows process. */
#include <windows.h>
#include <stdio.h>
#include <string.h>

static int failed(const char *action) {
    DWORD error=GetLastError();
    printf("[SC] %s FAILED %lu\n",action,error);
    return error?error:1;
}
static int usage(void) {
    puts("sc.exe create NAME binPath= 'C:\\Apps\\app.exe [options]' [DisplayName= TEXT] [start= auto|demand|disabled]\n"
         "sc.exe config NAME [binPath= COMMAND] [DisplayName= TEXT] [start= auto|demand|disabled]\n"
         "sc.exe query [NAME] | qc NAME | start NAME [args...] | interrogate NAME\n"
         "sc.exe stop NAME | pause NAME | continue NAME | delete NAME");
    return 2;
}
static void show(const char *name,const SERVICE_STATUS_PROCESS *s) {
    static const char *const states[]={"UNKNOWN","STOPPED","START_PENDING","STOP_PENDING","RUNNING",
                                      "CONTINUE_PENDING","PAUSE_PENDING","PAUSED"};
    printf("SERVICE_NAME: %s\n  STATE: %lu %s\n  PID: %lu\n  WIN32_EXIT_CODE: %lu\n  SERVICE_EXIT_CODE: %lu\n",
           name,s->dwCurrentState,states[s->dwCurrentState<=7?s->dwCurrentState:0],s->dwProcessId,
           s->dwWin32ExitCode,s->dwServiceSpecificExitCode);
}
static int status(SC_HANDLE h,const char *name,DWORD target) {
    DWORD start=GetTickCount();
    SERVICE_STATUS_PROCESS s;
    for (;;) {
        DWORD needed;
        if (!QueryServiceStatusEx(h,SC_STATUS_PROCESS_INFO,(BYTE *)&s,sizeof(s),&needed)) return failed("QueryServiceStatusEx");
        if (!target || s.dwCurrentState==target || s.dwCurrentState==SERVICE_STOPPED || GetTickCount()-start>=30000) break;
        Sleep(20);
    }
    show(name,&s);
    if (target && s.dwCurrentState!=target) return 1;
    return target==SERVICE_STOPPED && s.dwWin32ExitCode?1:0;
}
static int list(SC_HANDLE m) {
    DWORD count,needed,cursor=0;
    BYTE buf[1024];
    BOOL complete;
    do {
        complete=EnumServicesStatusExA(m,SC_ENUM_PROCESS_INFO,SERVICE_WIN32,SERVICE_STATE_ALL,
            buf,sizeof(buf),&needed,&count,&cursor,NULL);
        if (!complete && (GetLastError()!=ERROR_MORE_DATA || !count)) return failed("EnumServicesStatusEx");
        ENUM_SERVICE_STATUS_PROCESSA *rows=(void *)buf;
        for (DWORD i=0;i<count;i++) show(rows[i].lpServiceName,&rows[i].ServiceStatusProcess);
    } while (!complete);
    return 0;
}
static int configure(SC_HANDLE m,int argc,char **argv,BOOL create) {
    const char *command=NULL,*display=NULL;
    DWORD start=create?SERVICE_DEMAND_START:SERVICE_NO_CHANGE;
    if (argc<5 || argc%2==0) return usage();
    for (int i=3;i<argc;i+=2) {
        if (!_stricmp(argv[i],"binPath=")) command=argv[i+1];
        else if (!_stricmp(argv[i],"DisplayName=")) display=argv[i+1];
        else if (!_stricmp(argv[i],"start=")) {
            if (!_stricmp(argv[i+1],"disabled")) start=SERVICE_DISABLED;
            else if (!_stricmp(argv[i+1],"auto")) start=SERVICE_AUTO_START;
            else if (!_stricmp(argv[i+1],"demand")) start=SERVICE_DEMAND_START;
            else return usage();
        } else return usage();
    }
    if (!create) {
        SC_HANDLE h=OpenServiceA(m,argv[2],SERVICE_CHANGE_CONFIG);
        if (!h) return failed("OpenService");
        int rc=0;
        if (!ChangeServiceConfigA(h,SERVICE_NO_CHANGE,start,SERVICE_NO_CHANGE,command,NULL,NULL,NULL,NULL,NULL,display))
            rc=failed("ChangeServiceConfig");
        else puts("[SC] ChangeServiceConfig SUCCESS");
        CloseServiceHandle(h);
        return rc;
    }
    if (!command) return usage();
    SC_HANDLE h=CreateServiceA(m,argv[2],display,SERVICE_QUERY_STATUS,SERVICE_WIN32_OWN_PROCESS,
                               start,SERVICE_ERROR_NORMAL,command,NULL,NULL,NULL,NULL,NULL);
    if (!h) return failed("CreateService");
    CloseServiceHandle(h);
    puts("[SC] CreateService SUCCESS"); return 0;
}
static int command(SC_HANDLE m,int argc,char **argv) {
    const char *op=argv[1],*name=argv[2];
    if (!_stricmp(op,"create")) return configure(m,argc,argv,TRUE);
    if (!_stricmp(op,"config")) return configure(m,argc,argv,FALSE);
    if (!_stricmp(op,"query") && !name) return list(m);
    if (!name || (argc!=3 && _stricmp(op,"start"))) return usage();
    DWORD rights=SERVICE_QUERY_STATUS,code=0,target=0;
    if (!_stricmp(op,"start")) { rights|=SERVICE_START; target=SERVICE_RUNNING; }
    else if (!_stricmp(op,"stop")) { rights|=SERVICE_STOP; code=SERVICE_CONTROL_STOP; target=SERVICE_STOPPED; }
    else if (!_stricmp(op,"pause")) { rights|=SERVICE_PAUSE_CONTINUE; code=SERVICE_CONTROL_PAUSE; target=SERVICE_PAUSED; }
    else if (!_stricmp(op,"continue")) { rights|=SERVICE_PAUSE_CONTINUE; code=SERVICE_CONTROL_CONTINUE; target=SERVICE_RUNNING; }
    else if (!_stricmp(op,"interrogate")) { rights|=SERVICE_INTERROGATE; code=SERVICE_CONTROL_INTERROGATE; }
    else if (!_stricmp(op,"delete")) rights=DELETE;
    else if (!_stricmp(op,"qc")) rights=SERVICE_QUERY_CONFIG;
    else if (_stricmp(op,"query") && _stricmp(op,"queryex")) return usage();
    SC_HANDLE h=OpenServiceA(m,name,rights);
    if (!h) return failed("OpenService");
    int rc=0;
    SERVICE_STATUS reply;
    if (rights==DELETE) {
        if (!DeleteService(h)) rc=failed("DeleteService");
        else puts("[SC] DeleteService SUCCESS");
    } else if (rights==SERVICE_QUERY_CONFIG) {
        BYTE buf[2048]; DWORD needed;
        QUERY_SERVICE_CONFIGA *cfg=(void *)buf;
        if (!QueryServiceConfigA(h,cfg,sizeof(buf),&needed)) rc=failed("QueryServiceConfig");
        else printf("SERVICE_NAME: %s\n  DISPLAY_NAME: %s\n  BINARY_PATH_NAME: %s\n  START_TYPE: %lu\n",
                    name,cfg->lpDisplayName,cfg->lpBinaryPathName,cfg->dwStartType);
    } else if (code && !ControlService(h,code,&reply)) rc=failed("ControlService");
    else if ((rights&SERVICE_START) && !StartServiceA(h,argc-3,(LPCSTR *)(argv+3))) rc=failed("StartService");
    else rc=status(h,name,target);
    CloseServiceHandle(h);
    return rc;
}
int main(int argc,char **argv) {
    if (argc<2) return usage();
    DWORD rights=SC_MANAGER_CONNECT;
    if (!_stricmp(argv[1],"create")) rights|=SC_MANAGER_CREATE_SERVICE;
    if (!_stricmp(argv[1],"query") && argc==2) rights|=SC_MANAGER_ENUMERATE_SERVICE;
    SC_HANDLE m=OpenSCManagerA(NULL,NULL,rights);
    if (!m) return failed("OpenSCManager");
    int rc=command(m,argc,argv);
    CloseServiceHandle(m);
    return rc;
}
