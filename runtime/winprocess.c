#include "win.h"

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

/* In-place inverse of the loader's quoting for backslashes and double quotes. */
static BOOL split(char *src,char **argv) {
    char *dst=src;
    unsigned n=0;
    while (*src) {
        while (*src==' ' || *src=='\t') ++src;
        if (!*src) break;
        if (n==64) return FALSE;
        argv[n++]=dst;
        BOOL quote=FALSE;
        while (*src && (quote || (*src!=' ' && *src!='\t'))) {
            unsigned slashes=0;
            while (*src=='\\') { src++; slashes++; }
            unsigned copy=*src=='"'?slashes/2:slashes;
            while (copy--) *dst++='\\';
            if (*src=='"') {
                src++;
                if (slashes%2) *dst++='"';
                else if (quote && *src=='"') *dst++=*src++;
                else quote=!quote;
            } else if (*src && (quote || (*src!=' ' && *src!='\t'))) *dst++=*src++;
        }
        if (*src) src++;
        *dst++=0;
    }
    argv[n]=NULL; return n>0;
}
EXPORT BOOL WINAPI CreateProcessW(LPCWSTR app,LPWSTR cmd,LPSECURITY_ATTRIBUTES pa,LPSECURITY_ATTRIBUTES ta,
        BOOL inherit,DWORD flags,LPVOID environment,LPCWSTR dir,LPSTARTUPINFOW si,LPPROCESS_INFORMATION out) {
    if (!si || !out || (!app && !cmd)) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    if (pa || ta || (flags&~(CREATE_SUSPENDED|CREATE_UNICODE_ENVIRONMENT|CREATE_NO_WINDOW|NORMAL_PRIORITY_CLASS)) ||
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
        if (!line || !split(line,argv)) { SetLastError(ERROR_INVALID_PARAMETER); goto end; }
    } else if (app) argv[0]=name;
    else { SetLastError(ERROR_INVALID_PARAMETER); goto end; }
    unsigned i=0;
    for (WCHAR *s=block;*s;) {
        if (i==64 || !(env[i++]=utf8(s))) { SetLastError(ERROR_BAD_ENVIRONMENT); goto end; }
        while (*s++) {}
    }
    STARTUPINFOW defaults;
    if (!(si->dwFlags&STARTF_USESTDHANDLES)) { GetStartupInfoW(&defaults); si=&defaults; }
    SfSpawnInfo req={.path=(ULONG_PTR)(app?name:argv[0]),.cwd=dir?(ULONG_PTR)cwd:0,
        .argv=(ULONG_PTR)argv,.env=(ULONG_PTR)env,.suspended=!!(flags&CREATE_SUSPENDED),.inherit=inherit,
        .stdio={(ULONG_PTR)si->hStdInput,(ULONG_PTR)si->hStdOutput,(ULONG_PTR)si->hStdError}};
    LONG rc=SfSpawn(&req,out);
    if ((DWORD)rc==0xc0000034) {
        const char *leaf=(const char *)req.path;
        char full[PATH_CAP]="C:\\Apps\\";
        BOOL bare=TRUE;
        for (const char *p=leaf;*p;p++) if (*p=='/' || *p=='\\' || *p==':') bare=FALSE;
        if (bare && length(leaf)<PATH_CAP-8) {
            copy_text(leaf,full+8,PATH_CAP-8,FALSE); req.path=(ULONG_PTR)full; rc=SfSpawn(&req,out);
        }
    }
    ok=success(rc);
end:
    for (unsigned j=0;env[j];j++) HeapFree(GetProcessHeap(),0,env[j]);
    if (!environment) FreeEnvironmentStringsW(block);
    HeapFree(GetProcessHeap(),0,line); return ok;
}
