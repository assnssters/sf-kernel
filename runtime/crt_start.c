#include "crt.h"
#include "../third_party/musl-math/time_impl.h"

/* MinGW's consumer header expands _fmode to (*__p__fmode()). */
#undef _fmode
extern int _fmode,_commode;
int __getmainargs(int *,char ***,char ***,int,void *);
void __set_app_type(int);
int atexit(void (*)(void));
int fputs(const char *,void *);
void *__acrt_iob_func(unsigned);
static int argc,new_mode,locale_mode=2;
static char **argv,**env;
static wchar_t **wargv,**wenv;
static _invalid_parameter_handler invalid_handler;

static void args(void) {
    if (!argv) __getmainargs(&argc,&argv,&env,0,NULL);
}
static wchar_t **wide(char **v) {
    int n=0,units=0;
    while (v[n]) { units+=strlen(v[n])+1; n++; }
    wchar_t **out=malloc(sizeof(*out)*(n+1)+2*units);
    if (!out) return NULL;
    wchar_t *p=(wchar_t *)(out+n+1);
    for (int i=0;i<n;i++) {
        out[i]=p;
        int len=MultiByteToWideChar(CP_UTF8,0,v[i],-1,p,units);
        if (!len) { free(out); return NULL; }
        p+=len; units-=len;
    }
    out[n]=NULL; return out;
}
EXPORT int *__p___argc(void) { args(); return &argc; }
EXPORT char ***__p___argv(void) { args(); return &argv; }
EXPORT char ***__p__environ(void) { args(); return &env; }
EXPORT wchar_t ***__p___wargv(void) { args(); if (!wargv) wargv=wide(argv); return &wargv; }
EXPORT wchar_t ***__p__wenviron(void) { args(); if (!wenv) wenv=wide(env); return &wenv; }
EXPORT int __wgetmainargs(int *n,wchar_t ***av,wchar_t ***ev,int expand,void *startup) {
    (void)expand; (void)startup;
    *av=*__p___wargv(); *ev=*__p__wenviron(); *n=argc;
    return *av && *ev?0:-1;
}
EXPORT int *__p__fmode(void) { return &_fmode; }
EXPORT int *__p__commode(void) { return &_commode; }
EXPORT int _configure_narrow_argv(int mode) { args(); return mode<0 || mode>2?22:0; }
EXPORT int _configure_wide_argv(int mode) { return _configure_narrow_argv(mode)?22:*__p___wargv()?0:12; }
EXPORT int _initialize_narrow_environment(void) { args(); return 0; }
EXPORT int _initialize_wide_environment(void) { return *__p__wenviron()?0:12; }
EXPORT char **_get_initial_narrow_environment(void) { return *__p__environ(); }
EXPORT wchar_t **_get_initial_wide_environment(void) { return *__p__wenviron(); }
EXPORT char *getenv(const char *key) {
    size_t len=strlen(key);
    for (char **p=*__p__environ();*p;p++) if (!_strnicmp(key,*p,len) && (*p)[len]=='=') return *p+len+1;
    char *buf=teb()+0x340;
    DWORD n=GetEnvironmentVariableA(key,buf,192);
    return n && n<192?buf:NULL;
}
EXPORT WCHAR *_wgetenv(const WCHAR *key) {
    if (!key || !*key) return NULL;
    size_t len=wcslen(key);
    for (WCHAR **p=*__p__wenviron();p && *p;p++)
        if (!_wcsnicmp(key,*p,len) && (*p)[len]=='=') return *p+len+1;
    WCHAR *buf=(WCHAR *)(teb()+0x340);
    DWORD n=GetEnvironmentVariableW(key,buf,96);
    return n && n<96?buf:NULL;
}
EXPORT int _getpid(void) { return GetCurrentProcessId(); }
/* The CRT starts each thread with seed 1. Store seed xor 1 in the zeroed
 * TEB immediately after the 9-int tm and before the wcstok context. */
_Static_assert(sizeof(struct tm)==36,"CRT TEB time slot");
EXPORT void srand(unsigned seed) { *(unsigned *)(teb()+0x334)=seed^1; }
EXPORT int rand(void) {
    unsigned seed=(*(unsigned *)(teb()+0x334)^1)*214013u+2531011u;
    srand(seed);
    return (seed>>16)&0x7fff;
}
EXPORT void _set_app_type(int type) { __set_app_type(type); }
EXPORT int _set_new_mode(int mode) { int old=new_mode; new_mode=mode; return old; }
EXPORT int _configthreadlocale(int mode) { int old=locale_mode; if (mode) locale_mode=mode; return old; }
EXPORT _invalid_parameter_handler _set_invalid_parameter_handler(_invalid_parameter_handler fn) {
    _invalid_parameter_handler old=invalid_handler; invalid_handler=fn; return old;
}
EXPORT int _initterm_e(int (**first)(void),int (**last)(void)) {
    while (first<last) {
        int (*fn)(void)=*first++;
        if (fn) { int rc=fn(); if (rc) return rc; }
    }
    return 0;
}
EXPORT int _crt_atexit(void (*fn)(void)) { return atexit(fn); }
EXPORT _onexit_t _onexit(_onexit_t fn) { return atexit((void (*)(void))fn)?NULL:fn; }
EXPORT _Noreturn void _exit(int code) { ExitProcess(code); }
EXPORT void _fpreset(void) { unsigned mxcsr=0x1f80; __asm__ volatile("fninit; ldmxcsr %0"::"m"(mxcsr)); }
EXPORT int _XcptFilter(unsigned long code,EXCEPTION_POINTERS *ptr) { (void)code; (void)ptr; return EXCEPTION_CONTINUE_SEARCH; }
EXPORT int _seh_filter_exe(unsigned code,void *ptr) { return _XcptFilter(code,ptr); }
EXPORT _Noreturn void _assert(const char *expr,const char *file,unsigned line) {
    (void)line; void *err=__acrt_iob_func(2);
    fputs("Assertion failed in ",err); fputs(file,err); fputs(": ",err); fputs(expr,err); fputs("\n",err); _exit(3);
}
EXPORT _Noreturn void _wassert(const wchar_t *expr,const wchar_t *file,unsigned line) {
    char e[512]={0},f[256]={0};
    WideCharToMultiByte(CP_UTF8,0,expr,-1,e,sizeof(e),NULL,NULL);
    WideCharToMultiByte(CP_UTF8,0,file,-1,f,sizeof(f),NULL,NULL);
    _assert(e,f,line);
}
EXPORT uintptr_t _beginthreadex(void *sa,unsigned stack,unsigned (*start)(void *),void *arg,unsigned flags,unsigned *tid) {
    DWORD id;
    HANDLE h=CreateThread(sa,stack,(LPTHREAD_START_ROUTINE)start,arg,flags,&id);
    if (tid && h) *tid=id;
    return (uintptr_t)h;
}
EXPORT _Noreturn void _endthreadex(unsigned code) { ExitThread(code); }
EXPORT int rand_s(unsigned *number) {
    if (!number) return 22;
    HANDLE h=CreateFileA("Z:/dev/urandom",GENERIC_READ,0,NULL,OPEN_EXISTING,0,NULL);
    if (h==INVALID_HANDLE_VALUE) return 5;
    DWORD n; int rc=ReadFile(h,number,4,&n,NULL) && n==4?0:5; CloseHandle(h); return rc;
}
EXPORT size_t mbrtowc(wchar_t *wc,const char *s,size_t n,void *state) {
    (void)state;
    if (!s) return 0;
    if (!n) return (size_t)-2;
    unsigned char first=*s;
    unsigned len=first<128?1:first<224?2:first<240?3:4;
    if (len>n) return (size_t)-2;
    wchar_t out;
    if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,len,&out,1)) { *_errno()=42; return (size_t)-1; }
    if (wc) *wc=out;
    return first?len:0;
}
EXPORT size_t mbsrtowcs(wchar_t *out,const char **src,size_t n,void *state) {
    (void)state; const char *s=*src;
    int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s,-1,NULL,0);
    if (!count) return (size_t)-1;
    if (!out) return count-1;
    if ((size_t)count<=n) { MultiByteToWideChar(CP_UTF8,0,s,-1,out,count); *src=NULL; return count-1; }
    for (size_t i=0;i<n;i++) {
        size_t len=mbrtowc(out+i,s,4,NULL);
        if (len>4) return (size_t)-1;
        s+=len;
    }
    *src=s; return n;
}
EXPORT size_t wcrtomb(char *s,wchar_t c,void *state) {
    (void)state;
    if (!s) return 1;
    int len=WideCharToMultiByte(CP_UTF8,WC_ERR_INVALID_CHARS,&c,1,s,4,NULL,NULL);
    return len?(size_t)len:(size_t)-1;
}
EXPORT double nearbyint(double x) {
    unsigned old; __asm__ volatile("stmxcsr %0":"=m"(old));
    double r; __asm__ volatile("fldl %1; frndint; fstpl %0":"=m"(r):"m"(x));
    __asm__ volatile("ldmxcsr %0"::"m"(old)); return r;
}
EXPORT long clock(void) { return GetTickCount(); }
EXPORT long long _time64(long long *out) {
    FILETIME ft; GetSystemTimeAsFileTime(&ft);
    long long time=unix_time(ft); if (out) *out=time; return time;
}
EXPORT int *__daylight(void) { static int daylight; return &daylight; }
EXPORT long *__timezone(void) { static long zone; return &zone; }
EXPORT char **__tzname(void) { static char *names[]={"UTC","UTC"}; return names; }
EXPORT void _tzset(void) { *__daylight()=0; *__timezone()=0; }
EXPORT int _gmtime64_s(struct tm *tm,const long long *time) {
    if (!tm || !time || __secs_to_tm(*time,tm)) return 22;
    tm->tm_isdst=0; return 0;
}
EXPORT int _localtime64_s(struct tm *tm,const long long *time) { return _gmtime64_s(tm,time); }
EXPORT struct tm *_gmtime64(const long long *time) {
    struct tm *tm=(struct tm *)(teb()+0x310); return _gmtime64_s(tm,time)?NULL:tm;
}
EXPORT struct tm *_localtime64(const long long *time) { return _gmtime64(time); }
EXPORT long long _mkgmtime64(struct tm *tm) {
    long long t=__tm_to_secs(tm); return _gmtime64_s(tm,&t)?-1:t;
}
EXPORT long long _mktime64(struct tm *tm) { return _mkgmtime64(tm); }
EXPORT size_t strftime(char *out,size_t size,const char *format,const struct tm *tm) {
    static const char *days[]={"Sun","Mon","Tue","Wed","Thu","Fri","Sat"};
    static const char *months[]={"Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec"};
    size_t n=0;
    while (*format && n<size) {
        char c=*format++;
        if (c!='%') { out[n++]=c; continue; }
        int v=0,digits=2; const char *s=NULL;
        switch (*format++) {
        case '%': s="%"; break;
        case 'a': s=days[tm->tm_wday]; break;
        case 'b': s=months[tm->tm_mon]; break;
        case 'Y': v=tm->tm_year+1900; digits=4; break;
        case 'y': v=tm->tm_year%100; break;
        case 'm': v=tm->tm_mon+1; break;
        case 'd': v=tm->tm_mday; break;
        case 'j': v=tm->tm_yday+1; digits=3; break;
        case 'H': v=tm->tm_hour; break;
        case 'M': v=tm->tm_min; break;
        case 'S': v=tm->tm_sec; break;
        case 'Z': s="UTC"; break;
        case 'z': s="+0000"; break;
        default: return 0;
        }
        if (s) { while (*s && n<size) out[n++]=*s++; }
        else {
            if (size-n<=(size_t)digits) return 0;
            n+=digits;
            for (int i=1;i<=digits;i++,v/=10) out[n-i]='0'+v%10;
        }
    }
    if (n>=size) return 0;
    out[n]=0; return n;
}
