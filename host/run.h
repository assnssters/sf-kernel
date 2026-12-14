#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <sys/types.h>
#include <sys/syscall.h>
#include <linux/limits.h>

#define CONFIG_FD 197
#define MAX_BINDINGS 24
struct Binding { char host[PATH_MAX],guest[PATH_MAX]; };
struct Config {
    struct Binding mounts[MAX_BINDINGS];
    unsigned count;
    bool fake_root,trap;
};
extern struct Config config;
extern char guest_exe[PATH_MAX];
struct Request {
    long nr,a[6];
    pid_t pid;
    uintptr_t scratch;
};
long host_call(long,long,long,long,long,long,long);
int convert_path(pid_t pid,int dir,const char *name,char *out,bool follow);
int guest_path(const char *host,char *out);
bool translate(struct Request *req,long *result);
void install_filter(void);
int supervise(pid_t pid);
void trap_start(void);
int load_guest(const char *name,char **argv,char **env,int depth);
int image_open(const char *path,const char *root);
int image_close(const char *root);
