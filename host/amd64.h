#pragma once
#if !defined(__x86_64__)
#error sfrun currently supports Linux x86-64 hosts only
#endif
/* nr, first pathname argument, first dirfd (-1 = cwd), second pathname/dirfd,
   follow final symlink (2 = use syscall-specific flags). */
static const struct PathOp {
    int nr,first,dir,second,dir2,follow;
} paths[]={
    {SYS_open,0,-1,-1,-1,2},{SYS_openat,1,0,-1,-1,2},{SYS_openat2,1,0,-1,-1,2},
    {SYS_creat,0,-1,-1,-1,1},{SYS_access,0,-1,-1,-1,1},{SYS_faccessat,1,0,-1,-1,1},
    {SYS_faccessat2,1,0,-1,-1,2},{SYS_stat,0,-1,-1,-1,1},{SYS_lstat,0,-1,-1,-1,0},
    {SYS_newfstatat,1,0,-1,-1,2},{SYS_statx,1,0,-1,-1,2},{SYS_statfs,0,-1,-1,-1,1},
    {SYS_chdir,0,-1,-1,-1,1},{SYS_readlink,0,-1,-1,-1,0},{SYS_readlinkat,1,0,-1,-1,0},
    {SYS_rename,0,-1,1,-1,0},{SYS_renameat,1,0,3,2,0},{SYS_renameat2,1,0,3,2,0},
    {SYS_link,0,-1,1,-1,0},{SYS_linkat,1,0,3,2,2},{SYS_symlink,1,-1,-1,-1,0},
    {SYS_symlinkat,2,1,-1,-1,0},{SYS_unlink,0,-1,-1,-1,0},{SYS_unlinkat,1,0,-1,-1,0},
    {SYS_mkdir,0,-1,-1,-1,0},{SYS_mkdirat,1,0,-1,-1,0},{SYS_rmdir,0,-1,-1,-1,0},
    {SYS_chmod,0,-1,-1,-1,1},{SYS_fchmodat,1,0,-1,-1,1},{SYS_chown,0,-1,-1,-1,1},
    {SYS_lchown,0,-1,-1,-1,0},{SYS_fchownat,1,0,-1,-1,2},{SYS_truncate,0,-1,-1,-1,1},
    {SYS_utime,0,-1,-1,-1,1},{SYS_utimes,0,-1,-1,-1,1},{SYS_utimensat,1,0,-1,-1,2},
    {SYS_getxattr,0,-1,-1,-1,1},{SYS_lgetxattr,0,-1,-1,-1,0},
    {SYS_listxattr,0,-1,-1,-1,1},{SYS_llistxattr,0,-1,-1,-1,0},
    {SYS_execve,0,-1,-1,-1,1},{SYS_execveat,1,0,-1,-1,2}
};
static const int extra[]={SYS_getcwd,SYS_rt_sigaction,SYS_rt_sigprocmask};
static const int fake_ids[]={SYS_getuid,SYS_geteuid,SYS_getgid,SYS_getegid,SYS_getresuid,SYS_getresgid,
    SYS_setuid,SYS_setgid,SYS_setreuid,SYS_setregid,SYS_setresuid,SYS_setresgid,SYS_setgroups,SYS_fchown};
