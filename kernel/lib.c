#include "kernel.h"
#include "io.h"

void *malloc(size_t n) { return kmalloc(n); }
void free(void *p) { kfree(p); }
void *calloc(size_t n,size_t len) { return n && len<=SIZE_MAX/n?kmalloc(n*len):NULL; }
void *memmove(void *dst,const void *src,size_t len) {
    if ((u64)dst<(u64)src) return memcpy(dst,src,len);
    while (len) { len--; ((u8 *)dst)[len]=((const u8 *)src)[len]; }
    return dst;
}
char *strcpy(char *dst,const char *src) { return memcpy(dst,src,strlen(src)+1); }
int strncmp(const char *a,const char *b,size_t n) {
    for (size_t i=0;i<n;i++) if (!a[i] || a[i]!=b[i]) return (u8)a[i]-(u8)b[i];
    return 0;
}
int strcmp(const char *a,const char *b) { return strncmp(a,b,SIZE_MAX); }
void qsort(void *ptr,size_t n,size_t sz,int (*cmp)(const void *,const void *)) {
    u8 *arr=ptr;
    for (size_t i=1;i<n;i++) {
        for (size_t j=i;j && cmp(arr+(j-1)*sz,arr+j*sz)>0;j--) {
            u8 *p=arr+(j-1)*sz;
            for (size_t k=0;k<sz;k++) { u8 t=p[k]; p[k]=p[k+sz]; p[k+sz]=t; }
        }
    }
}

void *memset(void *buf, int c, size_t n) {
    u8 *p = buf;
#ifdef __x86_64__
    size_t words=n/8;
    __asm__ volatile("rep stosq" : "+D"(p), "+c"(words) : "a"((u8)c * 0x0101010101010101ull) : "memory");
    n%=8;
#endif
    while (n--) *p++ = c;
    return buf;
}
void *memcpy(void *dest, const void *src, size_t n) {
    u8 *p = dest;
    const u8 *q = src;
#ifdef __x86_64__
    size_t words=n/8;
    __asm__ volatile("rep movsq" : "+D"(p), "+S"(q), "+c"(words) : : "memory");
    n%=8;
#endif
    while (n--) *p++ = *q++;
    return dest;
}
int memcmp(const void *a, const void *b, size_t n) {
    const u8 *p = a, *q = b;
    for (size_t i = 0; i < n; ++i) if (p[i] != q[i]) return p[i] - q[i];
    return 0;
}
size_t strlen(const char *s) {
    size_t i = 0;
    while (s[i]) ++i;
    return i;
}
static char lower(char c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
bool starts(const char *s, const char *prefix) {
    while (*prefix) if (*s++ != *prefix++) return false;
    return true;
}
bool equal(const char *a, const char *b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
bool iequal(const char *a, const char *b) {
    while (*a && lower(*a) == lower(*b)) { ++a; ++b; }
    return lower(*a) == lower(*b);
}
bool strcopy(char *to, size_t size, const char *from) {
    size_t n = strlen(from);
    if (n >= size) return false;
    memcpy(to, from, n + 1);
    return true;
}

#ifndef __aarch64__
#define COM 0x3f8
void serial_init(void) {
    outb(COM+1, 0); outb(COM+3, 0x80);
    outb(COM, 1); outb(COM+1, 0);
    outb(COM+3, 3); outb(COM+2, 0xc7); outb(COM+4, 11);
}
static void serial_byte(u8 c) {
    while (!(inb(COM+5) & 32)) __asm__ volatile("pause");
    outb(COM, c);
}
#endif
void putc(char c) {
    if (c == '\n') serial_byte('\r');
    serial_byte(c);
}
/* In run.sh exe mode a NUL, stream number and little-endian byte count
 * separate binary stdio from the text-only boot and exit diagnostics. */
void serial_output(unsigned stream,const char *data,size_t len) {
    while (len) {
        unsigned n=MIN(len,65535);
        serial_byte(0); serial_byte(stream); serial_byte(n); serial_byte(n>>8);
        for (unsigned i=0;i<n;i++) serial_byte(data[i]);
        data+=n; len-=n;
    }
}
void logstr(const char *s) { while (*s) putc(*s++); }
char *digits(char *p,u64 value,unsigned base,unsigned min) {
    if (value>=base || min>1) p=digits(p,value/base,base,min?min-1:0);
    *p++="0123456789abcdef"[value%base]; return p;
}
void number(u64 n) {
    if (n >= 10) number(n / 10);
    putc('0' + n % 10);
}
void hex(u64 n) {
    if (n >= 16) hex(n >> 4);
    else logstr("0x");
    putc("0123456789abcdef"[n & 15]);
}
#ifndef __aarch64__
_Noreturn void halt(int status) {
    outb(0xf4, status ? 1 : 0);
    for (;;) __asm__ volatile("cli; hlt");
}
#endif
_Noreturn void panic(const char *why) {
    logstr("PANIC "); logstr(why); putc('\n'); halt(1);
}
void lock(Spinlock *l) {
    while (__atomic_exchange_n(&l->held, 1, __ATOMIC_ACQUIRE)) arch_pause();
}
void unlock(Spinlock *l) { __atomic_store_n(&l->held, 0, __ATOMIC_RELEASE); }
