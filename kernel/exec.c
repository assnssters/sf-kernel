#include "kernel.h"
#include "io.h"

int task_pdeath_sig(int);
int task_set_pdeath_sig(int,int);

bool quiet_exec;

struct PACKED Elf {
    u8 ident[16];
    u16 type, machine;
    u32 version;
    u64 entry, phoff, shoff;
    u32 flags;
    u16 size, entsize, count, shsize, shnum, strndx;
};
struct PACKED Program {
    u32 type, flags;
    u64 offset, va, pa, filesz, memsz, align;
};
struct ElfInfo { u64 phdr, count, entry, base, end; Node *interp; };
static bool initial_stack(Image *img, const Args *args, const struct ElfInfo *app, u64 interp) {
    u64 sp = STACK_TOP, words[2*MAX_ARGS+40];
    int n = 0;
    words[n++] = args->argc;
    for (int env = 0; env < 2; ++env) {
        for (int i = 0; i < (env ? args->envc : args->argc); ++i) {
            const char *str = env ? args->env[i] : args->argv[i];
            size_t len = strlen(str) + 1;
            sp -= len;
            if (!vm_put(img->vm, sp, str, len)) return false;
            words[n++] = sp;
        }
        words[n++] = 0;
    }
    u32 seed[4];
    for (int i = 0; i < 4; ++i) seed[i]=arch_counter();
    sp -= sizeof(seed);
    if (!vm_put(img->vm, sp, seed, sizeof(seed))) return false;
    u64 aux[] = {3,app->phdr, 4,sizeof(struct Program), 5,app->count, 6,PAGE, 7,interp, 9,app->entry,
                 11,current->cred.uid[0], 12,current->cred.uid[1], 13,current->cred.gid[0], 14,current->cred.gid[1],
                 17,HZ, 23,0, 25,sp, 31,words[1], 0,0};
    memcpy(words+n, aux, sizeof(aux));
    size_t len = n*8 + sizeof(aux);
    img->sp = (sp-len) & ~15ull;
    return vm_put(img->vm, img->sp, words, len);
}
static bool map_elf(Node *file, Vm *vm, u64 dynbase, struct ElfInfo *info) {
    const struct Elf *e = (const void *)file->data;
    if (file->size < sizeof(*e) || memcmp(e->ident, "\177ELF\2\1\1", 7) ||
        (e->type != 2 && e->type != 3) || e->machine != ELF_MACHINE || e->version != 1 ||
        e->entsize != sizeof(struct Program) || e->phoff > file->size ||
        e->count > (file->size-e->phoff)/e->entsize) return false;
    u64 bias = e->type == 3 ? dynbase : 0;
    const struct Program *ph = (const void *)(file->data + e->phoff);
    u64 phdr = 0, end = 0;
    for (int i = 0; i < e->count; ++i) {
        const struct Program *p = &ph[i];
        if (p->type == 3) {
            if (info->interp || p->filesz < 2 || p->filesz > PATH_MAX || p->offset > file->size ||
                p->filesz > file->size-p->offset || file->data[p->offset+p->filesz-1]) return false;
            char path[PATH_MAX];
            if (resolve_path("/",(const char *)file->data+p->offset,path,true)) return false;
            info->interp = lookup(path,false);
            if (!node_load(info->interp) || !(info->interp->mode & 0111)) return false;
            continue;
        }
        if (p->type != 1 || !p->memsz) continue;
        if (p->filesz > p->memsz || p->offset > file->size || p->filesz > file->size-p->offset ||
            p->memsz > 64*1024*1024 || p->va >= USER_TOP || p->va % PAGE != p->offset % PAGE) return false;
        u64 base = bias + p->va;
        u64 flags = (p->flags & 2 ? RW : 0) | (p->flags & 1 ? 0 : NX);
        if (!policy_memory(flags) || !vm_map(vm, base, p->memsz, flags) ||
            !vm_put(vm, base, file->data + p->offset, p->filesz)) return false;
        if (e->phoff >= p->offset && e->phoff + e->count * e->entsize <= p->offset + p->filesz)
            phdr = base + e->phoff - p->offset;
        if (base + p->memsz > end) end = base + p->memsz;
    }
    if (!end || e->entry >= USER_TOP - bias) return false;
    info->base = bias;
    info->entry = e->entry + bias;
    info->phdr = phdr;
    info->count = e->count;
    info->end = ROUND(end, PAGE);
    return vm_check(vm, info->entry, 1, REQUIRE_EXEC);
}
bool load_elf(Node *file, Image *img, const Args *args) {
    struct ElfInfo app = {0}, ld = {0};
    if (!map_elf(file,img->vm,0x400000,&app)) return false;
    if (app.interp) {
        if (!app.phdr || !map_elf(app.interp,img->vm,0x7f0000000000ull,&ld) || ld.interp) return false;
        if (!quiet_exec) { logstr("[elf] PT_INTERP "); logstr(app.interp->path); putc('\n'); }
    }
    img->vm->brk_base = img->vm->brk = app.end;
    img->abi = LINUX;
    img->entry = app.interp ? ld.entry : app.entry;
    return initial_stack(img,args,&app,ld.base);
}
static int load_image_inner(const char *path, const Args *args,int depth);
static int load_image(const char *path, const Args *args,int depth) {
    int rc = load_image_inner(path, args, depth);
    /* A vfork child that cannot exec must release its waiting parent. */
    if (rc && current->vfork) {
        current->vfork = false;
        for (int i=0;i<MAX_TASK;i++) {
            Task *p=task_at(i); if (!p) continue;
            if (p->state==WAIT_CHILD && (int)p->wait_key==current->tid) { task_wake(p,rc); break; }
        }
    }
    return rc;
}
static int load_image_inner(const char *path, const Args *args,int depth) {
    if (strace_enabled) { logstr("[try] pid="); number(current->pid); logstr(" tid="); number(current->tid); logstr(" "); logstr(path); putc('\n'); }
    Node *file = lookup(path, false);
    if (!file) return -E_NOENT;
    if (current->nt_child) {
        if (!node_access(file,4)) return -E_ACCES;
    } else if (!node_access(file,1) || !(file->mode&0111)) return -E_ACCES;
    if (!node_load(file)) return -E_ACCES;
    bool pe = file->size >= 2 && !memcmp(file->data, "MZ", 2);
    if ((current->nt_child || host_stdio) && !pe) return -E_NOEXEC;
    unsigned saved=current->denied;
    if (file->size>2 && !memcmp(file->data,"#!",2)) {
        if (depth>=4) return -40;
        char line[256],interp[PATH_MAX]; unsigned n=0;
        for (unsigned i=2;i<file->size && file->data[i]!='\n';i++) {
            if (n+1>=sizeof(line)) return -E_NOEXEC;
            line[n++]=file->data[i];
        }
        while (n && (line[n-1]==' ' || line[n-1]=='\t')) n--;
        line[n]=0;
        char *p=line;
        while (*p==' ' || *p=='\t') p++;
        char *cmd=p;
        while (*p && *p!=' ' && *p!='\t') p++;
        if (*p) *p++=0;
        while (*p==' ' || *p=='\t') p++;
        int rc=resolve_path(current->cwd,cmd,interp,true);
        if (rc) return rc;
        if (args->argc+1+!!*p>MAX_ARGS) return -E_2BIG;
        Args *next=kmalloc(sizeof(*next)); if (!next) return -E_NOMEM;
        next->envc=args->envc; memcpy(next->env,args->env,args->envc*ARG_SIZE);
        strcopy(next->argv[next->argc++],ARG_SIZE,cmd);
        if (*p) strcopy(next->argv[next->argc++],ARG_SIZE,p);
        strcopy(next->argv[next->argc++],ARG_SIZE,path);
        for (int i=1;i<args->argc;i++) strcopy(next->argv[next->argc++],ARG_SIZE,args->argv[i]);
        current->denied=policy_exec(file->path);
        rc=load_image(interp,next,depth+1);
        if (rc) current->denied=saved;
        kfree(next); return rc;
    }
    /* A vfork child shares the parent's address space until it execs: the
     * exec installs a new image and drops the child's reference, leaving the
     * suspended parent on its own. */
    bool vfork_exec = current->vfork && current->vm && current->vm->refs > 1;
    if (current->pid != current->tid || (current->vm && current->vm->refs > 1 && !vfork_exec)) return -E_AGAIN;
    Image img = {.vm = vm_create()};
    if (!img.vm) return -E_NOMEM;
    current->denied=policy_exec(file->path);
    bool loaded=vm_map(img.vm, STACK_TOP - STACK_SIZE, STACK_SIZE, RW | NX);
#ifdef __aarch64__
    /* mov x8, #__NR_rt_sigreturn; svc #0 */
    const u32 trampoline[]={0xd2801168,0xd4000001};
    loaded=loaded && !pe && load_elf(file,&img,args) && vm_map(img.vm,STACK_TOP,PAGE,0) &&
           vm_put(img.vm,STACK_TOP,trampoline,sizeof(trampoline));
#else
    loaded=loaded && (pe ? load_pe(file, &img, args) : load_elf(file, &img, args));
#endif
    if (!loaded) {
        vm_release(img.vm);
        current->denied=saved;
        return -E_NOEXEC;
    }
    if (current->vm && current->abi==LINUX && linux_sync_views(current,0,USER_TOP,false)) {
        vm_release(img.vm); current->denied=saved; return -E_IO;
    }
    for (int i = 0; i < MAX_FD; ++i)
        if (current->files->cloexec & (1ull << i)) close_fd(i);
#ifndef __aarch64__
    display_detach(current->pid);
    if (pe) nt_init_stdio(img.vm);
#endif
    if (vfork_exec) {
        /* The parent is asleep in clone sharing the old address space. Give
         * the child its own copy, then resume the parent at the clone call
         * with the child's tid as result; it never sees the new image. */
        current->vm = img.vm;
        current->vfork = false;
        /* vfork makes the clone syscall return the child's tid. */
        current->frame.rax = current->tid;
        for (int i=0;i<MAX_TASK;i++) {
            Task *p=task_at(i); if (!p) continue;
            if (p->state==WAIT_CHILD && (int)p->wait_key==current->tid) { task_wake(p,current->tid); break; }
        }
    } else {
        vm_release(current->vm);
        current->vm = img.vm;
    }
#ifdef __aarch64__
    current->frame = (Frame){.rip=img.entry,.rsp=img.sp};
#else
    current->frame = (Frame){.cs=img.vm->pe32?0x3b:0x23, .ss=0x1b, .rip=img.entry, .rsp=img.sp, .flags=0x202};
#endif
    current->fs = current->clear_tid = current->robust = 0;
    task_set_pdeath_sig(current->tid, 0); /* execve clears PR_SET_PDEATHSIG */
    if (img.vm->pe32) current->fs=img.gs;
    current->gs = img.vm->pe32?0:img.gs;
    current->abi = img.abi;
    current->cred.keep_caps=false;
    if (current->cred.uid[1]) current->cred.permitted=current->cred.effective=0;
    current->pending = 0;
    for (unsigned i=0;i<COUNT(current->actions);i++)
        if (current->actions[i].handler!=1) current->actions[i]=(Action){0};
    arch_reset_fp(current->fp);
    strcopy(current->name, sizeof(current->name), path);
    memset(current->comm,0,sizeof(current->comm));
    const char *leaf=path;
    for (const char *p=path;*p;p++) if (*p=='/') leaf=p+1;
    memcpy(current->comm,leaf,MIN(strlen(leaf),sizeof(current->comm)-1));
    current->cmdlen=0;
    for (int i=0;i<args->argc;i++) {
        size_t len=strlen(args->argv[i])+1;
        if (current->cmdlen+len>sizeof(current->cmdline)) break;
        memcpy(current->cmdline+current->cmdlen,args->argv[i],len); current->cmdlen+=len;
    }
    if (!quiet_exec) {
        logstr(img.vm->pe32 ? "[exec] PE32 " : pe ? "[exec] PE32+ " : "[exec] ELF64 "); logstr(path);
        logstr(" pid="); number(current->pid);
#ifdef __aarch64__
        logstr(" EL0 entry=");
#else
        logstr(" ring=3 entry=");
#endif
        hex(img.entry); putc('\n');
    }
    return 0;
}
int exec_image(const char *path,const Args *args) { return load_image(path,args,0); }