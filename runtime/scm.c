#define _ADVAPI32_
#include <windows.h>
#include "nt_scm.h"
#define EXPORT __declspec(dllexport)
#define PTR(p) ((ULONG_PTR)(p))
__declspec(dllimport) DWORD SfService(ULONG_PTR,SC_HANDLE,ULONG_PTR,ULONG_PTR);
_Static_assert(sizeof(SERVICE_STATUS_PROCESS)==sizeof(SfServiceStatus),"service status ABI");

static BOOL result(DWORD error) {
    if (error) SetLastError(error);
    return !error;
}
static BOOL utf8(char *dst,int capacity,const void *src,BOOL wide) {
    if (!src) return result(ERROR_INVALID_PARAMETER);
    if (wide) return WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,src,-1,dst,capacity,NULL,NULL)>0;
    const char *s=src;
    for (int i=0;i<capacity;i++) if (!(dst[i]=s[i])) return TRUE;
    return result(ERROR_INSUFFICIENT_BUFFER);
}
static int wide_text(const char *s,WCHAR *dst,int n) {
    return MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,dst,n);
}
static BOOL same(LPCWSTR a,LPCWSTR b) {
    return a && b && CompareStringOrdinal(a,-1,b,-1,TRUE)==CSTR_EQUAL;
}
static SC_HANDLE open_handle(DWORD op,SC_HANDLE manager,const void *input,DWORD access) {
    BOOL scm=op==SF_SCM_CONNECT;
    if (access&GENERIC_ALL) access|=scm?SC_MANAGER_ALL_ACCESS:SERVICE_ALL_ACCESS;
    if (access&GENERIC_READ) access|=scm?SC_MANAGER_ENUMERATE_SERVICE:SERVICE_QUERY_CONFIG|SERVICE_QUERY_STATUS|SERVICE_INTERROGATE;
    if (access&GENERIC_WRITE) access|=scm?SC_MANAGER_CREATE_SERVICE:SERVICE_CHANGE_CONFIG;
    if (access&GENERIC_EXECUTE) access|=scm?SC_MANAGER_CONNECT:SERVICE_START|SERVICE_STOP|SERVICE_PAUSE_CONTINUE|SERVICE_USER_DEFINED_CONTROL;
    SfServiceOpen req={.access=access};
    return result(SfService(op,manager,PTR(input),PTR(&req)))?(SC_HANDLE)req.handle:NULL;
}
EXPORT SC_HANDLE WINAPI OpenSCManagerW(LPCWSTR host,LPCWSTR db,DWORD access) {
    if (host && *host && !same(host,L".") && !same(host,L"localhost") && !same(host,L"\\\\localhost")) {
        SetLastError(ERROR_BAD_NETPATH); return NULL;
    }
    if (db && *db && !same(db,SERVICES_ACTIVE_DATABASEW)) { SetLastError(ERROR_DATABASE_DOES_NOT_EXIST); return NULL; }
    return open_handle(SF_SCM_CONNECT,NULL,NULL,access);
}
EXPORT SC_HANDLE WINAPI OpenSCManagerA(LPCSTR host,LPCSTR db,DWORD access) {
    WCHAR h[SF_SCM_NAME],d[SF_SCM_NAME];
    if ((host && !wide_text(host,h,SF_SCM_NAME)) || (db && !wide_text(db,d,SF_SCM_NAME))) return NULL;
    return OpenSCManagerW(host?h:NULL,db?d:NULL,access);
}
EXPORT SC_HANDLE WINAPI OpenServiceA(SC_HANDLE m,LPCSTR name,DWORD access) {
    return open_handle(SF_SCM_OPEN,m,name,access);
}
EXPORT SC_HANDLE WINAPI OpenServiceW(SC_HANDLE m,LPCWSTR name,DWORD access) {
    char text[SF_SCM_NAME];
    return utf8(text,sizeof(text),name,TRUE)?OpenServiceA(m,text,access):NULL;
}
static BOOL valid_start(DWORD start) {
    return start==SERVICE_AUTO_START || start==SERVICE_DEMAND_START || start==SERVICE_DISABLED;
}
static SC_HANDLE create_service(SC_HANDLE m,const void *name,const void *display,DWORD access,DWORD type,
        DWORD start,DWORD error,const void *command,BOOL unsupported,BOOL wide) {
    if (type!=SERVICE_WIN32_OWN_PROCESS || !valid_start(start) || unsupported) {
        SetLastError(ERROR_NOT_SUPPORTED); return NULL;
    }
    SfServiceConfig c={.start=start,.error=error};
    if (!utf8(c.name,sizeof(c.name),name,wide) || !utf8(c.display,sizeof(c.display),display?display:name,wide) ||
        !utf8(c.command,sizeof(c.command),command,wide)) return NULL;
    return open_handle(SF_SCM_CREATE,m,&c,access);
}
EXPORT SC_HANDLE WINAPI CreateServiceW(SC_HANDLE m,LPCWSTR name,LPCWSTR display,DWORD access,DWORD type,DWORD start,
        DWORD error,LPCWSTR command,LPCWSTR group,LPDWORD tag,LPCWSTR deps,LPCWSTR user,LPCWSTR password) {
    return create_service(m,name,display,access,type,start,error,command,
        (group && *group) || tag || (deps && *deps) || (user && *user) || password,TRUE);
}
EXPORT SC_HANDLE WINAPI CreateServiceA(SC_HANDLE m,LPCSTR name,LPCSTR display,DWORD access,DWORD type,DWORD start,
        DWORD error,LPCSTR command,LPCSTR group,LPDWORD tag,LPCSTR deps,LPCSTR user,LPCSTR password) {
    return create_service(m,name,display,access,type,start,error,command,
        (group && *group) || tag || (deps && *deps) || (user && *user) || password,FALSE);
}
static BOOL change_service(SC_HANDLE h,DWORD type,DWORD start,DWORD error,const void *command,const void *display,
                           BOOL unsupported,BOOL wide) {
    if ((type!=SERVICE_NO_CHANGE && type!=SERVICE_WIN32_OWN_PROCESS) || unsupported ||
        (start!=SERVICE_NO_CHANGE && !valid_start(start)))
        return result(ERROR_NOT_SUPPORTED);
    SfServiceConfig c={.start=start,.error=error};
    if (command && !utf8(c.command,sizeof(c.command),command,wide)) return FALSE;
    if (display && !utf8(c.display,sizeof(c.display),display,wide)) return FALSE;
    if ((command && !*c.command) || (display && !*c.display)) return result(ERROR_INVALID_PARAMETER);
    return result(SfService(SF_SCM_CHANGE,h,PTR(&c),0));
}
EXPORT BOOL WINAPI ChangeServiceConfigW(SC_HANDLE h,DWORD type,DWORD start,DWORD error,LPCWSTR command,
        LPCWSTR group,LPDWORD tag,LPCWSTR deps,LPCWSTR user,LPCWSTR password,LPCWSTR display) {
    return change_service(h,type,start,error,command,display,
        (group && *group) || tag || (deps && *deps) || (user && *user) || password,TRUE);
}
EXPORT BOOL WINAPI ChangeServiceConfigA(SC_HANDLE h,DWORD type,DWORD start,DWORD error,LPCSTR command,
        LPCSTR group,LPDWORD tag,LPCSTR deps,LPCSTR user,LPCSTR password,LPCSTR display) {
    return change_service(h,type,start,error,command,display,
        (group && *group) || tag || (deps && *deps) || (user && *user) || password,FALSE);
}
EXPORT BOOL WINAPI ChangeServiceConfig2W(SC_HANDLE h,DWORD level,LPVOID info) {
    if (!h) return result(ERROR_INVALID_HANDLE);
    if (!info) return result(ERROR_INVALID_PARAMETER);
    /* The SF service database has no description or failure action records. */
    return result(level==SERVICE_CONFIG_DESCRIPTION || level==SERVICE_CONFIG_FAILURE_ACTIONS?
                  ERROR_NOT_SUPPORTED:ERROR_INVALID_LEVEL);
}
EXPORT BOOL WINAPI DeleteService(SC_HANDLE h) { return result(SfService(SF_SCM_DELETE,h,0,0)); }
EXPORT BOOL WINAPI CloseServiceHandle(SC_HANDLE h) { return result(SfService(SF_SCM_CLOSE,h,0,0)); }
EXPORT BOOL WINAPI QueryServiceStatusEx(SC_HANDLE h,SC_STATUS_TYPE level,LPBYTE out,DWORD size,LPDWORD needed) {
    if (level!=SC_STATUS_PROCESS_INFO) return result(ERROR_INVALID_LEVEL);
    if (!needed) return result(ERROR_INVALID_PARAMETER);
    *needed=sizeof(SfServiceStatus);
    if (!out || size<*needed) return result(ERROR_INSUFFICIENT_BUFFER);
    return result(SfService(SF_SCM_QUERY,h,0,PTR(out)));
}
EXPORT BOOL WINAPI QueryServiceStatus(SC_HANDLE h,LPSERVICE_STATUS status) {
    SERVICE_STATUS_PROCESS value;
    DWORD size;
    if (!status) return result(ERROR_INVALID_PARAMETER);
    if (!QueryServiceStatusEx(h,SC_STATUS_PROCESS_INFO,(BYTE *)&value,sizeof(value),&size)) return FALSE;
    __builtin_memcpy(status,&value,sizeof(*status)); return TRUE;
}
static DWORD string_size(const char *s,BOOL wide) {
    return wide?wide_text(s,NULL,0)*sizeof(WCHAR):(DWORD)lstrlenA(s)+1;
}
static void *append(BYTE **end,const char *s,BOOL wide) {
    void *dst=*end;
    DWORD size=string_size(s,wide);
    if (wide) wide_text(s,dst,size/sizeof(WCHAR));
    else for (DWORD i=0;i<size;i++) (*end)[i]=s[i];
    *end+=size;
    return dst;
}
static BOOL config(SC_HANDLE h,void *out,DWORD size,LPDWORD needed,BOOL wide) {
    SfServiceConfig c;
    if (!needed) return result(ERROR_INVALID_PARAMETER);
    if (!result(SfService(SF_SCM_CONFIG,h,0,PTR(&c)))) return FALSE;
    QUERY_SERVICE_CONFIGW cfg={.dwServiceType=SERVICE_WIN32_OWN_PROCESS,.dwStartType=c.start,.dwErrorControl=c.error};
    *needed=sizeof(cfg)+string_size(c.command,wide)+string_size(c.display,wide)+string_size("SF\\root",wide);
    if (!out || size<*needed) return result(ERROR_INSUFFICIENT_BUFFER);
    BYTE *end=(BYTE *)out+sizeof(cfg);
    cfg.lpBinaryPathName=append(&end,c.command,wide);
    cfg.lpDisplayName=append(&end,c.display,wide);
    cfg.lpServiceStartName=append(&end,"SF\\root",wide);
    __builtin_memcpy(out,&cfg,sizeof(cfg)); return TRUE;
}
EXPORT BOOL WINAPI QueryServiceConfigW(SC_HANDLE h,LPQUERY_SERVICE_CONFIGW out,DWORD size,LPDWORD needed) {
    return config(h,out,size,needed,TRUE);
}
EXPORT BOOL WINAPI QueryServiceConfigA(SC_HANDLE h,LPQUERY_SERVICE_CONFIGA out,DWORD size,LPDWORD needed) {
    return config(h,out,size,needed,FALSE);
}
static BOOL enumerate(SC_HANDLE m,SC_ENUM_TYPE level,DWORD type,DWORD states,BYTE *out,DWORD size,LPDWORD needed,
                      LPDWORD count,LPDWORD cursor,BOOL group,BOOL wide) {
    if (level!=SC_ENUM_PROCESS_INFO) return result(ERROR_INVALID_LEVEL);
    if (group) return result(ERROR_NOT_SUPPORTED);
    if (!needed || !count || !states || (states&~SERVICE_STATE_ALL) || (!out && size) || !type ||
        (cursor && *cursor>=SF_SCM_LIMIT)) return result(ERROR_INVALID_PARAMETER);
    *needed=*count=0;
    DWORD first=cursor?*cursor:0;
    if (cursor) *cursor=0;
    if (wide) size&=~1u;
    for (DWORD i=first;i<SF_SCM_LIMIT;i++) {
        SfServiceEntry entry;
        DWORD rc=SfService(SF_SCM_ENUM,m,i,PTR(&entry));
        if (rc==ERROR_SERVICE_DOES_NOT_EXIST) continue;
        if (!result(rc)) return FALSE;
        DWORD state=entry.status.state==SERVICE_STOPPED?SERVICE_INACTIVE:SERVICE_ACTIVE;
        if (!(entry.status.type&type) || !(states&state)) continue;
        DWORD strings=string_size(entry.name,wide)+string_size(entry.display,wide);
        DWORD bytes=sizeof(ENUM_SERVICE_STATUS_PROCESSW)+strings;
        if (*needed || bytes>size) {
            if (!*needed && cursor) *cursor=i;
            *needed+=bytes; continue;
        }
        BYTE *end=out+size-strings;
        ENUM_SERVICE_STATUS_PROCESSW row={0};
        row.lpServiceName=append(&end,entry.name,wide);
        row.lpDisplayName=append(&end,entry.display,wide);
        __builtin_memcpy(&row.ServiceStatusProcess,&entry.status,sizeof(entry.status));
        __builtin_memcpy(out,&row,sizeof(row));
        out+=sizeof(row); size-=bytes; ++*count;
    }
    return result(*needed?ERROR_MORE_DATA:0);
}
EXPORT BOOL WINAPI EnumServicesStatusExW(SC_HANDLE m,SC_ENUM_TYPE level,DWORD type,DWORD states,BYTE *out,DWORD size,
        LPDWORD needed,LPDWORD count,LPDWORD cursor,LPCWSTR group) {
    return enumerate(m,level,type,states,out,size,needed,count,cursor,group && *group,TRUE);
}
EXPORT BOOL WINAPI EnumServicesStatusExA(SC_HANDLE m,SC_ENUM_TYPE level,DWORD type,DWORD states,BYTE *out,DWORD size,
        LPDWORD needed,LPDWORD count,LPDWORD cursor,LPCSTR group) {
    return enumerate(m,level,type,states,out,size,needed,count,cursor,group && *group,FALSE);
}
static BOOL start_service(SC_HANDLE h,DWORD argc,const void *const *argv,BOOL wide) {
    if (argc>SF_SCM_ARGS || (argc && !argv)) return result(ERROR_INVALID_PARAMETER);
    SfServiceArgs args={.count=argc};
    for (DWORD i=0;i<argc;i++) if (!utf8(args.argv[i+1],SF_SCM_NAME,argv[i],wide)) return FALSE;
    return result(SfService(SF_SCM_START,h,PTR(&args),0));
}
EXPORT BOOL WINAPI StartServiceW(SC_HANDLE h,DWORD argc,LPCWSTR *argv) {
    return start_service(h,argc,(const void *const *)argv,TRUE);
}
EXPORT BOOL WINAPI StartServiceA(SC_HANDLE h,DWORD argc,LPCSTR *argv) {
    return start_service(h,argc,(const void *const *)argv,FALSE);
}
EXPORT BOOL WINAPI ControlService(SC_HANDLE h,DWORD code,LPSERVICE_STATUS status) {
    return result(SfService(SF_SCM_CONTROL,h,code,PTR(status)));
}

/* The dispatching thread handles controls while ServiceMain runs independently.
 * Explicit SF_SERVICE console sessions still accept Ctrl+C for local debugging. */
static SfServiceArgs args;
static WCHAR name[SF_SCM_NAME];
static LPSERVICE_MAIN_FUNCTIONW main_w;
static LPSERVICE_MAIN_FUNCTIONA main_a;
static LPHANDLER_FUNCTION_EX handler;
static void *context;
static BOOL running,managed;
static DWORD handle_tag;
static DWORD WINAPI run_main(void *unused) {
    (void)unused;
    DWORD argc=args.count+1;
    if (main_w) {
        WCHAR text[SF_SCM_ARGS+1][SF_SCM_NAME];
        LPWSTR argv[SF_SCM_ARGS+2]={0};
        for (DWORD i=0;i<argc;i++) {
            if (!wide_text(args.argv[i],text[i],SF_SCM_NAME)) return ERROR_NO_UNICODE_TRANSLATION;
            argv[i]=text[i];
        }
        main_w(argc,argv);
    } else {
        LPSTR argv[SF_SCM_ARGS+2]={0};
        for (DWORD i=0;i<argc;i++) argv[i]=args.argv[i];
        main_a(argc,argv);
    }
    return 0;
}
static DWORD send_control(DWORD code) {
    LPHANDLER_FUNCTION_EX fn=__atomic_load_n(&handler,__ATOMIC_ACQUIRE);
    return fn?fn(code,0,NULL,context):ERROR_SERVICE_CANNOT_ACCEPT_CTRL;
}
static BOOL WINAPI signal_service(DWORD code) {
    if (code!=CTRL_C_EVENT && code!=CTRL_BREAK_EVENT && code!=CTRL_CLOSE_EVENT) return FALSE;
    return !send_control(SERVICE_CONTROL_STOP);
}
static BOOL dispatcher(const SERVICE_TABLE_ENTRYW *w,const SERVICE_TABLE_ENTRYA *a) {
    if (running) return result(ERROR_SERVICE_ALREADY_RUNNING);
    DWORD rc=SfService(SF_SCM_ATTACH,NULL,0,PTR(&args));
    managed=!rc;
    if (rc==ERROR_FAILED_SERVICE_CONTROLLER_CONNECT) {
        DWORD len=GetEnvironmentVariableA("SF_SERVICE",args.argv[0],SF_SCM_NAME);
        if (!len || len>=SF_SCM_NAME) return result(rc);
        args.count=0;
    } else if (!result(rc)) return FALSE;
    if (!wide_text(args.argv[0],name,SF_SCM_NAME)) return FALSE;
    main_w=NULL; main_a=NULL;
    for (;w && w->lpServiceProc;w++) {
        if (!w->lpServiceName || !*w->lpServiceName || same(w->lpServiceName,name)) { main_w=w->lpServiceProc; break; }
    }
    for (;a && a->lpServiceProc;a++) {
        WCHAR key[SF_SCM_NAME];
        if (!a->lpServiceName || !*a->lpServiceName || (wide_text(a->lpServiceName,key,SF_SCM_NAME) && same(key,name))) {
            main_a=a->lpServiceProc; break;
        }
    }
    if (!main_a && !main_w) return result(ERROR_SERVICE_NOT_IN_EXE);
    running=TRUE;
    if (managed) {
        HANDLE thread=CreateThread(NULL,0,run_main,NULL,0,NULL);
        if (!thread) { running=FALSE; return result(ERROR_SERVICE_NO_THREAD); }
        while (WaitForSingleObject(thread,20)==WAIT_TIMEOUT) {
            DWORD message[2];
            if (SfService(SF_SCM_RECEIVE,NULL,0,PTR(message))) continue;
            DWORD error=send_control(message[0]);
            SfService(SF_SCM_REPLY,NULL,message[1],error);
        }
        CloseHandle(thread);
    } else {
        run_main(NULL);
        if (handler) SetConsoleCtrlHandler(signal_service,FALSE);
    }
    handler=NULL; running=FALSE; return TRUE;
}
EXPORT BOOL WINAPI StartServiceCtrlDispatcherW(const SERVICE_TABLE_ENTRYW *table) { return dispatcher(table,NULL); }
EXPORT BOOL WINAPI StartServiceCtrlDispatcherA(const SERVICE_TABLE_ENTRYA *table) { return dispatcher(NULL,table); }
EXPORT SERVICE_STATUS_HANDLE WINAPI RegisterServiceCtrlHandlerExW(LPCWSTR service,LPHANDLER_FUNCTION_EX fn,LPVOID arg) {
    if (!running || !fn || !same(name,service)) { SetLastError(ERROR_SERVICE_DOES_NOT_EXIST); return NULL; }
    if (!managed && !handler && !SetConsoleCtrlHandler(signal_service,TRUE)) return NULL;
    context=arg;
    __atomic_store_n(&handler,fn,__ATOMIC_RELEASE);
    return (SERVICE_STATUS_HANDLE)&handle_tag;
}
EXPORT SERVICE_STATUS_HANDLE WINAPI RegisterServiceCtrlHandlerExA(LPCSTR service,LPHANDLER_FUNCTION_EX fn,LPVOID arg) {
    WCHAR key[SF_SCM_NAME];
    return wide_text(service,key,SF_SCM_NAME)?RegisterServiceCtrlHandlerExW(key,fn,arg):NULL;
}
static DWORD WINAPI simple_handler(DWORD code,DWORD event,void *data,void *fn) {
    (void)event; (void)data;
    ((LPHANDLER_FUNCTION)fn)(code); return 0;
}
EXPORT SERVICE_STATUS_HANDLE WINAPI RegisterServiceCtrlHandlerW(LPCWSTR service,LPHANDLER_FUNCTION fn) {
    return RegisterServiceCtrlHandlerExW(service,fn?simple_handler:NULL,fn);
}
EXPORT SERVICE_STATUS_HANDLE WINAPI RegisterServiceCtrlHandlerA(LPCSTR service,LPHANDLER_FUNCTION fn) {
    return RegisterServiceCtrlHandlerExA(service,fn?simple_handler:NULL,fn);
}
EXPORT BOOL WINAPI SetServiceStatus(SERVICE_STATUS_HANDLE h,LPSERVICE_STATUS data) {
    if (!running || h!=(SERVICE_STATUS_HANDLE)&handle_tag || !handler || !data || !data->dwCurrentState ||
        data->dwCurrentState>SERVICE_PAUSED) return result(ERROR_INVALID_PARAMETER);
    return !managed || result(SfService(SF_SCM_REPORT,NULL,PTR(data),0));
}
