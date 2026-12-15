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
enum {
    AT_END=16, FAILED=32,
    MODE_TEXT=0x4000, MODE_BINARY=0x8000, MODE_WTEXT=0x10000,
    MODE_U16TEXT=0x20000, MODE_U8TEXT=0x40000,
    AUTO_WIDE=0x10000000, OEM_INPUT=0x20000000
};
typedef struct {
    unsigned used,position,encoding;
    BOOL eof;
    unsigned char bytes[16];
} TextInput;
static TextInput text_input[32];
EXPORT Stream *_fdopen(int,const char *);
EXPORT int fclose(Stream *);
EXPORT int _read(int,void *,unsigned);
EXPORT long long _ftelli64(Stream *);
EXPORT size_t fread(void *,size_t,size_t,Stream *);
__declspec(dllimport) LONG SfPath(ULONG_PTR,const char *,ULONG_PTR,ULONG_PTR);
__declspec(dllimport) LONG SfConsole(HANDLE,ULONG_PTR,void *);
EXPORT int _kbhit(void) {
    DWORD n;
    return !SfConsole(GetStdHandle(STD_INPUT_HANDLE),SF_CONSOLE_PENDING,&n) && n!=0;
}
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
static WCHAR lower_wide(WCHAR c) { return c>='A' && c<='Z'?c+('a'-'A'):c; }
static BOOL unicode_mode_a(const char *mode) {
    static const char name[]="ccs=unicode";
    for (const char *p=mode;*p;p++) {
        if (*p!=',') continue;
        unsigned i=0;
        while (name[i] && p[i+1] &&
               (p[i+1]==name[i] || ((p[i+1]|32)>='a' && (p[i+1]|32)<='z' && (p[i+1]|32)==name[i]))) i++;
        if (!name[i]) return TRUE;
    }
    return FALSE;
}
static BOOL unicode_mode_w(const WCHAR *mode) {
    static const WCHAR name[]=L"ccs=unicode";
    for (const WCHAR *p=mode;*p;p++) {
        if (*p!=',') continue;
        unsigned i=0;
        while (name[i] && p[i+1] && lower_wide(p[i+1])==name[i]) i++;
        if (!name[i]) return TRUE;
    }
    return FALSE;
}
static int stream_read(Stream *f,void *data,unsigned size) {
    unsigned fd=(unsigned)f->fd,used=0;
    TextInput *input=fd<32?text_input+fd:NULL;
    if (input && input->position<input->used) {
        used=input->used-input->position;
        if (used>size) used=size;
        memcpy(data,input->bytes+input->position,used);
        input->position+=used;
    }
    if (used==size) return (int)used;
    if (input && input->eof) {
        if (!used) f->flags|=AT_END;
        return (int)used;
    }
    int n=_read(f->fd,(char *)data+used,size-used);
    if (n<0) { f->flags|=FAILED; return used?(int)used:n; }
    if (!n) {
        if (input) input->eof=TRUE;
        if (!used) f->flags|=AT_END;
    }
    return (int)used+n;
}
static BOOL prepare_text_input(Stream *f) {
    TextInput *input=text_input+f->fd;
    if (input->encoding) return TRUE;
    while (input->used<sizeof(input->bytes)) {
        int n=_read(f->fd,(char *)input->bytes+input->used,1);
        if (n<0) { f->flags|=FAILED; return FALSE; }
        if (!n) { input->eof=TRUE; break; }
        input->used++;
        if ((input->used>=1 && input->bytes[input->used-1]=='\n') ||
            (input->used>=2 && input->bytes[input->used-2]=='\n' && !input->bytes[input->used-1])) break;
    }
    if (input->used>=2 && input->bytes[0]==0xff && input->bytes[1]==0xfe) {
        input->encoding=2;
        input->position=2;
        return TRUE;
    }
    unsigned even=0,odd=0;
    for (unsigned i=0;i<input->used;i++)
        if (!input->bytes[i]) { if (i&1) odd++; else even++; }
    input->encoding=odd>even?2:1;
    return TRUE;
}
static BOOL stream_wide_raw(Stream *f,WCHAR *value,unsigned width) {
    *value=0;
    size_t n=fread(value,1,width,f);
    if (n==width) return TRUE;
    if (n && !(f->flags&FAILED)) {
        f->flags|=FAILED;
        SetLastError(ERROR_NO_UNICODE_TRANSLATION);
    }
    return FALSE;
}
static BOOL stream_wide_char(Stream *f,WCHAR *value) {
    int mode=modes[f->fd];
    TextInput *input=text_input+f->fd;
    if (mode&MODE_BINARY) return stream_wide_raw(f,value,2);
    if ((mode&AUTO_WIDE) && !prepare_text_input(f)) return FALSE;
    unsigned width=(mode&(MODE_WTEXT|MODE_U16TEXT)) || ((mode&AUTO_WIDE) && input->encoding==2)?2:1;
    if (!stream_wide_raw(f,value,width)) return FALSE;
    if (*value=='\r') {
        WCHAR next;
        if (!stream_wide_raw(f,&next,width)) {
            if (!(f->flags&FAILED)) f->flags&=~AT_END;
        } else if (next=='\n') *value='\n';
        else {
            /* Restore the raw bytes so a second CR can start its own CRLF. */
            unsigned unread=input->used-input->position;
            memmove(input->bytes+width,input->bytes+input->position,unread);
            memcpy(input->bytes,&next,width);
            input->used=unread+width;
            input->position=0;
        }
    } else if (width==1) {
        char byte=(char)*value;
        if (!MultiByteToWideChar(mode&OEM_INPUT?CP_OEMCP:CP_ACP,0,&byte,1,value,1)) {
            f->flags|=FAILED;
            return FALSE;
        }
    }
    return TRUE;
}
EXPORT int _setmode(int fd,int mode) {
    if ((unsigned)fd>=32) { *_errno()=9; return -1; }
    if (mode!=MODE_TEXT && mode!=MODE_BINARY && mode!=MODE_WTEXT &&
        mode!=MODE_U16TEXT && mode!=MODE_U8TEXT) { *_errno()=22; return -1; }
    int old=modes[fd]&(MODE_BINARY|MODE_WTEXT|MODE_U16TEXT|MODE_U8TEXT);
    if (!old) old=MODE_TEXT;
    modes[fd]=(modes[fd]&8)|mode;
    return old;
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
    text_input[fd]=(TextInput){0};
    if (flags&8) SetFilePointer(h,0,NULL,FILE_END);
    return fd;
}
EXPORT int _close(int fd) {
    if (!CloseHandle(handle(fd))) { *_errno()=9; return -1; }
    files[fd]=(Stream){0}; modes[fd]=0; text_input[fd]=(TextInput){0}; return 0;
}
EXPORT Stream *_wpopen(const WCHAR *command,const WCHAR *mode) {
    if (!command || !mode || (*mode!='r' && *mode!='w')) { *_errno()=22; return NULL; }
    BOOL reading=*mode=='r';
    WCHAR shell[192]=L"cmd.exe";
    DWORD size=GetEnvironmentVariableW(L"COMSPEC",shell,sizeof(shell)/sizeof(*shell));
    if (size>=sizeof(shell)/sizeof(*shell)) { *_errno()=22; return NULL; }
    if (!size) lstrcpyW(shell,L"cmd.exe");
    size_t shell_len=lstrlenW(shell),command_len=lstrlenW(command);
    if (shell_len+command_len+7>32767) { *_errno()=22; return NULL; }
    WCHAR *line=malloc((shell_len+command_len+7)*sizeof(*line));
    if (!line) return NULL;
    line[0]='"';
    memcpy(line+1,shell,shell_len*sizeof(*line));
    memcpy(line+shell_len+1,L"\" /c ",5*sizeof(*line));
    memcpy(line+shell_len+6,command,(command_len+1)*sizeof(*line));
    SECURITY_ATTRIBUTES security={sizeof(security),NULL,TRUE};
    HANDLE reader,writer;
    if (!CreatePipe(&reader,&writer,&security,0)) { free(line); return NULL; }
    HANDLE parent=reading?reader:writer;
    if (!SetHandleInformation(parent,HANDLE_FLAG_INHERIT,0)) {
        CloseHandle(reader); CloseHandle(writer); free(line); return NULL;
    }
    STARTUPINFOW startup={.cb=sizeof(startup),.dwFlags=STARTF_USESTDHANDLES,
        .hStdInput=reading?GetStdHandle(STD_INPUT_HANDLE):reader,
        .hStdOutput=reading?writer:GetStdHandle(STD_OUTPUT_HANDLE),.hStdError=GetStdHandle(STD_ERROR_HANDLE)};
    PROCESS_INFORMATION process;
    BOOL started=CreateProcessW(shell,line,NULL,NULL,TRUE,0,NULL,NULL,&startup,&process);
    free(line);
    if (!started) {
        CloseHandle(reader); CloseHandle(writer); return NULL;
    }
    CloseHandle(process.hThread);
    CloseHandle(reading?writer:reader);
    int fd=(intptr_t)parent/4-1;
    if ((unsigned)fd>=32 || !GetFileType(parent)) {
        CloseHandle(parent); TerminateProcess(process.hProcess,1); CloseHandle(process.hProcess);
        *_errno()=24; return NULL;
    }
    Stream *stream=_fdopen(fd,reading?"r":"w");
    if (!stream) {
        CloseHandle(parent); TerminateProcess(process.hProcess,1); CloseHandle(process.hProcess);
        return NULL;
    }
    modes[fd]=0;
    for (const WCHAR *p=mode;*p;p++) {
        if (*p=='b' || *p=='B') modes[fd]=0x8000;
        if (*p=='t' || *p=='T') modes[fd]=0x4000;
    }
    if (unicode_mode_w(mode)) {
        modes[fd]|=AUTO_WIDE|(reading?OEM_INPUT:0);
        text_input[fd]=(TextInput){0};
    }
    stream->tmp=(char *)process.hProcess;
    return stream;
}
EXPORT int _pclose(Stream *stream) {
    if (!stream || !stream->tmp) { *_errno()=22; return -1; }
    HANDLE process=(HANDLE)stream->tmp;
    stream->tmp=NULL;
    if (fclose(stream)) { CloseHandle(process); return -1; }
    DWORD status;
    BOOL ok=WaitForSingleObject(process,INFINITE)==WAIT_OBJECT_0 && GetExitCodeProcess(process,&status);
    CloseHandle(process);
    return ok?(int)status:-1;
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
    Stream *stream=_fdopen(fd,mode);
    if (stream && unicode_mode_a(mode)) { modes[fd]|=AUTO_WIDE; text_input[fd]=(TextInput){0}; }
    return stream;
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
EXPORT void clearerr(Stream *f) {
    f->flags&=~(FAILED|AT_END);
    if ((unsigned)f->fd<32) text_input[f->fd].eof=FALSE;
}
static size_t transfer(void *p,size_t size,size_t count,Stream *f,int write) {
    if (!size || !count || !f || count>SIZE_MAX/size) return 0;
    size_t remaining=count*size,done=0;
    while (remaining) {
        unsigned chunk=remaining>65536?65536:remaining;
        char *buf=(char *)p+done;
        int n=write?_write(f->fd,buf,chunk):stream_read(f,buf,chunk);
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
EXPORT WCHAR *fgetws(WCHAR *s,int len,Stream *f) {
    if (!s || !f || len<1) { *_errno()=22; return NULL; }
    int n=0;
    while (n+1<len) {
        WCHAR c;
        if (!stream_wide_char(f,&c)) break;
        s[n++]=c;
        if (c=='\n') break;
    }
    if (ferror(f) || (!n && len>1)) return NULL;
    s[n]=0; return s;
}
EXPORT int fputs(const char *s,Stream *f) { size_t n=strlen(s); return fwrite(s,1,n,f)==n?0:-1; }
EXPORT int puts(const char *s) { return fputs(s,files+1)<0?-1:putchar('\n'); }
EXPORT void perror(const char *s) {
    int err=*_errno();
    if (s && *s) { fputs(s,files+2); fputs(": ",files+2); }
    fputs(strerror(err),files+2); fputc('\n',files+2);
}
EXPORT void _wperror(const WCHAR *s) {
    int err=*_errno();
    int n=s?WideCharToMultiByte(CP_UTF8,0,s,-1,NULL,0,NULL,NULL):0;
    char *buf=n?malloc(n):NULL;
    if (buf && !WideCharToMultiByte(CP_UTF8,0,s,-1,buf,n,NULL,NULL)) *buf=0;
    *_errno()=err;
    perror(buf);
    free(buf);
}
EXPORT int _fseeki64(Stream *f,long long off,int method) {
    if (!f) { *_errno()=22; return -1; }
    int fd=_fileno(f);
    long long target=off;
    if (method==FILE_CURRENT) {
        long long position=_ftelli64(f);
        if (position<0) return -1;
        if ((off>0 && position>INT64_MAX-off) || (off<0 && position<INT64_MIN-off)) {
            SetLastError(ERROR_ARITHMETIC_OVERFLOW);
            return -1;
        }
        target=position+off;
        method=FILE_BEGIN;
    }
    long long position=_lseeki64(fd,target,method);
    if (position<0) return -1;
    if ((unsigned)fd<32) {
        unsigned encoding=text_input[fd].encoding;
        text_input[fd]=(TextInput){0};
        if (position) text_input[fd].encoding=encoding;
    }
    f->flags&=~AT_END;
    return 0;
}
EXPORT long long _ftelli64(Stream *f) {
    int fd=_fileno(f);
    long long pos=_lseeki64(fd,0,FILE_CURRENT);
    if (pos<0) return pos;
    if ((unsigned)fd<32) {
        TextInput *input=text_input+fd;
        unsigned unread=input->used-input->position;
        if ((uint64_t)pos<unread) { SetLastError(ERROR_INVALID_DATA); return -1; }
        pos-=unread;
    }
    return pos;
}
EXPORT int fseek(Stream *f,long off,int method) { return _fseeki64(f,off,method); }
EXPORT long ftell(Stream *f) {
    long long pos=_ftelli64(f);
    if (pos<0 || pos>LONG_MAX) { if (pos>=0) SetLastError(ERROR_ARITHMETIC_OVERFLOW); return -1; }
    return (long)pos;
}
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
int crt_format_strings(char *,size_t,const char *,va_list);
/* nanoprintf treats the l in %ls as an integer modifier. Use Wine's
 * ANSI formatter for calls that have to convert UTF-16 arguments. */
static BOOL wide_args(const char *fmt) {
    while (*fmt) {
        if (*fmt++!='%') continue;
        if (*fmt=='%') { ++fmt; continue; }
        while (*fmt && strchr(" -+0#*.123456789",*fmt)) ++fmt;
        if (*fmt=='S' || *fmt=='C' || ((*fmt=='l' || *fmt=='w') && (fmt[1]=='s' || fmt[1]=='c'))) return TRUE;
    }
    return FALSE;
}
static int format_buffer(char *out,size_t size,const char *format,va_list ap) {
    if (!wide_args(format)) return npf_vsnprintf(out,size,format,ap);
    int n=crt_format_strings(out,size,format,ap);
    if (out && size) out[(size_t)n<size?(size_t)n:size-1]=0;
    return n<0 && out?crt_format_strings(NULL,SIZE_MAX,format,ap):n;
}
static void emit(int c,void *ctx) {
    Output *out=ctx;
    out->bytes[out->used++]=c;
    if (out->used==sizeof(out->bytes)) { fwrite(out->bytes,1,out->used,out->stream); out->used=0; }
}
EXPORT int vfprintf(Stream *f,const char *format,va_list ap) {
    if (wide_args(format)) {
        int n=crt_format_strings(NULL,SIZE_MAX,format,ap);
        if (n<=0) return n;
        char *buf=malloc(n);
        if (!buf) return -1;
        if (crt_format_strings(buf,n,format,ap)!=n || fwrite(buf,1,n,f)!=(size_t)n) n=-1;
        free(buf); return n;
    }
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
    int n=format_buffer(out,size,format,ap); return out && (size_t)n>=size?-1:n;
}
int __stdio_common_vswprintf(uint64_t,WCHAR *,size_t,const WCHAR *,void *,va_list);
EXPORT int __stdio_common_vfwprintf(uint64_t opts,Stream *f,const WCHAR *fmt,void *loc,va_list ap) {
    int len=__stdio_common_vswprintf(opts,NULL,SIZE_MAX,fmt,loc,ap);
    if (len<=0) return len;
    WCHAR *text=malloc(((size_t)len+1)*2);
    if (!text) return -1;
    if (__stdio_common_vswprintf(opts,text,len+1,fmt,loc,ap)!=len) { free(text); return -1; }
    int n=WideCharToMultiByte(CP_UTF8,0,text,len,NULL,0,NULL,NULL);
    char *buf=n?malloc(n):NULL;
    if (!buf || !WideCharToMultiByte(CP_UTF8,0,text,len,buf,n,NULL,NULL) || fwrite(buf,1,n,f)!=(size_t)n) len=-1;
    free(buf); free(text); return len;
}
EXPORT int __stdio_common_vfprintf(uint64_t opts,Stream *f,const char *format,void *loc,va_list ap) {
    (void)opts; (void)loc;
    return vfprintf(f,format,ap);
}
EXPORT int __stdio_common_vsprintf(uint64_t opts,char *out,size_t size,const char *format,void *loc,va_list ap) {
    (void)loc; int n=format_buffer(out,size,format,ap);
    return !(opts&2) && out && (size_t)n>=size?-1:n;
}
