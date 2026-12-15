#include "crt.h"
#include <stdarg.h>

/* Adapt Wine's NTDLL integer and string formatters to the SF CRT. */
#define ARRAY_SIZE(a) ((int)(sizeof(a)/sizeof((a)[0])))
#undef iswdigit
#undef iswspace
#undef iswprint
#undef iswxdigit
#define FIXME(...) ((void)0)
#define RtlAllocateHeap HeapAlloc
#define RtlFreeHeap HeapFree
#define RtlUnicodeToMultiByteSize(n,s,b) (*(n)=WideCharToMultiByte(CP_ACP,0,s,(b)/2,NULL,0,NULL,NULL))
#define RtlMultiByteToUnicodeSize(n,s,b) (*(n)=2*MultiByteToWideChar(CP_ACP,0,s,b,NULL,0))
/* CP_ACP on SF is the single-byte Windows-1252. The NT conversion routines
 * emit the fitting prefix even if the destination is too small. */
#define RtlUnicodeToMultiByteN(d,n,r,s,b) WideCharToMultiByte(CP_ACP,0,s,min((b)/2,(n)),d,n,NULL,NULL)
#define RtlMultiByteToUnicodeN(d,n,r,s,b) MultiByteToWideChar(CP_ACP,0,s,min((SIZE_T)(b),(n)/2),d,(n)/2)
#include "../third_party/wine/printf.inc"

EXPORT int __stdio_common_vswprintf(uint64_t opts,WCHAR *out,size_t size,const WCHAR *fmt,void *loc,va_list args) {
    (void)loc;
    pf_output_w dest={.buf=out,.len=size};
    int n=pf_vsnprintf_w(&dest,fmt,args);
    if (!out) return n;
    if (dest.used<size) out[dest.used]=0;
    else if (!(opts&1)) {
        if (size) out[size-1]=0;
        if (!(opts&2)) return -1;
        return pf_vsnprintf_w(&(pf_output_w){.len=SIZE_MAX},fmt,args);
    }
    return n;
}
int crt_format_strings(char *buf,size_t size,const char *fmt,va_list args) {
    pf_output_a dest={.buf=buf,.len=size};
    return pf_vsnprintf_a(&dest,fmt,args);
}
EXPORT int _memicmp(const void *a,const void *b,size_t n) {
    const unsigned char *s=a,*t=b;
    while (n--) {
        int d=tolower(*s++)-tolower(*t++);
        if (d) return d;
    }
    return 0;
}
EXPORT int _wcsnicmp(const WCHAR *a,const WCHAR *b,size_t n) {
    while (n--) {
        int d=towlower(*a)-towlower(*b++);
        if (d || !*a++) return d;
    }
    return 0;
}
EXPORT int _wcsicmp(const WCHAR *a,const WCHAR *b) { return _wcsnicmp(a,b,SIZE_MAX); }
EXPORT WCHAR *_wcsdup(const WCHAR *s) {
    size_t bytes=(wcslen(s)+1)*sizeof(WCHAR);
    WCHAR *p=malloc(bytes);
    return p?memcpy(p,s,bytes):NULL;
}
EXPORT WCHAR *wcscpy(WCHAR *d,const WCHAR *s) { return memcpy(d,s,2*(wcslen(s)+1)); }
EXPORT WCHAR *wcscat(WCHAR *d,const WCHAR *s) { wcscpy(d+wcslen(d),s); return d; }
static int bounded_copy(WCHAR *dst,size_t cap,const WCHAR *src,size_t count,BOOL append) {
    if (!dst && !cap && !count) return 0;
    if (!dst || !cap) return *_errno()=22;
    size_t pos=0;
    if (append) while (pos<cap && dst[pos]) pos++;
    if (pos==cap || (!src && count)) { *dst=0; return *_errno()=22; }
    size_t i=0;
    while (i<count && src[i]) {
        if (pos+1==cap) {
            if (count==SIZE_MAX) { dst[pos]=0; return 80; } /* _TRUNCATE */
            *dst=0; return *_errno()=34;
        }
        dst[pos++]=src[i++];
    }
    dst[pos]=0;
    return 0;
}
EXPORT int wcsncpy_s(WCHAR *dst,size_t cap,const WCHAR *src,size_t count) {
    return bounded_copy(dst,cap,src,count,FALSE);
}
EXPORT int wcsncat_s(WCHAR *dst,size_t cap,const WCHAR *src,size_t count) {
    return bounded_copy(dst,cap,src,count,TRUE);
}
EXPORT WCHAR *wcschr(const WCHAR *s,WCHAR c) {
    do { if (*s==c) return (WCHAR *)s; } while (*s++);
    return NULL;
}
EXPORT WCHAR *wcsrchr(const WCHAR *s,WCHAR c) {
    const WCHAR *last=NULL;
    do { if (*s==c) last=s; } while (*s++);
    return (WCHAR *)last;
}
EXPORT WCHAR *wcspbrk(const WCHAR *s,const WCHAR *set) {
    while (*s && !wcschr(set,*s)) s++;
    return *s?(WCHAR *)s:NULL;
}
EXPORT size_t wcscspn(const WCHAR *s,const WCHAR *set) {
    const WCHAR *end=wcspbrk(s,set);
    return end?(size_t)(end-s):wcslen(s);
}
EXPORT WCHAR *wcstok_s(WCHAR *s,const WCHAR *set,WCHAR **next) {
    if (!set || !next) { *_errno()=22; return NULL; }
    if (!s) s=*next;
    if (!s) return NULL;
    while (*s && wcschr(set,*s)) s++;
    *next=wcspbrk(s,set);
    if (*next) *(*next)++=0;
    return *s?s:NULL;
}
WCHAR *ms_wcstok(WCHAR *s,const WCHAR *set) {
    return wcstok_s(s,set,(WCHAR **)(teb()+0x338));
}
EXPORT WCHAR towlower(WCHAR c) { return (c>='A' && c<='Z')?c+32:c; }
EXPORT WCHAR towupper(WCHAR c) { return (c>='a' && c<='z')?c-32:c; }
EXPORT WCHAR *_wcsupr(WCHAR *s) { for (WCHAR *p=s;*p;p++) *p=towupper(*p); return s; }
EXPORT WCHAR *_wcslwr(WCHAR *s) { for (WCHAR *p=s;*p;p++) *p=towlower(*p); return s; }
EXPORT WCHAR *_wcsrev(WCHAR *s) {
    size_t n=wcslen(s);
    for (size_t i=0;i<n/2;i++) { WCHAR t=s[i]; s[i]=s[n-i-1]; s[n-i-1]=t; }
    return s;
}
EXPORT int iswspace(WCHAR c) { return c==' ' || (c>=9 && c<=13); }
EXPORT int iswprint(WCHAR c) { return c>=32 && (c<127 || c>=160) && (c<0xd800 || c>=0xe000) && c<0xfffe; }
EXPORT int iswdigit(WCHAR c) { return c>='0' && c<='9'; }
EXPORT int iswxdigit(WCHAR c) { return iswdigit(c) || (towlower(c)>='a' && towlower(c)<='f'); }
static uint64_t number(const WCHAR *s,WCHAR **end,int base,uint64_t limit,BOOL sign) {
    if (end) *end=(WCHAR *)s;
    if (base && (base<2 || base>36)) { *_errno()=22; return 0; }
    while (iswspace(*s)) s++;
    BOOL neg=*s=='-';
    if (neg || *s=='+') s++;
    if ((!base || base==16) && s[0]=='0' && towlower(s[1])=='x' && iswxdigit(s[2])) { s+=2; base=16; }
    if (!base) base=*s=='0'?8:10;
    if (sign && neg) limit++;
    uint64_t value=0;
    BOOL overflow=FALSE;
    for (;;s++) {
        WCHAR c=towlower(*s);
        int digit=iswdigit(c)?c-'0':c>='a' && c<='z'?c-'a'+10:36;
        if (digit>=base) break;
        if (value>(limit-digit)/base) overflow=TRUE;
        else value=value*base+digit;
        if (end) *end=(WCHAR *)s+1;
    }
    if (overflow) { *_errno()=34; return sign && neg?-limit:limit; }
    return neg?-value:value;
}
EXPORT long wcstol(const WCHAR *s,WCHAR **end,int base) { return number(s,end,base,LONG_MAX,TRUE); }
EXPORT unsigned long wcstoul(const WCHAR *s,WCHAR **end,int base) { return number(s,end,base,ULONG_MAX,FALSE); }
EXPORT uint64_t _wcstoui64(const WCHAR *s,WCHAR **end,int base) { return number(s,end,base,UINT64_MAX,FALSE); }
EXPORT long _wtol(const WCHAR *s) { return wcstol(s,NULL,10); }
static void path_component(WCHAR *out,const WCHAR *start,const WCHAR *end) {
    if (!out) return;
    while (start<end) *out++=*start++;
    *out=0;
}
EXPORT void _wsplitpath(const WCHAR *path,WCHAR *drive,WCHAR *dir,WCHAR *name,WCHAR *ext) {
    if (!path) { *_errno()=22; return; }
    const WCHAR *start=path+(*path && path[1]==':'?2:0);
    const WCHAR *base=start,*dot=NULL,*end=start;
    for (;*end;end++) {
        if (*end=='/' || *end=='\\') { base=end+1; dot=NULL; }
        if (*end=='.') dot=end;
    }
    if (!dot) dot=end;
    path_component(drive,path,start);
    path_component(dir,start,base);
    path_component(name,base,dot);
    path_component(ext,dot,end);
}

/* Numeric conversions for the UCRT bounded wide scanner. */
EXPORT int __stdio_common_vswscanf(uint64_t opts,const WCHAR *input,size_t len,const WCHAR *fmt,void *loc,va_list ap) {
    (void)opts; (void)loc;
    if (!input || !fmt) { *_errno()=22; return -1; }
    WCHAR *copy=NULL;
    if (len!=SIZE_MAX) {
        size_t n=0;
        while (n<len && input[n]) n++;
        copy=malloc((n+1)*sizeof(WCHAR));
        if (!copy) return -1;
        memcpy(copy,input,n*sizeof(WCHAR)); copy[n]=0; input=copy;
    }
    int count=0;
    while (*fmt) {
        if (iswspace(*fmt)) { fmt++; while (iswspace(*input)) input++; continue; }
        if (!*input) { if (!count) count=-1; break; }
        if (*fmt!='%' || fmt[1]=='%') {
            if (*fmt=='%') fmt++;
            if (*input++!=*fmt++) break;
            continue;
        }
        fmt++;
        BOOL skip=*fmt=='*';
        if (skip) fmt++;
        unsigned width=0;
        while (iswdigit(*fmt)) {
            if (width>UINT_MAX/10-1) { *_errno()=22; goto done; }
            width=width*10+*fmt++-'0';
        }
        BOOL wide=fmt[0]=='l' && fmt[1]=='l';
        if (*fmt=='l') fmt+=1+wide;
        else if (*fmt=='I' && fmt[1]=='6' && fmt[2]=='4') { fmt+=3; wide=TRUE; }
        WCHAR type=*fmt++;
        int base=type=='x'||type=='X'?16:type=='o'?8:type=='i'?0:type=='d'||type=='u'?10:-1;
        if (base<0) { *_errno()=22; break; }
        WCHAR *end;
        BOOL sign=type=='d'||type=='i';
        uint64_t limit=wide?UINT64_MAX:UINT32_MAX;
        while (iswspace(*input)) input++;
        const WCHAR *src=input;
        WCHAR *field=NULL;
        if (width) {
            unsigned n=0;
            while (n<width && input[n]) n++;
            field=malloc(((size_t)n+1)*sizeof(WCHAR));
            if (!field) break;
            memcpy(field,input,n*sizeof(WCHAR)); field[n]=0; src=field;
        }
        uint64_t v=number(src,&end,base,sign?limit/2:limit,sign);
        size_t used=end-src;
        free(field);
        if (!used) break;
        input+=used;
        if (skip) continue;
        if (wide) *va_arg(ap,uint64_t *)=v;
        else *va_arg(ap,DWORD *)=v;
        count++;
    }
done:
    free(copy);
    return count;
}
