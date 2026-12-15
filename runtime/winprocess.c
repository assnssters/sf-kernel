#include "win.h"
#include "win_command.h"

IMPORT LONG SfSpawn(const SfSpawnInfo *,PROCESS_INFORMATION *);
IMPORT LONG SfExitCode(HANDLE,DWORD *);

/* Keep the CRT's startup vector intact. Win32 reads and child snapshots see
 * subsequent changes, with one case-insensitive entry per variable. */
static SRWLOCK env_lock;
static char *variables[80];
static unsigned count;
static BOOL initialized;
static unsigned keylen(const char *p) {
    unsigned n=0; while (p[n] && p[n]!='=') ++n; return n;
}
static unsigned index_of(const char *key) {
    unsigned len=keylen(key);
    for (unsigned i=0;i<count;i++) {
        const char *var=variables[i];
        unsigned j=0;
        while (j<len && var[j] && (key[j]==var[j] || ((key[j]|32)>='a' && (key[j]|32)<='z' && (var[j]|32)==(key[j]|32)))) j++;
        if (j==len && var[j]=='=') return i;
    }
    return count;
}
static BOOL set_variable(const char *key,const char *value) {
    unsigned i=index_of(key),k=keylen(key);
    if (!value) {
        if (i==count) return TRUE;
        HeapFree(GetProcessHeap(),0,variables[i]); variables[i]=variables[--count]; return TRUE;
    }
    if (i>=sizeof(variables)/sizeof(*variables)) { SetLastError(ERROR_NOT_ENOUGH_MEMORY); return FALSE; }
    unsigned len=length(value);
    char *s=HeapAlloc(GetProcessHeap(),0,k+len+2);
    if (!s) return FALSE;
    for (unsigned j=0;j<k;j++) s[j]=key[j];
    s[k]='='; copy_text(value,s+k+1,len+1,FALSE);
    if (i==count) count++; else HeapFree(GetProcessHeap(),0,variables[i]);
    variables[i]=s; return TRUE;
}
static void lock_environment(void) {
    AcquireSRWLockExclusive(&env_lock);
    if (initialized) return;
    char *peb;
    __asm__("movq %%gs:0x60,%0":"=r"(peb));
    char **vars=(char **)(*(char **)(peb+0x20)+PE_ENVP);
    static char *defaults[]={
        "SystemRoot=C:\\Windows", "windir=C:\\Windows", "SystemDrive=C:", "OS=Windows_NT",
        "COMPUTERNAME=SF",
        "ProgramFiles=C:\\Program Files", "ProgramW6432=C:\\Program Files",
        "ProgramFiles(x86)=C:\\Program Files (x86)", "CommonProgramFiles=C:\\Program Files\\Common Files",
        "ProgramData=C:\\ProgramData", "ALLUSERSPROFILE=C:\\ProgramData", "PUBLIC=C:\\Users\\Public",
        "USERNAME=root", "USERDOMAIN=SF", "USERPROFILE=C:\\Users\\root", "HOMEDRIVE=C:", "HOMEPATH=\\Users\\root",
        "APPDATA=C:\\Users\\root\\AppData\\Roaming", "LOCALAPPDATA=C:\\Users\\root\\AppData\\Local",
        "TEMP=C:\\Users\\root\\AppData\\Local\\Temp", "TMP=C:\\Users\\root\\AppData\\Local\\Temp",
        "PROCESSOR_ARCHITECTURE=AMD64", "NUMBER_OF_PROCESSORS=1", "PATHEXT=.COM;.EXE;.BAT;.CMD",
        "PATH=C:\\Windows\\System32;C:\\Windows;C:\\Apps", NULL
    };
    for (char **p=defaults;p;p=p==defaults?vars:NULL) for (unsigned i=0;p[i];i++) {
        unsigned n=keylen(p[i]);
        if (n && p[i][n]) set_variable(p[i],p[i]+n+1);
    }
    initialized=TRUE;
}
static DWORD get_variable(const char *key,void *out,DWORD n,BOOL wide) {
    if (!key || !*key || key[keylen(key)]) { SetLastError(ERROR_INVALID_PARAMETER); return 0; }
    lock_environment();
    unsigned i=index_of(key);
    DWORD size=0;
    if (i==count) SetLastError(ERROR_ENVVAR_NOT_FOUND);
    else { SetLastError(0); size=copy_text(variables[i]+length(key)+1,out,n,wide); }
    ReleaseSRWLockExclusive(&env_lock); return size;
}
EXPORT DWORD WINAPI GetEnvironmentVariableA(LPCSTR key,LPSTR out,DWORD n) { return get_variable(key,out,n,FALSE); }
EXPORT DWORD WINAPI GetEnvironmentVariableW(LPCWSTR key,LPWSTR out,DWORD n) {
    char s[PATH_CAP]; return narrow(key,s)?get_variable(s,out,n,TRUE):0;
}
EXPORT BOOL WINAPI SetEnvironmentVariableA(LPCSTR key,LPCSTR value) {
    if (!key || !*key || key[keylen(key)]) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    lock_environment();
    BOOL ok=set_variable(key,value);
    ReleaseSRWLockExclusive(&env_lock); return ok;
}
static char *utf8(LPCWSTR text) {
    int n=WideCharToMultiByte(CP_UTF8,0,text,-1,NULL,0,NULL,NULL);
    if (n<=0) return NULL;
    char *s=HeapAlloc(GetProcessHeap(),0,n);
    if (s) WideCharToMultiByte(CP_UTF8,0,text,-1,s,n,NULL,NULL);
    return s;
}
EXPORT BOOL WINAPI SetEnvironmentVariableW(LPCWSTR key,LPCWSTR value) {
    char s[PATH_CAP],*v=value?utf8(value):NULL;
    BOOL ok=(!value || v) && narrow(key,s) && SetEnvironmentVariableA(s,v);
    HeapFree(GetProcessHeap(),0,v); return ok;
}
EXPORT LPWCH WINAPI GetEnvironmentStringsW(void) {
    lock_environment();
    SIZE_T n=2;
    for (unsigned i=0;i<count;i++) n+=length(variables[i])+1;
    WCHAR *block=HeapAlloc(GetProcessHeap(),HEAP_ZERO_MEMORY,n*sizeof(WCHAR)),*s=block;
    if (block) for (unsigned i=0;i<count;i++) s+=copy_text(variables[i],s,n-(s-block),TRUE)+1;
    ReleaseSRWLockExclusive(&env_lock); return block;
}
EXPORT BOOL WINAPI FreeEnvironmentStringsW(LPWCH p) { return HeapFree(GetProcessHeap(),0,p); }
EXPORT BOOL WINAPI GetExitCodeProcess(HANDLE h,LPDWORD status) { return success(SfExitCode(h,status)); }

EXPORT BOOL WINAPI GetBinaryTypeA(LPCSTR path,LPDWORD type) {
    if (!path || !type) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    return success(SfPath(SF_BINARY,path,(ULONG_PTR)type,0));
}
EXPORT BOOL WINAPI GetBinaryTypeW(LPCWSTR path,LPDWORD type) {
    char name[PATH_CAP]; return narrow(path,name) && GetBinaryTypeA(name,type);
}
static BOOL executable(const char *name,char *full) {
    char path[512]={0};
    if (GetEnvironmentVariableA("PATH",path,sizeof(path))>=sizeof(path)) {
        SetLastError(ERROR_BAD_ENVIRONMENT); return FALSE;
    }
    return success(SfPath(SF_SEARCH,name,(ULONG_PTR)full,(ULONG_PTR)path));
}
static BOOL search_file(const char *path,const char *name,const char *suffix,char *full) {
    if (!name || !*name) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    BOOL relative=TRUE,extension=FALSE;
    for (const char *q=name;*q;q++) {
        if (*q=='/' || *q=='\\' || *q==':') { relative=FALSE; extension=FALSE; }
        else if (*q=='.') extension=TRUE;
    }
    char leaf[PATH_CAP];
    if (!extension && suffix) {
        DWORD len=length(name);
        if (len+length(suffix)>=sizeof(leaf)) { SetLastError(ERROR_FILENAME_EXCED_RANGE); return FALSE; }
        copy_text(name,leaf,sizeof(leaf),FALSE);
        copy_text(suffix,leaf+len,sizeof(leaf)-len,FALSE);
        name=leaf;
    }
    if (!path || !relative) return executable(name,full);
    while (*path) {
        const char *start=path;
        while (*path && *path!=';') path++;
        size_t len=path-start;
        if (*path) path++;
        char buf[PATH_CAP];
        if (!len || len+1+length(name)>=sizeof(buf)) continue;
        for (size_t i=0;i<len;i++) buf[i]=start[i];
        buf[len++]='\\';
        copy_text(name,buf+len,sizeof(buf)-len,FALSE);
        if (executable(buf,full)) return TRUE;
    }
    SetLastError(ERROR_FILE_NOT_FOUND);
    return FALSE;
}
EXPORT DWORD WINAPI SearchPathA(LPCSTR path,LPCSTR name,LPCSTR suffix,DWORD n,LPSTR result,LPSTR *file) {
    char full[PATH_CAP];
    if (!search_file(path,name,suffix,full)) return 0;
    DWORD len=copy_text(full,result,n,FALSE);
    if (file && result && len<n) {
        *file=result;
        for (DWORD i=0;i<len;i++) if (result[i]=='\\') *file=result+i+1;
    }
    return len;
}
EXPORT DWORD WINAPI SearchPathW(LPCWSTR path,LPCWSTR name,LPCWSTR suffix,DWORD n,LPWSTR result,LPWSTR *file) {
    char dirs[512],leaf[PATH_CAP],ext[PATH_CAP],full[PATH_CAP];
    if (!narrow(name,leaf) || (suffix && !narrow(suffix,ext)) ||
        (path && !WideCharToMultiByte(CP_UTF8,0,path,-1,dirs,sizeof(dirs),NULL,NULL)) ||
        !search_file(path?dirs:NULL,leaf,suffix?ext:NULL,full)) return 0;
    DWORD len=copy_text(full,result,n,TRUE);
    if (file && result && len<n) {
        *file=result;
        for (DWORD i=0;i<len;i++) if (result[i]=='\\') *file=result+i+1;
    }
    return len;
}

EXPORT BOOL WINAPI CreateProcessW(LPCWSTR app,LPWSTR cmd,LPSECURITY_ATTRIBUTES pa,LPSECURITY_ATTRIBUTES ta,
        BOOL inherit,DWORD flags,LPVOID environment,LPCWSTR dir,LPSTARTUPINFOW si,LPPROCESS_INFORMATION out) {
    if (!si || !out || (!app && !cmd)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (pa || ta || (flags&~(CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|CREATE_NO_WINDOW|DETACHED_PROCESS|NORMAL_PRIORITY_CLASS)) ||
        (environment && !(flags&CREATE_UNICODE_ENVIRONMENT)) || ((si->dwFlags&STARTF_USESTDHANDLES) && !inherit)) {
        SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
    }
    char name[PATH_CAP],cwd[PATH_CAP],*argv[65]={0},*env[65]={0};
    if ((app && !narrow(app,name)) || (dir && !narrow(dir,cwd))) return FALSE;
    char *line=cmd?utf8(cmd):NULL;
    BOOL ok=FALSE;
    WCHAR *block=environment?environment:GetEnvironmentStringsW();
    if (!block) goto end;
    if (cmd && *cmd) {
        if (!line || !win_split(line,argv,64)) { SetLastError(ERROR_INVALID_PARAMETER); goto end; }
    } else if (app) argv[0]=name;
    else { SetLastError(ERROR_INVALID_PARAMETER); goto end; }
    unsigned i=0;
    for (WCHAR *s=block;*s;) {
        if (i==64 || !(env[i++]=utf8(s))) { SetLastError(ERROR_BAD_ENVIRONMENT); goto end; }
        while (*s++) {}
    }
    BOOL detached=!!(flags&(DETACHED_PROCESS|CREATE_NO_WINDOW));
    BOOL explicit_stdio=!!(si->dwFlags&STARTF_USESTDHANDLES);
    STARTUPINFOW defaults={0};
    if (!explicit_stdio) {
        if (!detached) GetStartupInfoW(&defaults);
        si=&defaults;
    }
    char full[PATH_CAP];
    if (!executable(app?name:argv[0],full)) goto end;
    SfSpawnInfo req={.path=(ULONG_PTR)full,.cwd=dir?(ULONG_PTR)cwd:0,
        .argv=(ULONG_PTR)argv,.env=(ULONG_PTR)env,.inherit=inherit,
        .flags=(flags&CREATE_SUSPENDED?SF_SPAWN_SUSPENDED:0)|(detached?SF_SPAWN_DETACHED:0)|
               (explicit_stdio?SF_SPAWN_EXPLICIT_STDIO:0),
        .stdio={(ULONG_PTR)si->hStdInput,(ULONG_PTR)si->hStdOutput,(ULONG_PTR)si->hStdError}};
    ok=success(SfSpawn(&req,out));
end:
    for (unsigned j=0;env[j];j++) HeapFree(GetProcessHeap(),0,env[j]);
    if (!environment) FreeEnvironmentStringsW(block);
    HeapFree(GetProcessHeap(),0,line); return ok;
}
EXPORT BOOL WINAPI CreateProcessA(LPCSTR app,LPSTR cmd,LPSECURITY_ATTRIBUTES pa,LPSECURITY_ATTRIBUTES ta,
        BOOL inherit,DWORD flags,LPVOID environment,LPCSTR dir,LPSTARTUPINFOA si,LPPROCESS_INFORMATION out) {
    WCHAR name[PATH_CAP],cwd[PATH_CAP],*line=NULL;
    if ((app && !MultiByteToWideChar(CP_UTF8,0,app,-1,name,PATH_CAP)) ||
        (dir && !MultiByteToWideChar(CP_UTF8,0,dir,-1,cwd,PATH_CAP))) return FALSE;
    if (cmd) {
        int n=MultiByteToWideChar(CP_UTF8,0,cmd,-1,NULL,0);
        if (n<=0 || !(line=HeapAlloc(GetProcessHeap(),0,n*sizeof(WCHAR)))) return FALSE;
        MultiByteToWideChar(CP_UTF8,0,cmd,-1,line,n);
    }
    /* Only the layout-compatible flags and stdio fields are consumed. */
    BOOL ok=CreateProcessW(app?name:NULL,line,pa,ta,inherit,flags,environment,dir?cwd:NULL,(void *)si,out);
    HeapFree(GetProcessHeap(),0,line); return ok;
}
