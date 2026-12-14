#include <windows.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { printf("WOW64 failed at line %d, error %lu\n",__LINE__,GetLastError()); return 1; } } while (0)
static DWORD index_tls,main_id;
static volatile unsigned events;
static void NTAPI callback(void *module,DWORD reason,void *reserved) {
    (void)module; (void)reserved;
    events|=1u<<reason;
}
PIMAGE_TLS_CALLBACK tls_cb __attribute__((section(".CRT$XLB"),used))=callback;
static DWORD WINAPI thread(void *arg) {
    CHECK(GetCurrentThreadId()!=main_id && (events&4) && !TlsGetValue(index_tls));
    CHECK(TlsSetValue(index_tls,arg) && TlsGetValue(index_tls)==arg);
    return 0x12345678;
}
int main(int argc,char **argv) {
    BOOL wow; DWORD type,n;
    CHECK(sizeof(void *)==4 && (events&2) && GetModuleHandleA(NULL)!=(HMODULE)0x77000000);
    CHECK(IsWow64Process(GetCurrentProcess(),&wow) && wow);
    CHECK(GetBinaryTypeA("C:\\Apps\\wow.exe",&type) && type==SCS_32BIT_BINARY);
    CHECK(GetBinaryTypeW(L"C:\\Windows\\System32\\cmd.exe",&type) && type==SCS_64BIT_BINARY);
    CHECK(argc==4 && !strcmp(argv[1],"Việt Nam 🌏") && !*argv[2] && !strcmp(argv[3],"a\"b\\"));
    CHECK(strstr(GetCommandLineA(),"Việt Nam 🌏"));
    HANDLE f=CreateFileW(L"Z:\\tmp\\Thử 🌏.txt",GENERIC_WRITE,0,NULL,CREATE_ALWAYS,0,NULL);
    CHECK(f!=INVALID_HANDLE_VALUE && WriteFile(f,argv[1],strlen(argv[1]),&n,NULL) && n==strlen(argv[1]) && CloseHandle(f));
    f=CreateFileW(L"Z:\\tmp\\Thử 🌏.txt",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    char buf[64]={0};
    CHECK(f!=INVALID_HANDLE_VALUE && ReadFile(f,buf,sizeof(buf),&n,NULL) && CloseHandle(f) && !strcmp(buf,argv[1]));
    main_id=GetCurrentThreadId(); index_tls=TlsAlloc();
    CHECK(index_tls!=TLS_OUT_OF_INDEXES && TlsSetValue(index_tls,(void *)42));
    HANDLE t=CreateThread(NULL,0,thread,(void *)99,CREATE_SUSPENDED,&n);
    CHECK(t && n!=main_id && ResumeThread(t)==1 && WaitForSingleObject(t,5000)==0);
    CHECK(GetExitCodeThread(t,&n) && n==0x12345678 && CloseHandle(t) && (events&8));
    CHECK(TlsGetValue(index_tls)==(void *)42 && TlsFree(index_tls));
    STARTUPINFOW si={.cb=sizeof(si)}; PROCESS_INFORMATION p;
    WCHAR cmd[]=L"cmd /c exit 37";
    CHECK(CreateProcessW(NULL,cmd,NULL,NULL,FALSE,CREATE_SUSPENDED,NULL,NULL,&si,&p));
    CHECK(IsWow64Process(p.hProcess,&wow) && !wow && ResumeThread(p.hThread)==1);
    CHECK(WaitForSingleObject(p.hProcess,5000)==0 && GetExitCodeProcess(p.hProcess,&n) && n==37);
    CHECK(CloseHandle(p.hThread) && CloseHandle(p.hProcess));
    puts("[pass] PE32 HIGHLOW, UTF-8 argv, UTF-16 I/O, TLS, thread and x64 child");
    return 0;
}
