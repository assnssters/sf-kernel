#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/ioctl.h>
#include "screen.h"
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#define CHECK(x) do { if (!(x)) { printf("policy failure %d: %s\n",__LINE__,#x); return 1; } } while (0)

#ifdef _WIN32
/* The producer may write the disk. The child's executable label adds a
 * restriction after the writable section handle has been inherited. */
static int mapping_child(HANDLE inherited,int enforce) {
    char *shared=MapViewOfFile(inherited,FILE_MAP_WRITE,0,0,0);
    CHECK(enforce?!shared && GetLastError()==ERROR_ACCESS_DENIED:shared!=NULL);
    HANDLE opened=OpenFileMappingA(FILE_MAP_WRITE,FALSE,"PolicyDisk");
    CHECK(enforce?!opened && GetLastError()==ERROR_ACCESS_DENIED:opened!=NULL);
    HANDLE alias=CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,1,"Local\\PolicyDisk");
    CHECK(enforce?!alias && GetLastError()==ERROR_ACCESS_DENIED:alias && GetLastError()==ERROR_ALREADY_EXISTS);
    HANDLE read=OpenFileMappingA(FILE_MAP_READ,FALSE,"PolicyDisk");
    char *view=MapViewOfFile(read,FILE_MAP_READ,0,0,0);
    char *copy=MapViewOfFile(read,FILE_MAP_COPY,0,0,0);
    DWORD old;
    CHECK(view && copy && *view=='P' && !VirtualProtect(view,1,PAGE_READWRITE,&old));
    *copy='X';
    CHECK(FlushViewOfFile(copy,0) && *view=='P');
    if (shared) {
        *shared='A';
        CHECK(FlushViewOfFile(shared,0) && *view=='A' && *copy=='X');
    }
    HANDLE ram=CreateFileMappingA(INVALID_HANDLE_VALUE,NULL,PAGE_READWRITE,0,16,"PolicyRam");
    char *msg=MapViewOfFile(ram,FILE_MAP_WRITE,0,0,0);
    CHECK(msg && !*msg);
    *msg='R';
    CHECK(FlushViewOfFile(msg,0) && UnmapViewOfFile(msg));
    HANDLE tmp=CreateFileA("Z:/tmp/mapped.bin",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    HANDLE local=CreateFileMappingA(tmp,NULL,PAGE_READWRITE,0,4097,NULL);
    char *scratch=MapViewOfFile(local,FILE_MAP_WRITE,0,0,0);
    CHECK(scratch && CloseHandle(local) && !scratch[4096]);
    scratch[4096]='T';
    CHECK(UnmapViewOfFile(scratch));
    OVERLAPPED at={.Offset=4096};
    char result; DWORD n;
    CHECK(ReadFile(tmp,&result,1,&n,&at) && n==1 && result=='T' && CloseHandle(tmp));
    char value[16];
    CHECK(GetEnvironmentVariableA("SF_DELETE",value,sizeof(value)));
    HANDLE target=(HANDLE)(ULONG_PTR)atoi(value);
    FILE_DISPOSITION_INFO remove={TRUE};
    BOOL marked=SetFileInformationByHandle(target,FileDispositionInfo,&remove,sizeof(remove));
    CHECK(enforce?!marked && GetLastError()==ERROR_ACCESS_DENIED:marked);
    HANDLE scratch_file=CreateFileA("Z:/tmp/mapped.bin",DELETE,0,NULL,OPEN_EXISTING,0,NULL);
    CHECK(scratch_file!=INVALID_HANDLE_VALUE && SetFileInformationByHandle(scratch_file,FileDispositionInfo,&remove,sizeof(remove)));
    CHECK(CloseHandle(scratch_file) && GetFileAttributesA("Z:/tmp/mapped.bin")==INVALID_FILE_ATTRIBUTES);
    return 0;
}
static int mapping_parent(int enforce) {
    HANDLE file=CreateFileA("Z:/mapped.bin",GENERIC_READ|GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    DWORD n;
    CHECK(file!=INVALID_HANDLE_VALUE && WriteFile(file,"P",1,&n,NULL) && n==1);
    SECURITY_ATTRIBUTES sa={sizeof(sa),NULL,TRUE};
    HANDLE section=CreateFileMappingA(file,&sa,PAGE_READWRITE,0,0,"PolicyDisk");
    CHECK(section && CloseHandle(file));
    WCHAR command[]=L"policy.exe audit";
    WCHAR blocked[]=L"policy.exe enforce";
    char handle[16];
    CHECK(snprintf(handle,sizeof(handle),"%u",(unsigned)(ULONG_PTR)section)>0 && SetEnvironmentVariableA("SF_SECTION",handle));
    HANDLE target=CreateFileA("Z:/delete.bin",GENERIC_WRITE|DELETE,FILE_SHARE_DELETE,&sa,CREATE_ALWAYS,0,NULL);
    CHECK(target!=INVALID_HANDLE_VALUE && WriteFile(target,"keep",4,&n,NULL) && n==4);
    CHECK(snprintf(handle,sizeof(handle),"%u",(unsigned)(ULONG_PTR)target)>0 && SetEnvironmentVariableA("SF_DELETE",handle));
    STARTUPINFOW si={.cb=sizeof(si)};
    PROCESS_INFORMATION pi;
    CHECK(CreateProcessW(L"C:\\Apps\\policy.exe",enforce?blocked:command,NULL,NULL,TRUE,0,NULL,NULL,&si,&pi));
    CHECK(WaitForSingleObject(pi.hProcess,5000)==WAIT_OBJECT_0 && GetExitCodeProcess(pi.hProcess,&n) && !n);
    const char *view=MapViewOfFile(section,FILE_MAP_READ,0,0,0);
    CHECK(view && *view==(enforce?'P':'A'));
    CHECK(CloseHandle(target) && (GetFileAttributesA("Z:/delete.bin")!=INVALID_FILE_ATTRIBUTES)==enforce);
    puts("[pass] inherited DELETE handle obeys disk policy, tmpfs deletion allowed");
    puts("[pass] disk policy on inherited and named sections, private copies, RAM and tmpfs");
    return 0;
}
#endif

int main(int argc,char **argv) {
    CHECK(argc==2);
    int enforce=!strcmp(argv[1],"enforce");
    int offline=!strcmp(argv[1],"offline");
    enforce|=offline;
#ifdef _WIN32
    if (!strcmp(argv[1],"produce-audit") || !strcmp(argv[1],"produce-enforce"))
        return mapping_parent(!strcmp(argv[1],"produce-enforce"));
    char inherited[16];
    if (GetEnvironmentVariableA("SF_SECTION",inherited,sizeof(inherited)))
        return mapping_child((HANDLE)(ULONG_PTR)atoi(inherited),enforce);
    WSADATA data;
    CHECK(!WSAStartup(0x202,&data));
    SOCKET raw=socket(AF_INET,SOCK_RAW,1);
    CHECK(enforce?raw==INVALID_SOCKET && WSAGetLastError()==WSAEACCES:raw!=INVALID_SOCKET);
    SOCKET udp=socket(AF_INET,SOCK_DGRAM,0);
    CHECK(offline?udp==INVALID_SOCKET && WSAGetLastError()==WSAEACCES:udp!=INVALID_SOCKET);
    HANDLE file=CreateFileA("C:/Users/root/test",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    CHECK(enforce?file==INVALID_HANDLE_VALUE && GetLastError()==ERROR_ACCESS_DENIED:file!=INVALID_HANDLE_VALUE);
    CHECK(CreateFileA("Z:/tmp/allowed",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL)!=INVALID_HANDLE_VALUE);
    void *page=VirtualAlloc(NULL,4096,MEM_COMMIT|MEM_RESERVE,PAGE_READWRITE);
    DWORD old;
    CHECK(page && !!VirtualProtect(page,4096,PAGE_EXECUTE_READWRITE,&old)==!enforce);
    HKEY key;
    CHECK(RegCreateKeyExW(HKEY_CURRENT_USER,L"PolicyTest",0,NULL,0,KEY_WRITE,NULL,&key,NULL)==
          (enforce?ERROR_ACCESS_DENIED:ERROR_SUCCESS));
    SC_HANDLE manager=OpenSCManagerW(NULL,NULL,SC_MANAGER_CREATE_SERVICE);
    CHECK(manager);
    SC_HANDLE service=CreateServiceW(manager,L"PolicyProbe",NULL,DELETE,SERVICE_WIN32_OWN_PROCESS,
            SERVICE_DEMAND_START,SERVICE_ERROR_NORMAL,L"C:\\Apps\\policy.exe",NULL,NULL,NULL,NULL,NULL);
    CHECK(enforce?!service && GetLastError()==ERROR_ACCESS_DENIED:service && DeleteService(service));
    CHECK(!service || CloseServiceHandle(service));
    CHECK(CloseServiceHandle(manager));
    HDC screen=GetDC(NULL),memory=CreateCompatibleDC(screen);
    CHECK(screen && memory && GetDeviceCaps(screen,HORZRES)==640);
    BOOL copied=BitBlt(memory,0,0,1,1,screen,0,0,SRCCOPY|CAPTUREBLT);
    CHECK(enforce?!copied && GetLastError()==ERROR_ACCESS_DENIED:copied);
    CHECK(DeleteDC(memory) && ReleaseDC(NULL,screen));
    puts("[pass] PE inherited screen capture policy");
    puts("[pass] PE inherited disk, raw, WX and service-control policy plus registry rule");
#else
    SfDisplayInfo info;
    CHECK(!ioctl(0,SF_DISPLAY_INFO,&info) && info.width==640 && info.height==480);
    unsigned pixel=0xffffffff;
    SfCapture r={639,479,1,1,(uintptr_t)&pixel};
    int copied=ioctl(0,SF_DISPLAY_CAPTURE,&r);
    CHECK(enforce?copied==-1 && errno==EACCES && pixel==0xffffffff:!copied && pixel==0x16253b);
    if (!enforce) {
        r.w=2;
        CHECK(ioctl(0,SF_DISPLAY_CAPTURE,&r)==-1 && errno==EINVAL);
        r.w=1; r.x=UINT32_MAX;
        CHECK(ioctl(0,SF_DISPLAY_CAPTURE,&r)==-1 && errno==EINVAL);
        r.x=0; r.pixels=0;
        CHECK(ioctl(0,SF_DISPLAY_CAPTURE,&r)==-1 && errno==EFAULT);
    }
    puts("[pass] ELF screen capture policy");
    int raw=socket(AF_INET,SOCK_RAW,1);
    CHECK(enforce?raw==-1 && errno==EACCES:raw>=0);
    int udp=socket(AF_INET,SOCK_DGRAM,0);
    CHECK(offline?udp==-1 && errno==EACCES:udp>=0);
    int fd=open("/root/test",O_CREAT|O_WRONLY,0600);
    CHECK(enforce?fd==-1 && errno==EACCES:fd>=0);
    CHECK(open("/tmp/local",O_CREAT|O_WRONLY,0600)>=0);
    void *page=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    CHECK(page!=MAP_FAILED);
    CHECK(mprotect(page,4096,PROT_READ|PROT_WRITE|PROT_EXEC)==(enforce?-1:0));
    CHECK(mount("none","/mnt","tmpfs",0,NULL)==(enforce?-1:0));
    puts("[pass] ELF disk, raw, WX and mount policy");
    int pid=fork(),status;
    CHECK(pid>=0);
    if (!pid) {
        execl("/Windows/Apps/policy.exe","policy.exe",argv[1],(char *)NULL);
        _exit(99);
    }
    CHECK(waitpid(pid,&status,0)==pid && status==0);
#endif
    return 0;
}
