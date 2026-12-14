#include "win.h"

IMPORT LONG NtCreateEvent(HANDLE *,DWORD,void *,DWORD,BOOL);
IMPORT LONG NtOpenEvent(HANDLE *,DWORD,void *);
IMPORT LONG NtSetEvent(HANDLE,LONG *);
IMPORT LONG NtResetEvent(HANDLE,LONG *);
IMPORT LONG NtCreateSemaphore(HANDLE *,DWORD,void *,LONG,LONG);
IMPORT LONG NtOpenSemaphore(HANDLE *,DWORD,void *);
IMPORT LONG NtReleaseSemaphore(HANDLE,LONG,LONG *);
IMPORT LONG NtCreateMutant(HANDLE *,DWORD,void *,BOOL);
IMPORT LONG NtOpenMutant(HANDLE *,DWORD,void *);
IMPORT LONG NtReleaseMutant(HANDLE,LONG *);
IMPORT LONG NtWaitForMultipleObjects(DWORD,const HANDLE *,DWORD,BOOL,const LONGLONG *);
IMPORT LONG NtDuplicateObject(HANDLE,HANDLE,HANDLE,HANDLE *,DWORD,ULONG,ULONG);
IMPORT LONG NtOpenProcess(HANDLE *,DWORD,void *,ULONG_PTR *);
IMPORT LONG NtCreateSection(HANDLE *,DWORD,void *,LARGE_INTEGER *,DWORD,DWORD,HANDLE);
IMPORT LONG NtOpenSection(HANDLE *,DWORD,void *);
IMPORT LONG NtMapViewOfSection(HANDLE,HANDLE,void **,ULONG_PTR,SIZE_T,LARGE_INTEGER *,SIZE_T *,DWORD,DWORD,DWORD);
IMPORT LONG NtFlushVirtualMemory(HANDLE,void **,SIZE_T *,Io *);
IMPORT LONG NtUnmapViewOfSection(HANDLE,void *);
IMPORT LONG SfPort(HANDLE,void *,ULONG_PTR,ULONG_PTR);
IMPORT LONG SfWaitAddress(ULONG_PTR,volatile void *,const void *,DWORD);

EXPORT DWORD WINAPI WaitForSingleObjectEx(HANDLE h,DWORD ms,BOOL alertable) {
    (void)alertable; /* SF has no APC queue. */
    return WaitForSingleObject(h,ms);
}
/* The exclusive state is -1. Otherwise the word counts shared owners. */
EXPORT void WINAPI InitializeSRWLock(PSRWLOCK lock) { lock->Ptr=NULL; }
static BOOL try_acquire(PSRWLOCK lock,BOOL exclusive) {
    void *v=__atomic_load_n(&lock->Ptr,__ATOMIC_RELAXED);
    if (v==(void *)-1 || (exclusive && v)) return FALSE;
    void *next=exclusive?(void *)-1:(void *)((ULONG_PTR)v+1);
    return __atomic_compare_exchange_n(&lock->Ptr,&v,next,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED);
}
static void acquire(PSRWLOCK lock,BOOL exclusive) {
    for (;;) {
        void *v=__atomic_load_n(&lock->Ptr,__ATOMIC_RELAXED);
        if (try_acquire(lock,exclusive)) return;
        if (v==(void *)-1 || (exclusive && v)) WaitOnAddress(lock,&v,sizeof(v),INFINITE);
    }
}
EXPORT BOOLEAN WINAPI TryAcquireSRWLockExclusive(PSRWLOCK l) { return try_acquire(l,TRUE); }
EXPORT BOOLEAN WINAPI TryAcquireSRWLockShared(PSRWLOCK l) { return try_acquire(l,FALSE); }
EXPORT void WINAPI AcquireSRWLockExclusive(PSRWLOCK l) { acquire(l,TRUE); }
EXPORT void WINAPI AcquireSRWLockShared(PSRWLOCK l) { acquire(l,FALSE); }
EXPORT void WINAPI ReleaseSRWLockExclusive(PSRWLOCK l) {
    __atomic_store_n(&l->Ptr,NULL,__ATOMIC_RELEASE); WakeByAddressAll(l);
}
EXPORT void WINAPI ReleaseSRWLockShared(PSRWLOCK l) {
    if (!__atomic_sub_fetch(&l->Ptr,1,__ATOMIC_RELEASE)) WakeByAddressAll(l);
}
static SRWLOCK lists;
EXPORT VOID WINAPI InitializeSListHead(PSLIST_HEADER h) { *h=(SLIST_HEADER){.HeaderX64.HeaderType=1}; }
EXPORT PSLIST_ENTRY WINAPI InterlockedPushEntrySList(PSLIST_HEADER h,PSLIST_ENTRY e) {
    AcquireSRWLockExclusive(&lists);
    PSLIST_ENTRY old=(void *)((ULONG_PTR)h->HeaderX64.NextEntry<<4);
    e->Next=old; h->HeaderX64.NextEntry=(ULONG_PTR)e>>4; h->HeaderX64.Depth++; h->HeaderX64.Sequence++;
    ReleaseSRWLockExclusive(&lists); return old;
}
EXPORT PSLIST_ENTRY WINAPI InterlockedFlushSList(PSLIST_HEADER h) {
    AcquireSRWLockExclusive(&lists);
    PSLIST_ENTRY old=(void *)((ULONG_PTR)h->HeaderX64.NextEntry<<4);
    h->HeaderX64.NextEntry=0; h->HeaderX64.Depth=0; h->HeaderX64.Sequence++;
    ReleaseSRWLockExclusive(&lists); return old;
}
EXPORT PSLIST_ENTRY WINAPI InterlockedPopEntrySList(PSLIST_HEADER h) {
    AcquireSRWLockExclusive(&lists);
    PSLIST_ENTRY e=(void *)((ULONG_PTR)h->HeaderX64.NextEntry<<4);
    if (e) { h->HeaderX64.NextEntry=(ULONG_PTR)e->Next>>4; h->HeaderX64.Depth--; h->HeaderX64.Sequence++; }
    ReleaseSRWLockExclusive(&lists); return e;
}
EXPORT USHORT WINAPI QueryDepthSList(PSLIST_HEADER h) { return h->HeaderX64.Depth; }

/* Local and unqualified Win32 names select the caller's terminal session.
 * Keep the Global prefix so the kernel can match it across sessions. */
typedef struct { USHORT length,max; LPCWSTR text; } Name;
typedef struct { ULONG_PTR size; HANDLE root; Name *name; ULONG_PTR flags; void *security,*qos; } Attributes;
static BOOL attributes(Attributes *attr,Name *str,LPSECURITY_ATTRIBUTES sa,LPCWSTR name,BOOL create) {
    if (sa && (sa->nLength<sizeof(*sa) || sa->lpSecurityDescriptor)) {
        SetLastError(ERROR_NOT_SUPPORTED); return FALSE;
    }
    *attr=(Attributes){.size=sizeof(*attr),.flags=(sa && sa->bInheritHandle?2:0)|(create?128:0)};
    if (!name) {
        if (!create) SetLastError(ERROR_INVALID_PARAMETER);
        return create;
    }
    unsigned i=0;
    while (L"Local\\"[i] && name[i]==L"Local\\"[i]) ++i;
    unsigned prefix=0;
    if (i==6) name+=6;
    else {
        i=0;
        while (L"Global\\"[i] && name[i]==L"Global\\"[i]) ++i;
        if (i==7) prefix=7;
    }
    unsigned n=prefix;
    while (n<PATH_CAP && name[n] && name[n]!='\\') n++;
    if (n==prefix || n==PATH_CAP || name[n]) { SetLastError(ERROR_INVALID_NAME); return FALSE; }
    *str=(Name){2*n,2*n+2,name}; attr->name=str;
    return TRUE;
}
static HANDLE created(LONG rc,HANDLE h) {
    if (rc<0) { success(rc); return NULL; }
    SetLastError(rc==0x40000000?ERROR_ALREADY_EXISTS:ERROR_SUCCESS);
    return h;
}
static BOOL wide_name(LPCSTR name,WCHAR *out) {
    return !name || MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,name,-1,out,PATH_CAP)>0;
}
EXPORT HANDLE WINAPI CreateEventExW(LPSECURITY_ATTRIBUTES sa,LPCWSTR name,DWORD flags,DWORD access) {
    Attributes attr; Name str; HANDLE h=NULL;
    if (flags&~3u) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if (!attributes(&attr,&str,sa,name,TRUE)) return NULL;
    LONG rc=NtCreateEvent(&h,access,&attr,!(flags&CREATE_EVENT_MANUAL_RESET),!!(flags&CREATE_EVENT_INITIAL_SET));
    return created(rc,h);
}
EXPORT HANDLE WINAPI CreateEventExA(LPSECURITY_ATTRIBUTES sa,LPCSTR name,DWORD flags,DWORD access) {
    WCHAR s[PATH_CAP]; return wide_name(name,s)?CreateEventExW(sa,name?s:NULL,flags,access):NULL;
}
EXPORT HANDLE WINAPI CreateEventA(LPSECURITY_ATTRIBUTES sa,BOOL manual,BOOL initial,LPCSTR name) {
    return CreateEventExA(sa,name,(manual?1:0)|(initial?2:0),EVENT_ALL_ACCESS);
}
EXPORT HANDLE WINAPI CreateEventW(LPSECURITY_ATTRIBUTES sa,BOOL manual,BOOL initial,LPCWSTR name) {
    return CreateEventExW(sa,name,(manual?1:0)|(initial?2:0),EVENT_ALL_ACCESS);
}
EXPORT BOOL WINAPI SetEvent(HANDLE h) { return success(NtSetEvent(h,NULL)); }
EXPORT BOOL WINAPI ResetEvent(HANDLE h) { return success(NtResetEvent(h,NULL)); }
EXPORT HANDLE WINAPI CreateSemaphoreExW(LPSECURITY_ATTRIBUTES sa,LONG initial,LONG max,LPCWSTR name,DWORD flags,DWORD access) {
    Attributes attr; Name str; HANDLE h=NULL;
    if (flags) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if (!attributes(&attr,&str,sa,name,TRUE)) return NULL;
    LONG rc=NtCreateSemaphore(&h,access,&attr,initial,max);
    return created(rc,h);
}
EXPORT HANDLE WINAPI CreateSemaphoreExA(LPSECURITY_ATTRIBUTES sa,LONG initial,LONG max,LPCSTR name,DWORD flags,DWORD access) {
    WCHAR s[PATH_CAP]; return wide_name(name,s)?CreateSemaphoreExW(sa,initial,max,name?s:NULL,flags,access):NULL;
}
EXPORT HANDLE WINAPI CreateSemaphoreA(LPSECURITY_ATTRIBUTES sa,LONG initial,LONG max,LPCSTR name) {
    return CreateSemaphoreExA(sa,initial,max,name,0,SEMAPHORE_ALL_ACCESS);
}
EXPORT HANDLE WINAPI CreateSemaphoreW(LPSECURITY_ATTRIBUTES sa,LONG initial,LONG max,LPCWSTR name) {
    return CreateSemaphoreExW(sa,initial,max,name,0,SEMAPHORE_ALL_ACCESS);
}
EXPORT BOOL WINAPI ReleaseSemaphore(HANDLE h,LONG count,LPLONG prev) { return success(NtReleaseSemaphore(h,count,prev)); }
EXPORT HANDLE WINAPI CreateMutexExW(LPSECURITY_ATTRIBUTES sa,LPCWSTR name,DWORD flags,DWORD access) {
    Attributes attr; Name str; HANDLE h=NULL;
    if (flags&~CREATE_MUTEX_INITIAL_OWNER) { SetLastError(ERROR_INVALID_PARAMETER); return NULL; }
    if (!attributes(&attr,&str,sa,name,TRUE)) return NULL;
    LONG rc=NtCreateMutant(&h,access,&attr,!!flags);
    return created(rc,h);
}
EXPORT HANDLE WINAPI CreateMutexExA(LPSECURITY_ATTRIBUTES sa,LPCSTR name,DWORD flags,DWORD access) {
    WCHAR s[PATH_CAP]; return wide_name(name,s)?CreateMutexExW(sa,name?s:NULL,flags,access):NULL;
}
EXPORT HANDLE WINAPI CreateMutexA(LPSECURITY_ATTRIBUTES sa,BOOL owner,LPCSTR name) {
    return CreateMutexExA(sa,name,!!owner,MUTEX_ALL_ACCESS);
}
EXPORT HANDLE WINAPI CreateMutexW(LPSECURITY_ATTRIBUTES sa,BOOL owner,LPCWSTR name) {
    return CreateMutexExW(sa,name,!!owner,MUTEX_ALL_ACCESS);
}
EXPORT BOOL WINAPI ReleaseMutex(HANDLE h) {
    LONG rc=NtReleaseMutant(h,NULL);
    if ((DWORD)rc==0xc0000022) { SetLastError(ERROR_NOT_OWNER); return FALSE; }
    return success(rc);
}
static HANDLE open_sync(LONG (*open)(HANDLE *,DWORD,void *),DWORD access,BOOL inherit,LPCWSTR name) {
    SECURITY_ATTRIBUTES sa={sizeof(sa),NULL,inherit};
    Attributes attr; Name str; HANDLE h;
    if (!attributes(&attr,&str,&sa,name,FALSE)) return NULL;
    return success(open(&h,access,&attr))?h:NULL;
}
EXPORT HANDLE WINAPI OpenEventW(DWORD access,BOOL inherit,LPCWSTR name) { return open_sync(NtOpenEvent,access,inherit,name); }
EXPORT HANDLE WINAPI OpenMutexW(DWORD access,BOOL inherit,LPCWSTR name) { return open_sync(NtOpenMutant,access,inherit,name); }
EXPORT HANDLE WINAPI OpenSemaphoreW(DWORD access,BOOL inherit,LPCWSTR name) { return open_sync(NtOpenSemaphore,access,inherit,name); }
EXPORT HANDLE WINAPI OpenEventA(DWORD access,BOOL inherit,LPCSTR name) {
    WCHAR s[PATH_CAP]; return wide_name(name,s)?OpenEventW(access,inherit,name?s:NULL):NULL;
}
EXPORT HANDLE WINAPI OpenMutexA(DWORD access,BOOL inherit,LPCSTR name) {
    WCHAR s[PATH_CAP]; return wide_name(name,s)?OpenMutexW(access,inherit,name?s:NULL):NULL;
}
EXPORT HANDLE WINAPI OpenSemaphoreA(DWORD access,BOOL inherit,LPCSTR name) {
    WCHAR s[PATH_CAP]; return wide_name(name,s)?OpenSemaphoreW(access,inherit,name?s:NULL):NULL;
}
EXPORT DWORD WINAPI WaitForMultipleObjects(DWORD n,const HANDLE *list,BOOL all,DWORD ms) {
    LONGLONG due=-(LONGLONG)ms*10000;
    LONG rc=NtWaitForMultipleObjects(n,list,!all,FALSE,ms==INFINITE?NULL:&due);
    if (rc<0) { success(rc); return WAIT_FAILED; }
    return rc;
}
EXPORT BOOL WINAPI DuplicateHandle(HANDLE src,HANDLE h,HANDLE dst,LPHANDLE out,DWORD access,BOOL inherit,DWORD opts) {
    return success(NtDuplicateObject(src,h,dst,out,access,inherit?2:0,opts));
}
EXPORT HANDLE WINAPI OpenProcess(DWORD access,BOOL inherit,DWORD pid) {
    Attributes attr={.size=sizeof(attr),.flags=inherit?2:0};
    ULONG_PTR client[]={pid,0};
    HANDLE h;
    return success(NtOpenProcess(&h,access,&attr,client))?h:NULL;
}
EXPORT BOOL WINAPI WaitOnAddress(volatile void *ptr,void *expected,SIZE_T size,DWORD ms) {
    ULONG_PTR args[2]={0,size};
    if (!ptr || !expected || !(size==1 || size==2 || size==4 || size==8)) {
        SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
    for (SIZE_T i=0;i<size;i++) ((BYTE *)args)[i]=((BYTE *)expected)[i];
    LONG rc=SfWaitAddress(0,ptr,args,ms);
    if (rc==WAIT_TIMEOUT || rc==-110) { SetLastError(ERROR_TIMEOUT); return FALSE; }
    return success(rc);
}
EXPORT void WINAPI WakeByAddressSingle(void *p) { SfWaitAddress(1,p,NULL,0); }
EXPORT void WINAPI WakeByAddressAll(void *p) { SfWaitAddress(2,p,NULL,0); }
EXPORT void WINAPI InitializeConditionVariable(PCONDITION_VARIABLE cv) { cv->Ptr=NULL; }
EXPORT BOOL WINAPI SleepConditionVariableCS(PCONDITION_VARIABLE cv,PCRITICAL_SECTION cs,DWORD ms) {
    void *value=__atomic_load_n(&cv->Ptr,__ATOMIC_ACQUIRE);
    LeaveCriticalSection(cs);
    BOOL ok=WaitOnAddress(cv,&value,sizeof(value),ms);
    EnterCriticalSection(cs); return ok;
}
EXPORT void WINAPI WakeConditionVariable(PCONDITION_VARIABLE cv) {
    __atomic_add_fetch(&cv->Ptr,1,__ATOMIC_RELEASE); WakeByAddressSingle(cv);
}
EXPORT void WINAPI WakeAllConditionVariable(PCONDITION_VARIABLE cv) {
    __atomic_add_fetch(&cv->Ptr,1,__ATOMIC_RELEASE); WakeByAddressAll(cv);
}
EXPORT BOOL WINAPI InitializeCriticalSectionAndSpinCount(LPCRITICAL_SECTION cs,DWORD spin) {
    InitializeCriticalSection(cs); cs->SpinCount=spin; return TRUE;
}
EXPORT BOOL WINAPI InitializeCriticalSectionEx(LPCRITICAL_SECTION cs,DWORD spin,DWORD flags) {
    (void)flags; return InitializeCriticalSectionAndSpinCount(cs,spin);
}
EXPORT HANDLE WINAPI CreateFileMappingW(HANDLE file,LPSECURITY_ATTRIBUTES sa,DWORD mode,DWORD high,DWORD low,LPCWSTR name) {
    Attributes attr; Name str;
    if (!file) { SetLastError(ERROR_INVALID_HANDLE); return NULL; }
    if (!attributes(&attr,&str,sa,name,TRUE)) return NULL;
    if (mode&~(SEC_COMMIT|0xffu)) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    DWORD protect=mode&0xff,access=SECTION_QUERY|SECTION_MAP_READ;
    if (protect==PAGE_READWRITE) access|=SECTION_MAP_WRITE;
    LARGE_INTEGER size={.QuadPart=((ULONGLONG)high<<32)|low};
    HANDLE h=NULL;
    LONG rc=NtCreateSection(&h,access,&attr,&size,protect,SEC_COMMIT,file==INVALID_HANDLE_VALUE?NULL:file);
    return created(rc,h);
}
EXPORT HANDLE WINAPI CreateFileMappingA(HANDLE file,LPSECURITY_ATTRIBUTES sa,DWORD mode,DWORD high,DWORD low,LPCSTR name) {
    WCHAR wide[PATH_CAP];
    if (!wide_name(name,wide)) return NULL;
    return CreateFileMappingW(file,sa,mode,high,low,name?wide:NULL);
}
EXPORT HANDLE WINAPI OpenFileMappingW(DWORD access,BOOL inherit,LPCWSTR name) {
    if (access==FILE_MAP_COPY) access=SECTION_MAP_READ;
    return open_sync(NtOpenSection,access,inherit,name);
}
EXPORT HANDLE WINAPI OpenFileMappingA(DWORD access,BOOL inherit,LPCSTR name) {
    WCHAR wide[PATH_CAP];
    return wide_name(name,wide)?OpenFileMappingW(access,inherit,name?wide:NULL):NULL;
}
EXPORT LPVOID WINAPI MapViewOfFileEx(HANDLE h,DWORD access,DWORD hi,DWORD lo,SIZE_T bytes,LPVOID base) {
    if (access&~FILE_MAP_ALL_ACCESS) { SetLastError(ERROR_NOT_SUPPORTED); return NULL; }
    LARGE_INTEGER offset={.QuadPart=((ULONGLONG)hi<<32)|lo};
    DWORD protect=access==FILE_MAP_COPY?PAGE_WRITECOPY:access&FILE_MAP_WRITE?PAGE_READWRITE:
                  access&FILE_MAP_READ?PAGE_READONLY:PAGE_NOACCESS;
    LONG rc=NtMapViewOfSection(h,GetCurrentProcess(),&base,0,0,&offset,&bytes,1,0,protect);
    return success(rc)?base:NULL;
}
EXPORT LPVOID WINAPI MapViewOfFile(HANDLE h,DWORD access,DWORD hi,DWORD lo,SIZE_T bytes) {
    return MapViewOfFileEx(h,access,hi,lo,bytes,NULL);
}
EXPORT BOOL WINAPI UnmapViewOfFile(LPCVOID p) {
    return success(NtUnmapViewOfSection(GetCurrentProcess(),(void *)p));
}
EXPORT BOOL WINAPI FlushViewOfFile(LPCVOID p,SIZE_T bytes) {
    void *base=(void *)p; Io io;
    return success(NtFlushVirtualMemory(GetCurrentProcess(),&base,&bytes,&io));
}
typedef struct { ULONG_PTR key; OVERLAPPED *ptr; ULONGLONG bytes; } Packet;
EXPORT HANDLE WINAPI CreateIoCompletionPort(HANDLE file,HANDLE port,ULONG_PTR key,DWORD threads) {
    (void)threads;
    BOOL create=!port;
    if (create && !success(SfPort(NULL,&port,0,0))) return NULL;
    if (file!=INVALID_HANDLE_VALUE && !success(SfPort(port,file,2,key))) {
        if (create) CloseHandle(port);
        return NULL;
    }
    return port;
}
EXPORT BOOL WINAPI PostQueuedCompletionStatus(HANDLE port,DWORD bytes,ULONG_PTR key,LPOVERLAPPED ptr) {
    Packet data={key,ptr,bytes}; return port && success(SfPort(port,&data,1,0));
}
EXPORT BOOL WINAPI GetQueuedCompletionStatus(HANDLE port,LPDWORD bytes,PULONG_PTR key,LPOVERLAPPED *ptr,DWORD ms) {
    if (!port || !ptr || !bytes || !key) return FALSE;
    ULONGLONG start=GetTickCount64();
    Packet data;
    for (;;) {
        LONG rc=SfPort(port,&data,0,0);
        if (!rc) { *bytes=data.bytes; *key=data.key; *ptr=data.ptr; return TRUE; }
        *ptr=NULL;
        if (rc!=WAIT_TIMEOUT) return success(rc);
        if (ms!=INFINITE && GetTickCount64()-start>=ms) { SetLastError(WAIT_TIMEOUT); return FALSE; }
        Sleep(1);
    }
}
EXPORT BOOL WINAPI GetQueuedCompletionStatusEx(HANDLE port,LPOVERLAPPED_ENTRY out,ULONG cap,PULONG n,DWORD ms,BOOL alertable) {
    (void)alertable;
    if (!out || !n || !cap) { SetLastError(ERROR_INVALID_PARAMETER); return FALSE; }
    *n=0;
    do {
        OVERLAPPED_ENTRY *e=&out[*n];
        if (!GetQueuedCompletionStatus(port,&e->dwNumberOfBytesTransferred,&e->lpCompletionKey,&e->lpOverlapped,*n?0:ms))
            return *n!=0;
        e->Internal=0; ++*n;
    } while (*n<cap);
    return TRUE;
}
