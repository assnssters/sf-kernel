#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <limits.h>
#include <sys/types.h>
#include <sys/syscall.h>

#define COUNT(a) (sizeof(a)/sizeof((a)[0]))
#define BIND_MAX 32
#define ARG_MAX_SF 1024
typedef struct { char host[PATH_MAX], guest[PATH_MAX]; } Bind;
typedef struct {
    Bind binds[BIND_MAX];
    int count;
    bool fake,trap;
    char exe[PATH_MAX];
    char *prefix[2*BIND_MAX+5];
    unsigned prefix_len;
} Context;
extern Context config;

/* All code called from SIGSYS uses this entry point and avoids the guest TLS. */
long host_call(long nr,long a,long b,long c,long d,long e,long f);
#define CALL(n,a,b,c,d,e,f) host_call(SYS_##n,(long)(a),(long)(b),(long)(c),(long)(d),(long)(e),(long)(f))
int resolve(pid_t,int,const char *,bool,char *,char *);
int guest_cwd(pid_t,int,char *);
void add_bind(const char *,const char *);
void launch(char **,bool) __attribute__((noreturn));
void start_filter(bool);
int supervise(pid_t);
void die(const char *) __attribute__((noreturn));
int image_unpack(const char *,const char *,bool,const char *);
void image_detach(void);
int image_save(void);
int boot_extract(const void *,size_t,const char *);
int boot_load(const char *,const char *);
typedef struct {
    bool init,plasma;
    char *vnc,*geometry;
    const char *root,*work,*cwd,*wine;
} Session;
int native_session(Session *,char **);
typedef struct {
    long nr,args[6];
    pid_t pid;
    const char *exe;
    uintptr_t sp;
    char next[PATH_MAX];
} Request;
bool translate(Request *,long *);
extern const int intercepted[];
extern const size_t intercepted_count;
void install_trap(void);
