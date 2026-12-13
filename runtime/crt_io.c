#include "crt.h"
#include "nt_files.h"
#include <stdarg.h>
#define NANOPRINTF_IMPLEMENTATION
#define NANOPRINTF_USE_FIELD_WIDTH_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_PRECISION_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_FLOAT_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_LARGE_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_SMALL_FORMAT_SPECIFIERS 1
#define NANOPRINTF_USE_BINARY_FORMAT_SPECIFIERS 0
#define NANOPRINTF_USE_WRITEBACK_FORMAT_SPECIFIERS 0
#define NANOPRINTF_USE_ALT_FORM_FLAG 1
#include "../third_party/nanoprintf.h"

/* MSVCRT exposes this layout. UCRT treats each stream as opaque. */
typedef struct {
    char *ptr; int count; char *base; int flags,fd,buf,capacity; char *tmp;
} Stream;
_Static_assert(sizeof(Stream)==48,"AMD64 FILE layout");
static Stream files[32]={{.flags=1},{.flags=2,.fd=1},{.flags=2,.fd=2}};
static int modes[32];
enum { AT_END=16, FAILED=32 };
__declspec(dllimport) LONG SfPath(ULONG_PTR,const char *,ULONG_PTR,ULONG_PTR);
EXPORT unsigned long *__doserrno(void) { return (unsigned long *)(teb()+0x304); }
static int error(void) {
    DWORD e=GetLastError(); *__doserrno()=e;
    *_errno()=e==2 || e==3?2:e==80 || e==183?17:e==6?9:13;
    return -1;
}
EXPORT Stream *__iob_func(void) { return files; }
EXPORT Stream *__acrt_iob_func(unsigned i) { return i<3?files+i:NULL; }
EXPORT int _fileno(Stream *f) { return f?f->fd:-1; }
static HANDLE handle(int fd) { return (unsigned)fd<32?(HANDLE)(intptr_t)((fd+1)*4):INVALID_HANDLE_VALUE; }
EXPORT intptr_t _get_osfhandle(int fd) { return (intptr_t)handle(fd); }
EXPORT int _isatty(int fd) { DWORD mode; return GetConsoleMode(handle(fd),&mode); }
EXPORT int _setmode(int fd,int mode) {
    if ((unsigned)fd>=32) return -1;
    int old=modes[fd]; modes[fd]=mode; return old?old:0x4000;
}
EXPORT int _open(const char *path,int flags,...) {
    DWORD access=(flags&3)==2?GENERIC_READ|GENERIC_WRITE:flags&1?GENERIC_WRITE:GENERIC_READ;
    DWORD disposition=flags&256?(flags&1024?CREATE_NEW:flags&512?CREATE_ALWAYS:OPEN_ALWAYS):
                      flags&512?TRUNCATE_EXISTING:OPEN_EXISTING;
    HANDLE h=CreateFileA(path,access,FILE_SHARE_READ|FILE_SHARE_WRITE,NULL,disposition,0,NULL);
    if (h==INVALID_HANDLE_VALUE) return error();
    int fd=(intptr_t)h/4-1;
    if ((unsigned)fd>=32) { CloseHandle(h); *_errno()=24; return -1; }
    modes[fd]=flags&0xc008;
    if (flags&8) SetFilePointer(h,0,NULL,FILE_END);
    return fd;
}
EXPORT int _close(int fd) {
    if (!CloseHandle(handle(fd))) { *_errno()=9; return -1; }
    files[fd]=(Stream){0}; modes[fd]=0; return 0;
}
EXPORT int _read(int fd,void *p,unsigned len) {
    DWORD n;
    if (!ReadFile(handle(fd),p,len,&n,NULL)) return error();
    return n;
}
EXPORT int _write(int fd,const void *p,unsigned len) {
    DWORD n;
    if ((unsigned)fd<32 && (modes[fd]&8)) SetFilePointer(handle(fd),0,NULL,FILE_END);
    if (!WriteFile(handle(fd),p,len,&n,NULL)) return error();
    return n;
}
EXPORT long long _lseeki64(int fd,long long off,int method) {
    LARGE_INTEGER pos,delta={.QuadPart=off};
    return SetFilePointerEx(handle(fd),delta,&pos,method)?pos.QuadPart:error();
}
EXPORT long long _filelengthi64(int fd) {
    LARGE_INTEGER n; return GetFileSizeEx(handle(fd),&n)?n.QuadPart:error();
}
EXPORT long _lseek(int fd,long off,int method) { return _lseeki64(fd,off,method); }
EXPORT long _tell(int fd) { return _lseek(fd,0,FILE_CURRENT); }
EXPORT Stream *_fdopen(int fd,const char *mode) {
    if ((unsigned)fd>=32 || !mode || !GetFileType(handle(fd))) { *_errno()=9; return NULL; }
    files[fd]=(Stream){.fd=fd,.flags=*mode=='r'?1:2}; return files+fd;
}
EXPORT Stream *fopen(const char *path,const char *mode) {
    if (!mode || (*mode!='r' && *mode!='w' && *mode!='a')) { *_errno()=22; return NULL; }
    int flags=*mode=='r'?0:*mode=='w'?1|256|512:1|256|8;
    for (const char *p=mode+1;*p;p++) {
        if (*p=='+') flags=(flags&~3)|2;
        if (*p=='x') flags|=1024;
        if (*p=='b') flags|=0x8000;
    }
    int fd=_open(path,flags);
    if (fd<0) return NULL;
    return _fdopen(fd,mode);
}
EXPORT Stream *_wfopen(const wchar_t *path,const wchar_t *mode) {
    char name[192],m[32];
    if (!WideCharToMultiByte(CP_UTF8,0,path,-1,name,sizeof(name),NULL,NULL) ||
        !WideCharToMultiByte(CP_UTF8,0,mode,-1,m,sizeof(m),NULL,NULL)) return NULL;
    return fopen(name,m);
}
EXPORT int fclose(Stream *f) { return _close(_fileno(f)); }
EXPORT int fflush(Stream *f) { return !f || (f->flags && !(f->flags&FAILED))?0:-1; }
EXPORT int setvbuf(Stream *f,char *buf,int mode,size_t size) {
    (void)buf; (void)size;
    return f && (mode==0 || mode==64 || mode==4)?0:-1; /* unbuffered I/O */
}
EXPORT void _lock_file(Stream *f) { if (f) _lock(16+f->fd); }
EXPORT void _unlock_file(Stream *f) { if (f) _unlock(16+f->fd); }
EXPORT int feof(Stream *f) { return !!(f->flags&AT_END); }
EXPORT int ferror(Stream *f) { return !!(f->flags&FAILED); }
EXPORT void clearerr(Stream *f) { f->flags&=~(FAILED|AT_END); }
static size_t transfer(void *p,size_t size,size_t count,Stream *f,int write) {
    if (!size || !count || !f || count>SIZE_MAX/size) return 0;
    size_t remaining=count*size,done=0;
    while (remaining) {
        unsigned chunk=remaining>65536?65536:remaining;
        char *buf=(char *)p+done;
        int n=write?_write(f->fd,buf,chunk):_read(f->fd,buf,chunk);
        if (n<=0) { f->flags|=n<0 || write?FAILED:AT_END; break; }
        done+=n; remaining-=n;
    }
    return done/size;
}
EXPORT size_t fread(void *p,size_t size,size_t n,Stream *f) { return transfer(p,size,n,f,0); }
EXPORT size_t fwrite(const void *p,size_t size,size_t n,Stream *f) { return transfer((void *)p,size,n,f,1); }
EXPORT int fgetc(Stream *f) { unsigned char c; return fread(&c,1,1,f)?c:-1; }
EXPORT int getc(Stream *f) { return fgetc(f); }
EXPORT int getchar(void) { return fgetc(files); }
EXPORT int fputc(int c,Stream *f) { unsigned char b=c; return fwrite(&b,1,1,f)?b:-1; }
EXPORT int putc(int c,Stream *f) { return fputc(c,f); }
EXPORT int putchar(int c) { return fputc(c,files+1); }
EXPORT char *fgets(char *s,int len,Stream *f) {
    if (len<=0) return NULL;
    int n=0;
    while (n+1<len) {
        int c=fgetc(f);
        if (c<0) { if (!n || ferror(f)) return NULL; break; }
        s[n++]=c; if (c=='\n') break;
    }
    s[n]=0; return s;
}
EXPORT int fputs(const char *s,Stream *f) { size_t n=strlen(s); return fwrite(s,1,n,f)==n?0:-1; }
EXPORT int puts(const char *s) { return fputs(s,files+1)<0?-1:putchar('\n'); }
EXPORT void perror(const char *s) {
    int err=*_errno();
    if (s && *s) { fputs(s,files+2); fputs(": ",files+2); }
    fputs(strerror(err),files+2); fputc('\n',files+2);
}
EXPORT int _fseeki64(Stream *f,long long off,int method) {
    if (_lseeki64(_fileno(f),off,method)<0) return -1;
    f->flags&=~AT_END; return 0;
}
EXPORT long long _ftelli64(Stream *f) { return _lseeki64(_fileno(f),0,FILE_CURRENT); }
EXPORT int fseek(Stream *f,long off,int method) { return _fseeki64(f,off,method); }
EXPORT long ftell(Stream *f) { return _ftelli64(f); }
EXPORT int fgetpos(Stream *f,long long *pos) { *pos=_ftelli64(f); return *pos<0?-1:0; }
EXPORT int fsetpos(Stream *f,const long long *pos) { return _fseeki64(f,*pos,FILE_BEGIN); }
EXPORT void rewind(Stream *f) { fseek(f,0,FILE_BEGIN); clearerr(f); }
EXPORT int remove(const char *path) { return DeleteFileA(path)?0:error(); }
EXPORT int rename(const char *a,const char *b) { return MoveFileA(a,b)?0:error(); }
EXPORT int _mkdir(const char *path) { return CreateDirectoryA(path,NULL)?0:error(); }
EXPORT int _chmod(const char *path,int mode) { return SetFileAttributesA(path,mode&128?0:1)?0:error(); }
EXPORT int _utime64(const char *path,const long long *times) {
    FILETIME now; GetSystemTimeAsFileTime(&now);
    return SfPath(SF_TIMES,path,times?times[0]:unix_time(now),times?times[1]:unix_time(now))?-1:0;
}
EXPORT char *_fullpath(char *buf,const char *path,size_t n) {
    char *out=buf;
    if (!buf) { n=192; out=malloc(n); }
    DWORD size=GetFullPathNameA(path,n,out,NULL);
    if (out && size && size<n) return out;
    if (!buf) free(out);
    return NULL;
}
typedef struct {
    unsigned dev; unsigned short ino,mode,links,uid,gid; unsigned rdev;
    long long size,access,modified,created;
} Stat64;
_Static_assert(sizeof(Stat64)==56,"_stat64 layout");
static int stat_info(Stat64 *st,SfInfo *info) {
    unsigned kind=info->type==FILE_TYPE_PIPE?0x1000:info->type==FILE_TYPE_CHAR?0x2000:
                  info->attributes&16?0x4000:0x8000;
    *st=(Stat64){.ino=info->inode,.mode=kind|0444|(info->attributes&1?0:0222)|(kind==0x4000?0111:0),
        .links=info->links,.size=info->bytes,.access=info->access,.modified=info->modified,.created=info->modified};
    return 0;
}
EXPORT int _stat64(const char *path,Stat64 *st) {
    SfInfo info;
    if (SfPath(SF_INFO,path,(ULONG_PTR)&info,0)) { *_errno()=2; return -1; }
    return stat_info(st,&info);
}
EXPORT int _fstat64(int fd,Stat64 *st) {
    BY_HANDLE_FILE_INFORMATION f;
    if (!GetFileInformationByHandle(handle(fd),&f)) return error();
    SfInfo info={.type=GetFileType(handle(fd)),.attributes=f.dwFileAttributes,.links=f.nNumberOfLinks,
        .inode=f.nFileIndexLow,.bytes=((uint64_t)f.nFileSizeHigh<<32)|f.nFileSizeLow,
        .access=unix_time(f.ftLastAccessTime),.modified=unix_time(f.ftLastWriteTime)};
    return stat_info(st,&info);
}
typedef struct { Stream *stream; unsigned used; char bytes[512]; } Output;
static void emit(int c,void *ctx) {
    Output *out=ctx;
    out->bytes[out->used++]=c;
    if (out->used==sizeof(out->bytes)) { fwrite(out->bytes,1,out->used,out->stream); out->used=0; }
}
EXPORT int vfprintf(Stream *f,const char *format,va_list ap) {
    Output out={.stream=f};
    int len=npf_vpprintf(emit,&out,format,ap);
    if (out.used) fwrite(out.bytes,1,out.used,f);
    return ferror(f)?-1:len;
}
EXPORT int fprintf(Stream *f,const char *format,...) {
    va_list ap; va_start(ap,format); int n=vfprintf(f,format,ap); va_end(ap); return n;
}
EXPORT int printf(const char *format,...) {
    va_list ap; va_start(ap,format); int n=vfprintf(files+1,format,ap); va_end(ap); return n;
}
EXPORT int _vsnprintf(char *out,size_t size,const char *format,va_list ap) {
    int n=npf_vsnprintf(out,size,format,ap); return out && (size_t)n>=size?-1:n;
}
EXPORT int __stdio_common_vfprintf(uint64_t opts,Stream *f,const char *format,void *loc,va_list ap) {
    (void)opts; (void)loc; return vfprintf(f,format,ap);
}
EXPORT int __stdio_common_vsprintf(uint64_t opts,char *out,size_t size,const char *format,void *loc,va_list ap) {
    (void)loc; int n=npf_vsnprintf(out,size,format,ap);
    return !(opts&2) && out && (size_t)n>=size?-1:n;
}
