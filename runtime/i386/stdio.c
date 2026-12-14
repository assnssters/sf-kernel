#include <stdarg.h>
#include <stdint.h>
#define NANOPRINTF_IMPLEMENTATION
#include "../../third_party/nanoprintf.h"
#define EXPORT __declspec(dllexport)
__declspec(dllimport) unsigned __stdcall GetStdHandle(unsigned);
__declspec(dllimport) int __stdcall WriteFile(unsigned,const void *,unsigned,unsigned *,void *);
extern int _commode,_fmode;
extern char **__initenv;
EXPORT char ***__p___initenv(void) { return &__initenv; }
EXPORT int *__p__commode(void) { return &_commode; }
EXPORT int *__p__fmode(void) { return &_fmode; }
EXPORT int *__p___mb_cur_max(void) { static int n=1; return &n; }
typedef struct { unsigned ptr,count,base,flags,fd,buf,capacity,tmp; } Stream;
EXPORT Stream _iob[3]={{.flags=1},{.flags=2,.fd=1},{.flags=2,.fd=2}};
EXPORT Stream *__p__iob(void) { return _iob; }
EXPORT Stream *__iob_func(void) { return _iob; }
EXPORT unsigned fwrite(const void *data,unsigned size,unsigned n,Stream *s) {
    unsigned written;
    if (!size || n>UINT32_MAX/size || !WriteFile(GetStdHandle(-10u-s->fd),data,size*n,&written,0)) return 0;
    return written/size;
}
EXPORT int fputs(const char *s,Stream *f) {
    unsigned len=0; while (s[len]) len++;
    return fwrite(s,1,len,f)==len?0:-1;
}
EXPORT int putchar(int c) { return fwrite(&c,1,1,_iob+1)?(unsigned char)c:-1; }
EXPORT int fputc(int c,Stream *s) { return fwrite(&c,1,1,s)?(unsigned char)c:-1; }
EXPORT int puts(const char *s) { return fputs(s,_iob+1)<0?-1:putchar('\n'); }
static void emit(int c,void *ctx) { fwrite(&c,1,1,ctx); }
EXPORT int vfprintf(Stream *f,const char *fmt,va_list args) { return npf_vpprintf(emit,f,fmt,args); }
EXPORT int fprintf(Stream *f,const char *fmt,...) {
    va_list args; va_start(args,fmt); int n=vfprintf(f,fmt,args); va_end(args); return n;
}
EXPORT int printf(const char *fmt,...) {
    va_list args; va_start(args,fmt); int n=vfprintf(_iob+1,fmt,args); va_end(args); return n;
}
