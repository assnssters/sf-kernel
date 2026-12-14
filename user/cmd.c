/* Both entry points use CreateProcess, including for paths on Z:. */
#include "wincli.h"
#include "win_command.h"

enum { LIMIT=32768 };
static int leaving,status,echo=1;
static char line[LIMIT],expanded[LIMIT],command[LIMIT];

static int launch(char *text) {
    STARTUPINFOA si={.cb=sizeof(si)};
    PROCESS_INFORMATION child;
    if (!CreateProcessA(NULL,text,NULL,NULL,FALSE,0,NULL,NULL,&si,&child)) {
        DWORD error=GetLastError();
        fprintf(stderr,"%s: %s (error %lu)\n",text,error==ERROR_BAD_EXE_FORMAT?"invalid Windows executable":
                error==ERROR_FILE_NOT_FOUND?"Windows executable not found":"cannot launch",error);
        return error==ERROR_FILE_NOT_FOUND?9009:error;
    }
    CloseHandle(child.hThread);
    DWORD code=1;
    if (WaitForSingleObject(child.hProcess,INFINITE)==WAIT_OBJECT_0) GetExitCodeProcess(child.hProcess,&code);
    CloseHandle(child.hProcess); return code;
}
/* Preserve the exact CRT quoting of separately supplied arguments. */
static char *tail(int skip) {
    char *p=GetCommandLineA();
    while (skip-- && p && *p) {
        int quoted=0,slashes=0;
        for (;*p;p++) {
            if (!quoted && (*p==' ' || *p=='\t')) break;
            if (*p=='"' && !(slashes&1)) quoted=!quoted;
            slashes=*p=='\\'?slashes+1:0;
        }
        while (*p==' ' || *p=='\t') p++;
    }
    return p;
}
static int expand(char *s) {
    unsigned used=0;
    while (*s) {
        char *end=*s=='%'?strchr(s+1,'%'):NULL;
        if (!end) {
            if (used+1>=LIMIT) return 0;
            expanded[used++]=*s++; continue;
        }
        *end=0; s++;
        char value[512]; DWORD size;
        if (same(s,"ERRORLEVEL")) size=snprintf(value,sizeof(value),"%d",status);
        else if (same(s,"CD")) size=GetCurrentDirectoryA(sizeof(value),value);
        else size=GetEnvironmentVariableA(s,value,sizeof(value));
        if (size>=sizeof(value) || size>=LIMIT-used) return 0;
        memcpy(expanded+used,value,size); used+=size; s=end+1;
    }
    expanded[used]=0; return 1;
}
static int environment(int n,char **v) {
    if (n==1) {
        WCHAR *block=GetEnvironmentStringsW();
        if (!block) return 1;
        for (WCHAR *s=block;*s;s+=wcslen(s)+1) {
            char out[512];
            if (WideCharToMultiByte(CP_UTF8,0,s,-1,out,sizeof(out),NULL,NULL)) puts(out);
        }
        FreeEnvironmentStringsW(block); return 0;
    }
    char text[512]={0};
    for (int i=1;i<n;i++) {
        if (strlen(text)+strlen(v[i])+1>=sizeof(text)) return 1;
        if (i>1) strcat(text," ");
        strcat(text,v[i]);
    }
    char *eq=strchr(text,'=');
    if (eq) { *eq++=0; return !SetEnvironmentVariableA(text,*eq?eq:NULL); }
    char value[512];
    DWORD len=GetEnvironmentVariableA(text,value,sizeof(value));
    if (!len || len>=sizeof(value)) return 1;
    printf("%s=%s\n",text,value); return 0;
}
static int run(char *s) {
    char *v[65],cwd[MAX_PATH];
    if (!expand(s)) return 1;
    strcpy(command,expanded);
    int n=win_split(expanded,v,64);
    if (!n) return *command?1:0;
    char *op=v[0];
    if (same(op,"exit")) { leaving=1; return n>1 && !same(v[n-1],"/b")?atoi(v[n-1]):status; }
    if (same(op,"rem")) return status;
    if (same(op,"help") || same(op,"/?")) {
        puts("cmd.exe [/d] [/q] [/c command | /k command]\n"
             "cd  chdir  cls  copy  del  dir  echo  erase  exit  help  md  mkdir  move\n"
             "path  rd  rem  ren  rename  rmdir  set  type  ver  Windows EXE programs"); return 0;
    }
    if (same(op,"ver")) { puts("SF Windows NT [Version 10.0.22621]"); return 0; }
    if (same(op,"cls")) { printf("\033[2J\033[H"); return 0; }
    if (same(op,"echo.")) { puts(""); return 0; }
    if (same(op,"echo")) {
        if (n==1) printf("ECHO is %s.\n",echo?"on":"off");
        else if (n==2 && (same(v[1],"on") || same(v[1],"off"))) echo=same(v[1],"on");
        else for (int i=1;i<n;i++) printf("%s%s",v[i],i+1<n?" ":"\n");
        return 0;
    }
    if (same(op,"set")) return environment(n,v);
    if (same(op,"path")) {
        if (n>1) return !SetEnvironmentVariableA("PATH",v[1]);
        char *args[]={op,"PATH"}; return environment(2,args);
    }
    if (same(op,"cd") || same(op,"chdir") || same(op,"cd..") || same(op,"cd\\") || (op[0] && op[1]==':' && !op[2])) {
        if (n==1 && (same(op,"cd") || same(op,"chdir"))) {
            if (!GetCurrentDirectoryA(sizeof(cwd),cwd)) return 1;
            puts(cwd); return 0;
        }
        char *path=n>1?v[n-1]:op[1]==':'?op:op+2;
        return SetCurrentDirectoryA(path)?0:failed(path);
    }
    if (same(op,"dir")) {
        int brief=n>1 && same(v[1],"/b");
        return directory(n>1+brief?v[1+brief]:".",brief);
    }
    if (same(op,"type")) {
        if (n<2) return 1;
        for (int i=1;i<n;i++) if (display_file(v[i])) return 1;
        return 0;
    }
    if (same(op,"md") || same(op,"mkdir")) return n!=2 || !CreateDirectoryA(v[1],NULL);
    if (same(op,"rd") || same(op,"rmdir")) return n!=2 || !RemoveDirectoryA(v[1]);
    if (same(op,"del") || same(op,"erase")) return n!=2 || !DeleteFileA(v[1]);
    if (same(op,"copy")) return n!=3 || !CopyFileA(v[1],v[2],FALSE);
    if (same(op,"ren") || same(op,"rename") || same(op,"move")) return n!=3 || !MoveFileA(v[1],v[2]);
    return launch(command);
}
static void execute(char *text) {
    int enabled=1;
    while (*text && !leaving) {
        char *end=text;
        int quoted=0,slashes=0;
        for (;*end;end++) {
            if (*end=='"' && !(slashes&1)) quoted=!quoted;
            if (!quoted && (*end=='&' || (*end=='|' && end[1]=='|'))) break;
            slashes=*end=='\\'?slashes+1:0;
        }
        char separator=*end;
        if (separator) *end++=0;
        if (enabled) status=run(text);
        enabled=1;
        if (separator && *end==separator) { end++; enabled=separator=='&'?!status:!!status; }
        text=end;
    }
}
int main(int argc,char **argv) {
    if (same(program(),"winrun")) {
        if (argc<2 || same(argv[1],"--help")) { puts("Usage: winrun PROGRAM [ARG ...]"); return argc<2?2:0; }
        char *cmd=tail(1); return cmd?launch(cmd):1;
    }
    int i=1;
    for (;i<argc;i++) {
        if (same(argv[i],"/q")) echo=0;
        else if (!same(argv[i],"/d") && !same(argv[i],"/s")) break;
    }
    if (i<argc && same(argv[i],"/?")) { char help[]="help"; return run(help); }
    if (i<argc) {
        int once=same(argv[i],"/c");
        if (!once && !same(argv[i],"/k")) return 2;
        ++i;
        char *cmd=i+1==argc?argv[i]:tail(i);
        if (!cmd) return 1;
        execute(cmd);
        if (once) return status;
    } else if (echo) puts("SF Windows command processor. Type HELP for commands.");
    while (!leaving) {
        char cwd[MAX_PATH];
        if (echo && GetCurrentDirectoryA(sizeof(cwd),cwd)) printf("%s>",cwd);
        if (!fgets(line,sizeof(line),stdin)) break;
        char *end=strchr(line,'\n'); if (end) *end=0;
        end=strchr(line,'\r'); if (end) *end=0;
        execute(line);
    }
    return status;
}
