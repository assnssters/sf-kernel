/* Small C runtime for the 64-bit MinGW MSVCRT startup ABI. */
#define _CRTBLD
#include <locale.h>
#include <limits.h>
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

#define EXPORT __declspec(dllexport)
#define IMPORT __declspec(dllimport)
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
static unsigned char streams[3][48];
static void (*handlers[32])(int);
static uint64_t locks[64][5];

EXPORT void _lock(unsigned id) { EnterCriticalSection(locks[id % 64]); }
EXPORT void _unlock(unsigned id) { LeaveCriticalSection(locks[id % 64]); }
EXPORT int *_errno(void) {
    char *teb;
    __asm__("movq %%gs:0x30,%0" : "=r"(teb));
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

EXPORT void __set_app_type(int type) { app_type = type; }
EXPORT void __setusermatherr(void *fn) { math_error = fn; }
EXPORT void *__iob_func(void) { return streams; }
EXPORT int _ismbblead(unsigned char c) { (void)c; return 0; }
EXPORT int __getmainargs(int *argc, char ***argv, char ***env, int expand, void *startup) {
    (void)expand; (void)startup;
    _acmdln = GetCommandLineA();
    char *peb;
    __asm__("movq %%gs:0x60,%0" : "=r"(peb));
    char *params = *(char **)(peb+0x20);
    *argv = (char **)(params+0x100);
    *env = *argv+17;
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
EXPORT void *malloc(size_t size) {
    if (size > SIZE_MAX-16) return NULL;
    size_t *header = VirtualAlloc(NULL, size+16, 0x3000, 4);
    if (!header) { *_errno() = 12; return NULL; }
    *header = size;
    return header+2;
}
EXPORT void free(void *p) { if (p) VirtualFree((size_t *)p-2,0,0x8000); }
EXPORT void *calloc(size_t n, size_t size) {
    if (size && n > SIZE_MAX/size) return NULL;
    return malloc(n*size); /* VirtualAlloc returns zeroed pages. */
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
    size_t old = ((size_t *)p)[-2];
    memcpy(next,p,old < size ? old : size);
    free(p);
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
EXPORT char *strcpy(char *dest, const char *src) { return memcpy(dest,src,strlen(src)+1); }
EXPORT int strncmp(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; ++i) {
        int d = (unsigned char)a[i] - (unsigned char)b[i];
        if (d || !a[i]) return d;
    }
    return 0;
}
EXPORT int strcmp(const char *a, const char *b) { return strncmp(a,b,SIZE_MAX); }
static int write_text(void *stream, const char *s, unsigned len) {
    unsigned n;
    void *h = GetStdHandle(stream == streams[2] ? -12 : -11);
    if (!WriteFile(h,s,len,&n,NULL) || n != len) return -1;
    return n;
}
EXPORT int fputc(int ch, void *stream) {
    char byte = ch;
    return write_text(stream,&byte,1) == 1 ? (unsigned char)byte : -1;
}
EXPORT int puts(const char *s) {
    if (write_text(streams[1],s,strlen(s)) < 0) return -1;
    return write_text(streams[1],"\n",1);
}
EXPORT int vfprintf(void *stream, const char *format, va_list ap) {
    int written = 0;
    while (*format) {
        const char *s = format;
        char buf[32];
        size_t n;
        if (*format != '%') {
            while (*format && *format != '%') ++format;
            n = format-s;
        } else {
            ++format;
            char spec = *format++;
            if (spec == 's') {
                s = va_arg(ap,const char *);
                n = strlen(s);
            } else if (spec == '%' || spec == 'c') {
                buf[0] = spec == '%' ? '%' : va_arg(ap,int);
                s = buf; n = 1;
            } else if (spec == 'd' || spec == 'x' || spec == 'u' || spec == 'p') {
                unsigned base = spec == 'd' || spec == 'u' ? 10 : 16;
                uintptr_t val = spec == 'p' ? (uintptr_t)va_arg(ap,void *) : va_arg(ap,unsigned);
                int negative = spec == 'd' && (int)val < 0;
                if (negative) val = 0u-(unsigned)val;
                char *end = buf+sizeof(buf), *p = end;
                do { *--p = "0123456789abcdef"[val%base]; val /= base; } while (val);
                if (negative) *--p = '-';
                s = p; n = end-p;
            } else return -1;
        }
        if (write_text(stream,s,n) < 0) return -1;
        written += n;
    }
    return written;
}
EXPORT int fprintf(void *stream, const char *format, ...) {
    va_list ap;
    va_start(ap,format);
    int written = vfprintf(stream,format,ap);
    va_end(ap);
    return written;
}
