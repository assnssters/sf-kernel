#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#else
#include <sys/socket.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#define CHECK(x) do { if (!(x)) { printf("policy failure %d: %s\n",__LINE__,#x); return 1; } } while (0)

int main(int argc,char **argv) {
    CHECK(argc==2);
    int enforce=!strcmp(argv[1],"enforce");
    int offline=!strcmp(argv[1],"offline");
    enforce|=offline;
#ifdef _WIN32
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
    puts("[pass] PE inherited disk, raw, WX and service-control policy plus registry rule");
#else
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
