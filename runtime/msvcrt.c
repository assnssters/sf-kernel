/* Small C runtime for the MinGW MSVCRT startup ABI. */
#define _CRTBLD
#include <locale.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>
#include "pe_start.h"

#define EXPORT __declspec(dllexport)
#define IMPORT __declspec(dllimport) __stdcall
IMPORT void *VirtualAlloc(void *, size_t, unsigned, unsigned);
IMPORT int VirtualFree(void *, size_t, unsigned);
IMPORT void *GetStdHandle(unsigned);
IMPORT int WriteFile(void *, const void *, unsigned, unsigned *, void *);
IMPORT _Noreturn void ExitProcess(unsigned);
IMPORT char *GetCommandLineA(void);
IMPORT void EnterCriticalSection(void *);
IMPORT void LeaveCriticalSection(void *);

EXPORT char **__initenv;
EXPORT char *_acmdln;
EXPORT int _commode, _fmode;
static int app_type;
static void *math_error;
static void (*callbacks[64])(void);
static unsigned count;
static void (*handlers[32])(int);
static uint64_t locks[64][5];

EXPORT void _lock(unsigned id) { EnterCriticalSection(locks[id % 64]); }
EXPORT void _unlock(unsigned id) { LeaveCriticalSection(locks[id % 64]); }
EXPORT int *_errno(void) {
    char *teb;
#ifdef __i386__
    __asm__("movl %%fs:0x18,%0" : "=r"(teb));
#else
    __asm__("movq %%gs:0x30,%0" : "=r"(teb));
#endif
    return (int *)(teb+0x300);
}
EXPORT char *strerror(int err) {
    switch (err) {
    case 0: return "No error";
    case 2: return "No such file or directory";
    case 9: return "Bad file descriptor";
    case 12: return "Not enough memory";
    case 13: return "Permission denied";
    case 22: return "Invalid argument";
    default: return "Unknown error";
    }
}
EXPORT unsigned ___lc_codepage_func(void) { return 1252; }
EXPORT int ___mb_cur_max_func(void) { return 1; }
EXPORT struct lconv *localeconv(void) {
    static struct lconv c = {
        .decimal_point=".", .thousands_sep="", .grouping="", .int_curr_symbol="", .currency_symbol="",
        .mon_decimal_point="", .mon_thousands_sep="", .mon_grouping="", .positive_sign="", .negative_sign="",
        .int_frac_digits=CHAR_MAX, .frac_digits=CHAR_MAX, .p_cs_precedes=CHAR_MAX, .p_sep_by_space=CHAR_MAX,
        .n_cs_precedes=CHAR_MAX, .n_sep_by_space=CHAR_MAX, .p_sign_posn=CHAR_MAX, .n_sign_posn=CHAR_MAX
    };
    return &c;
}
EXPORT int __lconv_init(void) { return localeconv()->decimal_point?0:-1; }

EXPORT void __set_app_type(int type) { app_type = type; }
EXPORT void __setusermatherr(void *fn) { math_error = fn; }
EXPORT int _ismbblead(unsigned char c) { (void)c; return 0; }
EXPORT int __getmainargs(int *argc, char ***argv, char ***env, int expand, void *startup) {
    (void)expand; (void)startup;
    _acmdln = GetCommandLineA();
    char *peb;
#ifdef __i386__
    __asm__("movl %%fs:0x30,%0" : "=r"(peb));
    char *params=*(char **)(peb+0x10);
#else
    __asm__("movq %%gs:0x60,%0" : "=r"(peb));
    char *params = *(char **)(peb+0x20);
#endif
    *argv = (char **)(params+PE_ARGV);
    *env = (char **)(params+PE_ENVP);
    *argc = 0;
    while ((*argv)[*argc]) ++*argc;
    return 0;
}
EXPORT void _initterm(void (**begin)(void), void (**end)(void)) {
    for (; begin < end; ++begin) if (*begin) (*begin)();
}
EXPORT int atexit(void (*fn)(void)) {
    if (!fn || count == 64) return -1;
    callbacks[count++] = fn;
    return 0;
}
EXPORT void _cexit(void) { while (count) callbacks[--count](); }
EXPORT _Noreturn void exit(int status) { _cexit(); ExitProcess(status); }
EXPORT _Noreturn void abort(void) { ExitProcess(3); }
EXPORT _Noreturn void _amsg_exit(int status) { ExitProcess(status); }
/* Without structured exception dispatch, continue the search. */
EXPORT int __C_specific_handler(void) { return 1; }
typedef void (*SignalHandler)(int);
EXPORT SignalHandler signal(int sig, SignalHandler action) {
    if ((unsigned)sig >= 32) return (SignalHandler)-1;
    SignalHandler old = handlers[sig];
    handlers[sig] = action;
    return old;
}
EXPORT int raise(int sig) {
    if ((unsigned)sig>=32) return -1;
    SignalHandler h=handlers[sig];
    if (!h) ExitProcess(128+sig);
    if (h!=(SignalHandler)1) { handlers[sig]=NULL; h(sig); }
    return 0;
}
/* Reuse small blocks instead of consuming an NT allocation per object. */
typedef struct Block { size_t size; struct Block *next; } Block;
static Block *bins[10];
static unsigned bucket(size_t size) {
    unsigned i=0;
    while (i<10 && size>((size_t)32<<i)-sizeof(Block)) ++i;
    return i;
}
EXPORT void *malloc(size_t size) {
    if (size > SIZE_MAX-sizeof(Block)) return NULL;
    unsigned i=bucket(size);
    Block *b;
    if (i==10) b=VirtualAlloc(NULL,size+sizeof(Block),0x3000,4);
    else {
        _lock(0);
        if (!bins[i]) {
            char *page=VirtualAlloc(NULL,65536,0x3000,4);
            if (page) for (unsigned pos=0;pos<65536;pos+=32u<<i) {
                b=(Block *)(page+pos); b->next=bins[i]; bins[i]=b;
            }
        }
        b=bins[i];
        if (b) bins[i]=b->next;
        _unlock(0);
    }
    if (!b) { *_errno()=12; return NULL; }
    b->size=size;
    return b+1;
}
EXPORT size_t _msize(void *p) {
    if (!p) { *_errno()=22; return SIZE_MAX; }
    return ((Block *)p)[-1].size;
}
EXPORT void free(void *p) {
    if (!p) return;
    Block *b=(Block *)p-1;
    unsigned i=bucket(b->size);
    if (i==10) VirtualFree(b,0,0x8000);
    else { _lock(0); b->next=bins[i]; bins[i]=b; _unlock(0); }
}
void *memset(void *,int,size_t);
EXPORT void *calloc(size_t n, size_t size) {
    if (size && n > SIZE_MAX/size) return NULL;
    void *p=malloc(n*size);
    return p?memset(p,0,n*size):NULL;
}
EXPORT void *memcpy(void *dest, const void *src, size_t n) {
    unsigned char *out = dest;
    const unsigned char *in = src;
    for (size_t i = 0; i < n; ++i) out[i] = in[i];
    return dest;
}
EXPORT void *realloc(void *p, size_t size) {
    if (!p) return malloc(size);
    if (!size) { free(p); return NULL; }
    void *next = malloc(size);
    if (!next) return NULL;
    size_t old = ((Block *)p)[-1].size;
    memcpy(next,p,old < size ? old : size);
    free(p);
    return next;
}
EXPORT void *_recalloc(void *p,size_t count,size_t size) {
    if (size && count>SIZE_MAX/size) { *_errno()=12; return NULL; }
    size_t old=p?((Block *)p)[-1].size:0,bytes=count*size;
    char *next=realloc(p,bytes);
    if (next && bytes>old) memset(next+old,0,bytes-old);
    return next;
}
EXPORT void *memset(void *dest, int byte, size_t n) {
    for (size_t i = 0; i < n; ++i) ((unsigned char *)dest)[i] = byte;
    return dest;
}
EXPORT size_t strlen(const char *s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
EXPORT size_t wcslen(const wchar_t *s) {
    size_t n = 0;
    while (s[n]) ++n;
    return n;
}
EXPORT wchar_t *_ui64tow(unsigned long long value,wchar_t *out,int radix) {
    static const wchar_t digits[]=L"0123456789abcdefghijklmnopqrstuvwxyz";
    if (!out || radix<2 || radix>36) return NULL;
    wchar_t reversed[64];
    unsigned count=0;
    do { reversed[count++]=digits[value%(unsigned)radix]; value/=(unsigned)radix; } while (value);
    for (unsigned i=0;i<count;i++) out[i]=reversed[count-i-1];
    out[count]=0;
    return out;
}
EXPORT char *strcpy(char *dest, const char *src) { return memcpy(dest,src,strlen(src)+1); }
EXPORT int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        int d = (unsigned char)a[i] - (unsigned char)b[i];
        if (d || !a[i]) return d;
    }
    return 0;
}
EXPORT int strcmp(const char *a, const char *b) { return strncmp(a,b,SIZE_MAX); }
EXPORT int wcsncmp(const wchar_t *a,const wchar_t *b,size_t n) {
    while (n && *a && *a==*b) { a++; b++; n--; }
    return n?(int)*a-(int)*b:0;
}
EXPORT int wcscmp(const wchar_t *a,const wchar_t *b) { return wcsncmp(a,b,SIZE_MAX); }
EXPORT wchar_t *wcsstr(const wchar_t *s,const wchar_t *needle) {
    size_t n=wcslen(needle);
    if (!n) return (wchar_t *)s;
    while (*s) { if (!wcsncmp(s,needle,n)) return (wchar_t *)s; s++; }
    return NULL;
}
EXPORT void *memmove(void *dest,const void *src,size_t n) {
    if ((uintptr_t)dest<=(uintptr_t)src) return memcpy(dest,src,n);
    while (n) { --n; ((char *)dest)[n]=((const char *)src)[n]; }
    return dest;
}
EXPORT int memcmp(const void *a,const void *b,size_t n) {
    const unsigned char *x=a,*y=b;
    while (n--) { int d=*x++-*y++; if (d) return d; }
    return 0;
}
EXPORT void *memchr(const void *p,int c,size_t n) {
    const unsigned char *s=p;
    for (size_t i=0;i<n;i++) if (s[i]==(unsigned char)c) return (void *)(s+i);
    return NULL;
}
EXPORT char *strchr(const char *s,int c) { return memchr(s,c,strlen(s)+1); }
EXPORT char *strrchr(const char *s,int c) {
    const char *last=NULL;
    do { if (*s==(char)c) last=s; } while (*s++);
    return (char *)last;
}
EXPORT char *strstr(const char *s,const char *needle) {
    size_t n=strlen(needle);
    if (!n) return (char *)s;
    while (*s) { if (!strncmp(s,needle,n)) return (char *)s; s++; }
    return NULL;
}
EXPORT char *strncpy(char *dst,const char *s,size_t n) {
    size_t i=0;
    while (i<n && s[i]) { dst[i]=s[i]; ++i; }
    return memset(dst+i,0,n-i),dst;
}
EXPORT size_t strnlen(const char *s,size_t n) { size_t i=0; while (i<n && s[i]) i++; return i; }
EXPORT size_t wcsnlen(const wchar_t *s,size_t n) { size_t i=0; while (i<n && s[i]) i++; return i; }
EXPORT size_t strspn(const char *s,const char *set) { size_t i=0; while (s[i] && strchr(set,s[i])) i++; return i; }
EXPORT size_t strcspn(const char *s,const char *set) { size_t i=0; while (s[i] && !strchr(set,s[i])) i++; return i; }
EXPORT char *strpbrk(const char *s,const char *set) { s+=strcspn(s,set); return *s?(char *)s:NULL; }
EXPORT char *strcat(char *dst,const char *s) { strcpy(dst+strlen(dst),s); return dst; }
EXPORT char *_strdup(const char *s) { char *p=malloc(strlen(s)+1); return p?strcpy(p,s):NULL; }
EXPORT int isspace(int c) { return c==' ' || (c>=9 && c<=13); }
EXPORT int isalpha(int c) { return (c|32)>='a' && (c|32)<='z'; }
EXPORT int isdigit(int c) { return c>='0' && c<='9'; }
EXPORT int isalnum(int c) { return isalpha(c) || isdigit(c); }
EXPORT int tolower(int c) { return isalpha(c)?c|32:c; }
EXPORT int toupper(int c) { return isalpha(c)?c&~32:c; }
EXPORT int _strnicmp(const char *s,const char *t,size_t n) {
    while (n--) { int d=tolower((unsigned char)*s)-tolower((unsigned char)*t++); if (d || !*s++) return d; }
    return 0;
}
EXPORT int _stricmp(const char *s,const char *t) { return _strnicmp(s,t,SIZE_MAX); }
EXPORT long strtol(const char *s,char **end,int base) {
    const char *p=s;
    while (isspace(*p)) p++;
    int negative=*p=='-';
    if (*p=='+' || negative) p++;
    if ((!base || base==16) && p[0]=='0' && tolower(p[1])=='x') { p+=2; base=16; }
    if (!base) base=*p=='0'?8:10;
    unsigned limit=LONG_MAX+(unsigned)negative, v=0;
    if (end) *end=(char *)s;
    if (base<2 || base>36) { *_errno()=22; return 0; }
    for (;isalnum(*p);p++) {
        int d=isdigit(*p)?*p-'0':tolower(*p)-'a'+10;
        if (d>=base) break;
        if (v>(limit-d)/base) { v=limit; *_errno()=34; }
        else v=v*base+d;
        if (end) *end=(char *)p+1;
    }
    return negative?0u-v:v;
}
EXPORT int atoi(const char *s) { return strtol(s,NULL,10); }
EXPORT long atol(const char *s) { return strtol(s,NULL,10); }
EXPORT char *setlocale(int category,const char *name) {
    if (category<0 || category>5 || (name && *name && strcmp(name,"C") && strcmp(name,".UTF-8"))) return NULL;
    return "C";
}
/* In-place heapsort keeps stack usage bounded. */
typedef int (*Compare)(const void *,const void *);
static void swap(char *a,char *b,size_t n) { while (n--) { char c=*a; *a++=*b; *b++=c; } }
EXPORT void qsort(void *data,size_t n,size_t size,Compare cmp) {
    if (!size || n<2 || n>SIZE_MAX/size) return;
    char *base=data;
    for (size_t root=n/2;n>1;) {
        if (!root) swap(base,base+(--n)*size,size);
        else --root;
        size_t i=root;
        while (i<n/2) {
            size_t j=2*i+1;
            if (j+1<n && cmp(base+j*size,base+(j+1)*size)<0) ++j;
            if (cmp(base+i*size,base+j*size)>=0) break;
            swap(base+i*size,base+j*size,size); i=j;
        }
    }
}
