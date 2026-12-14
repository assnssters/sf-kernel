#define _GNU_SOURCE
#include "run.h"
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

struct Image { uintptr_t base,entry,phdr; unsigned count; char interp[PATH_MAX]; };
#define ALIGN(x) (((x)+4095ul)&~4095ul)
static int map_elf(int fd,struct Image *image) {
    Elf64_Ehdr e; Elf64_Phdr p[256]; struct stat st;
    if (fstat(fd,&st) || pread(fd,&e,sizeof(e),0)!=sizeof(e) || memcmp(e.e_ident,ELFMAG,4)) return ENOEXEC;
    if (e.e_machine!=EM_X86_64 || e.e_ident[EI_CLASS]!=ELFCLASS64) {
        fprintf(stderr,"sfrun: incompatible ELF machine %u. Use an x86-64 rootfs or a matching host.\n",e.e_machine);
        return ENOEXEC;
    }
    if ((e.e_type!=ET_DYN && e.e_type!=ET_EXEC) || e.e_phentsize!=sizeof(*p) || !e.e_phnum || e.e_phnum>256) return ENOEXEC;
    long size=e.e_phnum*sizeof(*p);
    if (pread(fd,p,size,e.e_phoff)!=size) return ENOEXEC;
    uintptr_t lo=UINTPTR_MAX,hi=0;
    for (unsigned i=0;i<e.e_phnum;i++) {
        Elf64_Phdr *s=p+i;
        if (s->p_type==PT_INTERP) {
            if (s->p_filesz<2 || s->p_filesz>=PATH_MAX || pread(fd,image->interp,s->p_filesz,s->p_offset)!=(long)s->p_filesz || image->interp[s->p_filesz-1]) return ENOEXEC;
        }
        if (s->p_type!=PT_LOAD || !s->p_memsz) continue;
        if (s->p_filesz>s->p_memsz || s->p_offset>(size_t)st.st_size || s->p_filesz>st.st_size-s->p_offset ||
            s->p_memsz>(1ul<<32) || s->p_vaddr>=(1ul<<47) || (s->p_vaddr^s->p_offset)&4095) return ENOEXEC;
        if (s->p_vaddr<lo) lo=s->p_vaddr&~4095ul;
        if (s->p_vaddr+s->p_memsz>hi) hi=ALIGN(s->p_vaddr+s->p_memsz);
    }
    if (lo>=hi || hi-lo>(1ul<<32) || e.e_entry<lo || e.e_entry>=hi) return ENOEXEC;
    int fixed=e.e_type==ET_EXEC?MAP_FIXED_NOREPLACE:0;
    void *region=mmap(fixed?(void *)lo:NULL,hi-lo,PROT_NONE,MAP_PRIVATE|MAP_ANONYMOUS|fixed,-1,0);
    if (region==MAP_FAILED) return errno;
    image->base=(uintptr_t)region-lo; image->entry=e.e_entry+image->base; image->count=e.e_phnum;
    for (unsigned i=0;i<e.e_phnum;i++) {
        Elf64_Phdr *s=p+i;
        if (s->p_type!=PT_LOAD || !s->p_memsz) continue;
        uintptr_t a=image->base+s->p_vaddr,off=a&4095; void *start=(void *)(a-off);
        size_t len=ALIGN(s->p_memsz+off);
        int prot=(s->p_flags&PF_R?PROT_READ:0)|(s->p_flags&PF_W?PROT_WRITE:0)|(s->p_flags&PF_X?PROT_EXEC:0);
        if (mprotect(start,len,PROT_READ|PROT_WRITE)) return errno;
        if (s->p_filesz && pread(fd,start,s->p_filesz+off,s->p_offset-off)!=(long)(s->p_filesz+off)) return ENOEXEC;
        if (mprotect(start,len,prot)) return errno;
        if (s->p_offset<=e.e_phoff && s->p_offset+s->p_filesz>=e.e_phoff+size) image->phdr=a+e.e_phoff-s->p_offset;
    }
    return image->phdr?0:ENOEXEC;
}
static int open_guest(const char *name,char *path) {
    int rc=convert_path(0,AT_FDCWD,name,path,true); if (rc) return rc;
    if (access(path,X_OK)) return -errno;
    int fd=open(path,O_RDONLY|O_CLOEXEC); return fd<0?-errno:fd;
}
int load_guest(const char *name,char **argv,char **env,int depth) {
    if (depth>4) return ELOOP;
    char path[PATH_MAX]; struct Image main={0},ld={0};
    int fd=open_guest(name,path); if (fd<0) return -fd;
    if (guest_path(path,guest_exe)) return ENOENT;
    char line[257]={0};
    if (pread(fd,line,256,0)>2 && line[0]=='#' && line[1]=='!') {
        close(fd);
        line[strcspn(line,"\r\n")]=0;
        char *exe=line+2+strspn(line+2," \t"),*opt=exe+strcspn(exe," \t");
        if (*opt) *opt++=0;
        opt+=strspn(opt," \t");
        char *args[1030]={exe}; int n=1;
        if (*opt) args[n++]=opt;
        args[n++]=(char *)name;
        for (int i=1;argv[i];i++) { if (n>1028) return E2BIG; args[n++]=argv[i]; }
        return load_guest(exe,args,env,depth+1);
    }
    int rc=map_elf(fd,&main); close(fd); if (rc) return rc;
    if (*main.interp) {
        fd=open_guest(main.interp,path); if (fd<0) return -fd;
        rc=map_elf(fd,&ld); close(fd); if (rc) return rc;
    }
    size_t space=16ul<<20;
    char *stack=mmap(NULL,space,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS|MAP_STACK,-1,0);
    if (stack==MAP_FAILED) return errno;
    uintptr_t *words=calloc(8192,sizeof(*words)); if (!words) return ENOMEM;
    char *sp=stack+space; unsigned n=1;
    for (int group=0;group<2;group++) {
        for (char **p=group?env:argv;*p;p++) {
            size_t len=strlen(*p)+1;
            if (n>=8100 || len+65536>(size_t)(sp-stack)) return E2BIG;
            sp-=len; memcpy(sp,*p,len); words[n++]=(uintptr_t)sp;
            if (!group) words[0]++;
        }
        n++;
    }
    unsigned long aux[]={AT_PHDR,main.phdr,AT_PHENT,sizeof(Elf64_Phdr),AT_PHNUM,main.count,AT_PAGESZ,4096,
        AT_BASE,ld.base,AT_ENTRY,main.entry,AT_UID,config.fake_root?0:getuid(),AT_EUID,config.fake_root?0:geteuid(),
        AT_GID,config.fake_root?0:getgid(),AT_EGID,config.fake_root?0:getegid(),AT_EXECFN,(uintptr_t)guest_exe,
        AT_RANDOM,getauxval(AT_RANDOM),AT_HWCAP,getauxval(AT_HWCAP),AT_HWCAP2,getauxval(AT_HWCAP2),
        AT_CLKTCK,getauxval(AT_CLKTCK),AT_SYSINFO_EHDR,getauxval(AT_SYSINFO_EHDR),AT_SECURE,0,AT_NULL,0};
    memcpy(words+n,aux,sizeof(aux)); size_t len=n*8+sizeof(aux);
    sp=(char *)((uintptr_t)(sp-len)&~15ul); memcpy(sp,words,len); free(words);
    if (config.trap) trap_start();
    uintptr_t entry=ld.entry?ld.entry:main.entry;
    asm volatile("mov %0,%%rsp; xor %%ebp,%%ebp; xor %%edx,%%edx; jmp *%1"::"r"(sp),"r"(entry):"rdx","memory");
    __builtin_unreachable();
}
