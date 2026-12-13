#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <winperf.h>
#define EXPORT __declspec(dllexport)
/* Queries share one CPU sample across all their counters. Validate opaque
 * handles against the live lists before dereferencing them. */
typedef struct Counter {
    struct Counter *next;
    BOOL inverse;
    unsigned samples;
} Counter;
typedef struct Query {
    struct Query *next;
    Counter *counters;
    ULONGLONG total,idle,elapsed,rest;
} Query;
static Query *queries;
static SRWLOCK guard=SRWLOCK_INIT;
static Query **find_query(PDH_HQUERY handle) {
    Query **p=&queries;
    while (*p && *p!=handle) p=&(*p)->next;
    return p;
}
static Counter **find_counter(PDH_HCOUNTER handle,Query **owner) {
    for (Query *q=queries;q;q=q->next) {
        for (Counter **c=&q->counters;*c;c=&(*c)->next) if (*c==handle) {
            *owner=q; return c;
        }
    }
    return NULL;
}
static PDH_STATUS leave(PDH_STATUS result) {
    ReleaseSRWLockExclusive(&guard);
    return result;
}
static PDH_STATUS open_query(const void *source,DWORD_PTR arg,PDH_HQUERY *out) {
    (void)arg;
    if (source || !out) return PDH_INVALID_ARGUMENT;
    Query *q=LocalAlloc(LPTR,sizeof(*q));
    if (!q) return PDH_MEMORY_ALLOCATION_FAILURE;
    AcquireSRWLockExclusive(&guard);
    q->next=queries; queries=q; *out=q;
    return leave(0);
}
EXPORT PDH_STATUS WINAPI PdhOpenQueryA(LPCSTR source,DWORD_PTR arg,PDH_HQUERY *out) {
    return open_query(source,arg,out);
}
EXPORT PDH_STATUS WINAPI PdhOpenQueryW(LPCWSTR source,DWORD_PTR arg,PDH_HQUERY *out) {
    return open_query(source,arg,out);
}
EXPORT PDH_STATUS WINAPI PdhCloseQuery(PDH_HQUERY h) {
    AcquireSRWLockExclusive(&guard);
    Query **link=find_query(h),*q=*link;
    if (!q) return leave(PDH_INVALID_HANDLE);
    *link=q->next;
    while (q->counters) {
        Counter *c=q->counters;
        q->counters=c->next; LocalFree(c);
    }
    LocalFree(q); return leave(0);
}
static BOOL same(LPCWSTR a,LPCWSTR b) {
    return CompareStringOrdinal(a,-1,b,-1,TRUE)==CSTR_EQUAL;
}
EXPORT PDH_STATUS WINAPI PdhAddEnglishCounterW(PDH_HQUERY h,LPCWSTR path,DWORD_PTR data,PDH_HCOUNTER *out) {
    (void)data;
    if (!path || !out) return PDH_INVALID_ARGUMENT;
    BOOL inverse=same(path,L"\\Processor(_Total)\\% Processor Time") || same(path,L"\\Processor(0)\\% Processor Time");
    if (!inverse && !same(path,L"\\Processor(_Total)\\% Idle Time") && !same(path,L"\\Processor(0)\\% Idle Time"))
        return PDH_CSTATUS_NO_COUNTER;
    AcquireSRWLockExclusive(&guard);
    Query *q=*find_query(h);
    if (!q) return leave(PDH_INVALID_HANDLE);
    Counter *c=LocalAlloc(LPTR,sizeof(*c));
    if (!c) return leave(PDH_MEMORY_ALLOCATION_FAILURE);
    c->inverse=inverse; c->next=q->counters; q->counters=c; *out=c;
    return leave(0);
}
EXPORT PDH_STATUS WINAPI PdhAddCounterW(PDH_HQUERY h,LPCWSTR path,DWORD_PTR data,PDH_HCOUNTER *out) {
    return PdhAddEnglishCounterW(h,path,data,out);
}
static ULONGLONG time_value(FILETIME t) { return ((ULONGLONG)t.dwHighDateTime<<32)|t.dwLowDateTime; }
EXPORT PDH_STATUS WINAPI PdhCollectQueryData(PDH_HQUERY h) {
    AcquireSRWLockExclusive(&guard);
    Query *q=*find_query(h);
    if (!q) return leave(PDH_INVALID_HANDLE);
    FILETIME idle,sys,user;
    if (!q->counters || !GetSystemTimes(&idle,&sys,&user)) return leave(PDH_NO_DATA);
    ULONGLONG total=time_value(sys)+time_value(user),rest=time_value(idle);
    q->elapsed=total-q->total; q->rest=rest-q->idle;
    q->total=total; q->idle=rest;
    for (Counter *c=q->counters;c;c=c->next) if (c->samples<2) c->samples++;
    return leave(0);
}
EXPORT PDH_STATUS WINAPI PdhGetFormattedCounterValue(PDH_HCOUNTER h,DWORD flags,LPDWORD type,PPDH_FMT_COUNTERVALUE val) {
    flags&=~(PDH_FMT_NOCAP100|PDH_FMT_NOSCALE);
    if (!val || (flags!=PDH_FMT_DOUBLE && flags!=PDH_FMT_LONG && flags!=PDH_FMT_LARGE)) return PDH_INVALID_ARGUMENT;
    AcquireSRWLockExclusive(&guard);
    Query *q;
    Counter **link=find_counter(h,&q);
    if (!link) return leave(PDH_INVALID_HANDLE);
    Counter *c=*link;
    if (type) *type=c->inverse?PERF_100NSEC_TIMER_INV:PERF_100NSEC_TIMER;
    if (c->samples<2 || !q->elapsed || q->rest>q->elapsed) {
        val->CStatus=PDH_CSTATUS_INVALID_DATA; return leave(PDH_INVALID_DATA);
    }
    double percent=100.0*(double)(c->inverse?q->elapsed-q->rest:q->rest)/(double)q->elapsed;
    if (flags==PDH_FMT_DOUBLE) val->doubleValue=percent;
    else if (flags==PDH_FMT_LONG) val->longValue=(LONG)(percent+.5);
    else val->largeValue=(LONGLONG)(percent+.5);
    val->CStatus=PDH_CSTATUS_VALID_DATA;
    return leave(0);
}
EXPORT PDH_STATUS WINAPI PdhRemoveCounter(PDH_HCOUNTER h) {
    AcquireSRWLockExclusive(&guard);
    Query *q;
    Counter **link=find_counter(h,&q);
    if (!link) return leave(PDH_INVALID_HANDLE);
    Counter *c=*link; *link=c->next; LocalFree(c);
    return leave(0);
}
EXPORT PDH_STATUS WINAPI PdhEnumObjectsA(LPCSTR src,LPCSTR host,LPSTR names,LPDWORD n,DWORD level,BOOL refresh) {
    (void)level; (void)refresh;
    static const char list[]="Processor\0";
    if (src || host || !n) return PDH_INVALID_ARGUMENT;
    DWORD cap=*n; *n=sizeof(list);
    if (!names || cap<*n) return PDH_MORE_DATA;
    for (unsigned i=0;i<sizeof(list);i++) names[i]=list[i];
    return 0;
}
