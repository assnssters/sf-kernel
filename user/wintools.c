/* Small console utilities for SF's Windows environment. */
#include <winsock2.h>
#include <iphlpapi.h>
#include <tlhelp32.h>
#include "wincli.h"

static int tasks(void) {
    HANDLE h=CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0);
    if (h==INVALID_HANDLE_VALUE) return failed("snapshot");
    PROCESSENTRY32 p={.dwSize=sizeof(p)};
    puts("   PID   PPID  Threads  Image Name");
    int count=0;
    if (Process32First(h,&p)) do {
        printf("%6lu %6lu %8lu  %s\n",p.th32ProcessID,p.th32ParentProcessID,p.cntThreads,p.szExeFile);
        count++;
    } while (Process32Next(h,&p));
    CloseHandle(h); return !count;
}
static int system_info(void) {
    SYSTEM_INFO cpu; GetNativeSystemInfo(&cpu);
    MEMORYSTATUSEX mem={.dwLength=sizeof(mem)};
    if (!GlobalMemoryStatusEx(&mem)) return failed("memory");
    printf("SF Windows NT 10.0.22621\nProcessors: %lu x %s\nPage size: %lu\n"
           "Physical memory: %llu MiB, available: %llu MiB\nUptime: %llu s\n",
           cpu.dwNumberOfProcessors,cpu.wProcessorArchitecture==9?"AMD64":"x86",cpu.dwPageSize,
           mem.ullTotalPhys>>20,mem.ullAvailPhys>>20,GetTickCount64()/1000);
    ULARGE_INTEGER total,free;
    if (GetDiskFreeSpaceExW(L"C:\\",NULL,&total,&free)) printf("Disk: %llu MiB, free: %llu MiB\n",total.QuadPart>>20,free.QuadPart>>20);
    return 0;
}
static void address(const char *name,SOCKET_ADDRESS a) {
    const BYTE *ip=(void *)&((struct sockaddr_in *)a.lpSockaddr)->sin_addr;
    printf("  %s: %u.%u.%u.%u\n",name,ip[0],ip[1],ip[2],ip[3]);
}
static int adapters(int mac_only) {
    ULONG size=0,flags=GAA_FLAG_INCLUDE_GATEWAYS;
    ULONG rc=GetAdaptersAddresses(AF_INET,flags,NULL,NULL,&size);
    if (rc==ERROR_NO_DATA) { puts("No active IPv4 adapter"); return 0; }
    if (rc!=ERROR_BUFFER_OVERFLOW) return 1;
    IP_ADAPTER_ADDRESSES *list=malloc(size);
    if (!list) return 1;
    rc=GetAdaptersAddresses(AF_INET,flags,NULL,list,&size);
    if (!rc) for (IP_ADAPTER_ADDRESSES *a=list;a;a=a->Next) {
        printf("%s  ",a->AdapterName);
        for (unsigned i=0;i<a->PhysicalAddressLength;i++) printf("%s%02X",i?"-":"",a->PhysicalAddress[i]);
        putchar('\n');
        if (mac_only) continue;
        if (a->FirstUnicastAddress) address("IPv4 Address",a->FirstUnicastAddress->Address);
        if (a->FirstGatewayAddress) address("Default Gateway",a->FirstGatewayAddress->Address);
        if (a->FirstDnsServerAddress) address("DNS Server",a->FirstDnsServerAddress->Address);
        printf("  MTU: %lu\n",a->Mtu);
    }
    free(list); return !!rc;
}
static int show_value(HKEY key,const char *name) {
    DWORD type,n=512;
    union { DWORD number; char text[513]; } value={0};
    if (RegQueryValueExA(key,name,NULL,&type,(BYTE *)&value,&n)) return 1;
    printf("  %s    ",*name?name:"(Default)");
    if (type==REG_DWORD && n==4) printf("REG_DWORD    0x%lx\n",value.number);
    else if (type==REG_SZ) printf("REG_SZ    %s\n",value.text);
    else printf("Type %lu, %lu bytes\n",type,n);
    return 0;
}
static int list_key(HKEY key) {
    char name[256];
    for (DWORD i=0;;i++) {
        DWORD n=sizeof(name);
        LONG rc=RegEnumKeyExA(key,i,name,&n,NULL,NULL,NULL,NULL);
        if (rc==ERROR_NO_MORE_ITEMS) break;
        if (rc) return 1;
        printf("  [%s]\n",name);
    }
    for (DWORD i=0;;i++) {
        WCHAR w[64]; DWORD n=64;
        LONG rc=RegEnumValueW(key,i,w,&n,NULL,NULL,NULL,NULL);
        if (rc==ERROR_NO_MORE_ITEMS) return 0;
        if (rc || !WideCharToMultiByte(CP_UTF8,0,w,-1,name,sizeof(name),NULL,NULL) || show_value(key,name)) return 1;
    }
}
static int registry(int n,char **v) {
    if (n==1 || same(v[1],"/?")) {
        puts("Registry Editor   HKCU  HKLM  HKU\nreg query KEY [/v NAME]\nreg add KEY [/v NAME /t REG_SZ|REG_DWORD /d DATA] [/f]\nreg delete KEY /v NAME /f");
        return 0;
    }
    int add=same(v[1],"add"),del=same(v[1],"delete"),force=0;
    int index=add || del || same(v[1],"query")?2:1;
    if (n<=index) return 2;
    char *root=v[index],*sub=strchr(root,'\\');
    if (sub) *sub++=0;
    HKEY parent=same(root,"HKCU") || same(root,"HKEY_CURRENT_USER")?HKEY_CURRENT_USER:
                same(root,"HKLM") || same(root,"HKEY_LOCAL_MACHINE")?HKEY_LOCAL_MACHINE:
                same(root,"HKU") || same(root,"HKEY_USERS")?HKEY_USERS:NULL;
    if (!parent) return 2;
    const char *name=NULL,*data=NULL,*type="REG_SZ";
    for (int i=index+1;i<n;i++) {
        if (same(v[i],"/f")) force=1;
        else if (same(v[i],"/ve")) name="";
        else if (i+1>=n) return 2;
        else if (same(v[i],"/v")) name=v[++i];
        else if (same(v[i],"/d")) data=v[++i];
        else if (same(v[i],"/t")) type=v[++i];
        else return 2;
    }
    HKEY key;
    LONG rc=add?RegCreateKeyExA(parent,sub,0,NULL,0,KEY_WRITE,NULL,&key,NULL):
                RegOpenKeyExA(parent,sub,0,del?KEY_WRITE:KEY_READ,&key);
    if (rc) { printf("Registry error %ld\n",rc); return 1; }
    if (del) rc=force && name?RegDeleteValueA(key,name):ERROR_INVALID_PARAMETER;
    else if (add) {
        if (data || name) {
            if (!data) data="";
            if (same(type,"REG_SZ")) rc=RegSetValueExA(key,name,0,REG_SZ,(BYTE *)data,strlen(data)+1);
            else if (same(type,"REG_DWORD")) {
                char *end; DWORD value=strtol(data,&end,0);
                rc=!*data || *end?ERROR_INVALID_DATA:RegSetValueExA(key,name,0,REG_DWORD,(BYTE *)&value,4);
            } else rc=ERROR_INVALID_PARAMETER;
        }
    } else rc=name?show_value(key,name):list_key(key);
    RegCloseKey(key);
    if (rc) printf("Registry error %ld\n",rc);
    else if (add || del) puts("The operation completed successfully.");
    return !!rc;
}
static int tree(const char *path,int depth) {
    char child[192];
    if (depth>=14 || strlen(path)+3>sizeof(child)) return 1;
    strcpy(child,path); strcat(child,"\\*");
    WIN32_FIND_DATAA d; HANDLE h=FindFirstFileA(child,&d);
    if (h==INVALID_HANDLE_VALUE) return GetLastError()!=ERROR_FILE_NOT_FOUND;
    int rc=0;
    do {
        if (!strcmp(d.cFileName,".") || !strcmp(d.cFileName,"..")) continue;
        for (int i=0;i<depth;i++) printf("  ");
        puts(d.cFileName);
        if ((d.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))!=FILE_ATTRIBUTE_DIRECTORY) continue;
        if (strlen(path)+strlen(d.cFileName)+2>sizeof(child)) { rc=1; continue; }
        strcpy(child,path); strcat(child,"\\"); strcat(child,d.cFileName); rc|=tree(child,depth+1);
    } while (FindNextFileA(h,&d));
    FindClose(h); return rc;
}
static int compare(const char *a,const char *b) {
    FILE *f=fopen(a,"rb"),*g=fopen(b,"rb");
    int rc=2;
    if (f && g) {
        char x[2048],y[2048]; size_t n;
        do {
            n=fread(x,1,sizeof(x),f);
            rc=n!=fread(y,1,sizeof(y),g) || memcmp(x,y,n);
        } while (!rc && n);
        if (ferror(f) || ferror(g)) rc=2;
    }
    if (f) fclose(f);
    if (g) fclose(g);
    puts(rc==2?"Read error":rc?"Files differ":"No differences encountered"); return rc;
}
static int find(int n,char **v) {
    int ignore=n>1 && same(v[1],"/i"),rc=1;
    if (n<2+ignore || n>3+ignore) return 2;
    char *word=v[1+ignore],text[2048];
    FILE *f=n==3+ignore?fopen(v[2+ignore],"rb"):stdin;
    if (!f) return 2;
    while (fgets(text,sizeof(text),f)) {
        for (char *p=text;*p;p++) if (!(ignore?_strnicmp(p,word,strlen(word)):strncmp(p,word,strlen(word)))) {
            fputs(text,stdout); rc=0; break;
        }
    }
    if (ferror(f)) rc=2;
    if (f!=stdin) fclose(f);
    return rc;
}
static int graphical(const char *tool,const char *path) {
    char line[MAX_PATH+32];
    if (same(tool,"notepad.exe")) {
        if (path && !SetEnvironmentVariableA("SF_NOTEPAD_FILE",path)) return failed(path);
        strcpy(line,"Z:\\.sfgui\\notes.exe");
    } else snprintf(line,sizeof(line),"Z:\\.sfgui\\winpanel.exe %s",tool);
    STARTUPINFOA si={.cb=sizeof(si)};
    PROCESS_INFORMATION info;
    if (!CreateProcessA(NULL,line,NULL,NULL,FALSE,0,NULL,NULL,&si,&info)) return failed(tool);
    CloseHandle(info.hThread);
    DWORD code=1;
    if (WaitForSingleObject(info.hProcess,INFINITE)==WAIT_OBJECT_0) GetExitCodeProcess(info.hProcess,&code);
    CloseHandle(info.hProcess); return code;
}
static int calculator(char *s) {
    char *end; long a=strtol(s,&end,10);
    if (end==s) return 2;
    while (*end==' ') end++;
    char op=*end;
    if (!op) return 2;
    s=end+1; long b=strtol(s,&end,10);
    if (s==end || *end) return 2;
    long long x=a,y=b;
    if (op=='*') x*=y;
    else if (op=='+') x+=y;
    else if (op=='-') x-=y;
    else if (op=='/' && y) x/=y;
    else return 2;
    printf("%lld\n",x); return 0;
}
int main(int argc,char **argv) {
    const char *tool=program();
    char *arg=argc>1?argv[1]:NULL;
    int gui=arg && same(arg,"/gui");
    if ((gui || !arg || same(tool,"notepad.exe")) && (same(tool,"taskmgr.exe") || same(tool,"regedit.exe") ||
        same(tool,"explorer.exe") || same(tool,"calc.exe") || same(tool,"notepad.exe")) && GetSystemMetrics(SM_CXSCREEN)>=800)
        return graphical(tool,gui?(argc>2?argv[2]:NULL):arg);
    if (same(tool,"tasklist.exe") || same(tool,"taskmgr.exe")) return tasks();
    if (same(tool,"systeminfo.exe")) return system_info();
    if (same(tool,"ipconfig.exe") || same(tool,"getmac.exe")) return adapters(same(tool,"getmac.exe"));
    if (same(tool,"reg.exe") || same(tool,"regedit.exe")) return registry(argc,argv);
    if (same(tool,"explorer.exe")) return directory(arg?arg:".",0);
    if (same(tool,"tree.exe")) return tree(arg?arg:".",0);
    if (same(tool,"more.exe")) return display_file(arg);
    if (same(tool,"fc.exe")) return argc==3?compare(arg,argv[2]):2;
    if (same(tool,"findstr.exe") || same(tool,"find.exe")) return find(argc,argv);
    if (same(tool,"xcopy.exe")) return argc==3?(CopyFileA(arg,argv[2],FALSE)?0:failed(arg)):2;
    if (same(tool,"attrib.exe")) {
        if (argc==3 && (same(arg,"+r") || same(arg,"-r"))) return !SetFileAttributesA(argv[2],*arg=='+'?FILE_ATTRIBUTE_READONLY:0);
        if (!arg) return 2;
        DWORD a=GetFileAttributesA(arg);
        if (a==INVALID_FILE_ATTRIBUTES) return failed(arg);
        printf("%c%c  %s\n",(a&FILE_ATTRIBUTE_READONLY)?'R':' ',(a&FILE_ATTRIBUTE_DIRECTORY)?'D':' ',arg); return 0;
    }
    if (same(tool,"where.exe")) {
        char path[MAX_PATH];
        if (!arg || !SearchPathA(NULL,arg,".exe",sizeof(path),path,NULL)) return 1;
        puts(path); return 0;
    }
    if (same(tool,"hostname.exe") || same(tool,"whoami.exe")) {
        char buf[512];
        DWORD n=GetEnvironmentVariableA(same(tool,"hostname.exe")?"COMPUTERNAME":"USERNAME",buf,sizeof(buf));
        if (!n || n>=sizeof(buf)) return 1;
        puts(buf); return 0;
    }
    if (same(tool,"timeout.exe")) {
        if (argc==3 && same(arg,"/t")) arg=argv[2];
        if (!arg) return 2;
        char *end; int seconds=strtol(arg,&end,10);
        if (*end || seconds<0 || seconds>99999) return 2;
        Sleep(1000*seconds); return 0;
    }
    if (same(tool,"calc.exe") && arg) return calculator(arg);
    if (same(tool,"notepad.exe") && arg) return display_file(arg);
    puts("Open this application from SF Desktop or supply a file or expression."); return 2;
}
