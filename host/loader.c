#include "sf.h"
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

extern char **environ;
extern void enter_guest(uintptr_t,void *) __attribute__((noreturn));
typedef struct {
    uintptr_t base,entry,phdr,count;
    char interp[PATH_MAX];
} Module;
static uintptr_t down(uintptr_t n) { return n&~4095ul; }
static uintptr_t up(uintptr_t n) { return down(n+4095); }
static void invalid(const char *path) {
    fprintf(stderr,"sfrun: %s: invalid ELF64 image\n",path); exit(126);
}
static int open_guest(const char *name,char *guest) {
    char host[PATH_MAX];
    int rc=resolve(getpid(),AT_FDCWD,name,true,guest,host);
    if (rc) { errno=-rc; die(name); }
    if (access(host,X_OK)) die(name);
    int fd=open(host,O_RDONLY|O_CLOEXEC);
    if (fd<0) die(name);
    return fd;
}
static void load(int fd,const char *name,Module *mod) {
    Elf64_Ehdr h;
    struct stat st;
    if (fstat(fd,&st) || pread(fd,&h,sizeof(h),0)!=sizeof(h) || memcmp(h.e_ident,ELFMAG,4)) invalid(name);
    if (h.e_machine!=EM_X86_64 || h.e_ident[EI_CLASS]!=ELFCLASS64) {
        fprintf(stderr,"sfrun: %s: ELF machine %u incompatible with x86_64. Use an amd64 rootfs or a matching emulator.\n",name,h.e_machine);
        exit(126);
    }
    if ((h.e_type!=ET_EXEC && h.e_type!=ET_DYN) || h.e_phentsize!=sizeof(Elf64_Phdr) ||
        !h.e_phnum || h.e_phnum>256) invalid(name);
    Elf64_Phdr ph[256]; size_t bytes=h.e_phnum*sizeof(*ph);
    if (pread(fd,ph,bytes,h.e_phoff)!=(ssize_t)bytes) invalid(name);
    uintptr_t low=UINTPTR_MAX,high=0;
    for (int i=0;i<h.e_phnum;i++) {
        Elf64_Phdr *p=ph+i;
        if (p->p_type==PT_INTERP) {
            if (p->p_filesz<2 || p->p_filesz>sizeof(mod->interp) ||
                pread(fd,mod->interp,p->p_filesz,p->p_offset)!=(ssize_t)p->p_filesz ||
                mod->interp[p->p_filesz-1]) invalid(name);
        }
        if (p->p_type!=PT_LOAD || !p->p_memsz) continue;
        if (p->p_vaddr>=1ull<<47 || p->p_memsz>(1ull<<47)-p->p_vaddr || p->p_filesz>p->p_memsz ||
            p->p_offset>(size_t)st.st_size || p->p_filesz>(size_t)st.st_size-p->p_offset ||
            (p->p_vaddr&4095)!=(p->p_offset&4095)) invalid(name);
        if (down(p->p_vaddr)<low) low=down(p->p_vaddr);
        if (up(p->p_vaddr+p->p_memsz)>high) high=up(p->p_vaddr+p->p_memsz);
    }
    if (low>=high || h.e_entry<low || h.e_entry>=high) invalid(name);
    bool fixed=h.e_type==ET_EXEC;
    void *base=mmap(fixed?(void *)low:NULL,high-low,PROT_NONE,
                    MAP_ANONYMOUS|MAP_PRIVATE|(fixed?MAP_FIXED_NOREPLACE:0),-1,0);
    if (base==MAP_FAILED) die(name);
    mod->base=(uintptr_t)base-low; mod->entry=mod->base+h.e_entry; mod->count=h.e_phnum;
    for (int i=0;i<h.e_phnum;i++) {
        Elf64_Phdr *p=ph+i;
        if (p->p_type!=PT_LOAD || !p->p_memsz) continue;
        uintptr_t start=mod->base+p->p_vaddr,end=start+p->p_filesz;
        int prot=((p->p_flags&PF_R)?PROT_READ:0)|((p->p_flags&PF_W)?PROT_WRITE:0)|((p->p_flags&PF_X)?PROT_EXEC:0);
        if (p->p_filesz && mmap((void *)down(start),up(end)-down(start),PROT_READ|PROT_WRITE,
                    MAP_PRIVATE|MAP_FIXED,fd,down(p->p_offset))==MAP_FAILED) die("map PT_LOAD");
        if (p->p_memsz>p->p_filesz && p->p_filesz) memset((void *)end,0,up(end)-end);
        if (mprotect((void *)down(start),up(start+p->p_memsz)-down(start),prot)) die("protect PT_LOAD");
        if (p->p_offset<=h.e_phoff && h.e_phoff+bytes<=p->p_offset+p->p_filesz)
            mod->phdr=start+h.e_phoff-p->p_offset;
    }
    if (!mod->phdr) invalid(name);
    close(fd);
}

/* Keep supervisor argv and its config on the original stack across fork/exec. */
static uintptr_t *initial_stack(Module *app,Module *ld,char **argv) {
    size_t size=8ul<<20;
    char *stack=mmap(NULL,size,PROT_READ|PROT_WRITE,MAP_ANONYMOUS|MAP_PRIVATE|MAP_STACK,-1,0);
    if (stack==MAP_FAILED || mprotect(stack,4096,PROT_NONE)) die("guest stack");
    char *sp=stack+size;
    uintptr_t words[2*ARG_MAX_SF+80]; unsigned n=1;
    for (int i=0;i<2;i++) {
        char **list=i?environ:argv;
        for (int j=0;list[j];j++) {
            size_t len=strlen(list[j])+1;
            if (j==ARG_MAX_SF || len>(size_t)(sp-stack)-65536) { errno=E2BIG; die("argv"); }
            sp-=len; memcpy(sp,list[j],len); words[n++]=(uintptr_t)sp;
        }
        if (!i) words[0]=n-1;
        words[n++]=0;
    }
    sp-=strlen(config.exe)+1; strcpy(sp,config.exe);
    uintptr_t id=config.fake?0:getuid(),gid=config.fake?0:getgid();
    uintptr_t aux[]={AT_PHDR,app->phdr,AT_PHENT,sizeof(Elf64_Phdr),AT_PHNUM,app->count,
        AT_PAGESZ,4096,AT_BASE,ld->base,AT_ENTRY,app->entry,AT_UID,id,AT_EUID,id,AT_GID,gid,AT_EGID,gid,
        AT_EXECFN,(uintptr_t)sp,AT_SECURE,0,AT_RANDOM,getauxval(AT_RANDOM),AT_CLKTCK,getauxval(AT_CLKTCK),
        AT_HWCAP,getauxval(AT_HWCAP),AT_HWCAP2,getauxval(AT_HWCAP2),AT_PLATFORM,getauxval(AT_PLATFORM),
        AT_SYSINFO_EHDR,getauxval(AT_SYSINFO_EHDR),AT_NULL,0};
    memcpy(words+n,aux,sizeof(aux)); n+=COUNT(aux);
    sp=(char *)((uintptr_t)(sp-n*sizeof(*words))&~15ul);
    return memcpy(sp,words,n*sizeof(*words));
}
void launch(char **argv,bool first) {
    char interp[PATH_MAX],line[257]={0},*script_args[ARG_MAX_SF+4];
    int fd=open_guest(config.exe,interp);
    if (pread(fd,line,sizeof(line)-1,0)>=2 && !memcmp(line,"#!",2)) {
        close(fd);
        line[strcspn(line,"\r\n")]=0;
        char *cmd=line+2+strspn(line+2," \t"),*arg=cmd+strcspn(cmd," \t");
        if (*arg) *arg++=0;
        arg+=strspn(arg," \t");
        int i=0; script_args[i++]=cmd;
        if (*arg) script_args[i++]=arg;
        script_args[i++]=strdup(config.exe);
        for (int j=1;argv[j] && i<ARG_MAX_SF;j++) script_args[i++]=argv[j];
        script_args[i]=NULL; argv=script_args;
        fd=open_guest(cmd,interp);
    }
    strcpy(config.exe,interp);
    Module app={0},ld={0}; load(fd,config.exe,&app);
    if (*app.interp) load(open_guest(app.interp,interp),app.interp,&ld);
    uintptr_t *sp=initial_stack(&app,&ld,argv);
    start_filter(first);
    enter_guest(ld.entry?ld.entry:app.entry,sp);
}
