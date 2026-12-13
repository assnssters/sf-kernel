#include "kernel.h"
#include "pe_start.h"

/* PE32+ on AMD64. All RVAs are checked against their owning image. */
typedef struct PACKED { u32 rva, size; } Directory;
typedef struct PACKED {
    u32 signature;
    u16 machine, count;
    u32 time, symbols, nsymbols;
    u16 optional, flags, magic;
    u8 linker[2];
    u32 code, data, bss, entry, code_rva;
    u64 base;
    u32 align, file_align;
    u8 version[16];
    u32 size, headers, checksum;
    u16 subsystem, dllflags;
    u64 stack, commit, heap, heap_commit;
    u32 loader_flags, directories;
    Directory dir[16];
} Pe;
typedef struct PACKED {
    char name[8];
    u32 size, rva, raw, offset;
    u8 unused[12];
    u32 flags;
} Section;
typedef struct PACKED { u32 names, time, forward, dll, iat; } Import;
typedef struct PACKED {
    u32 flags, time, ver, name, first, count, named, functions, names, ordinals;
} Export;
typedef struct { Node *file; const Pe *pe; u64 base; } Module;
typedef struct {
    Vm *vm;
    Module mods[PE_MODULES];
    unsigned count, fixups, imports;
    char directory[PATH_MAX];
    PeStart start;
    u32 next_tls;
} Loader;
_Static_assert(offsetof(Pe,dir) == 136 && sizeof(Section) == 40, "PE layout");
_Static_assert(PE_START_OFFSET + sizeof(PeStart) <= PAGE && PE_TLS_VECTOR + PE_MODULES*8 <= PE_TLS_DATA,
               "PEB and TEB layout");

static bool inside(Module *m, u64 rva, size_t len) {
    return rva < m->pe->size && len <= m->pe->size - rva;
}
static bool read_at(Loader *l, Module *m, u64 rva, void *out, size_t n) {
    return inside(m,rva,n) && vm_get(l->vm,out,m->base+rva,n);
}
static bool read_name(Loader *l, Module *m, u64 rva, char *out, size_t n) {
    return inside(m,rva,1) && vm_string(l->vm,out,MIN(n,m->pe->size-rva),m->base+rva);
}
static bool relocate(Loader *l, Module *m) {
    u64 delta = m->base - m->pe->base;
    if (!delta) return true;
    Directory d = m->pe->dir[5];
    if (!d.size || !inside(m,d.rva,d.size)) return false;
    for (u64 at = d.rva, end = at+d.size; at < end;) {
        struct { u32 page, len; } block;
        if (!read_at(l,m,at,&block,8) || block.len < 8 || block.len > end-at || (block.len & 1)) return false;
        for (u32 i = 8; i < block.len; i += 2) {
            u16 entry;
            if (!read_at(l,m,at+i,&entry,2)) return false;
            if (!(entry >> 12)) continue;
            u64 rva = (u64)block.page + (entry & 4095), val;
            if ((entry >> 12) != 10 || !read_at(l,m,rva,&val,8)) return false;
            val += delta;
            if (!vm_put(l->vm,m->base+rva,&val,8)) return false;
            l->fixups++;
        }
        at += block.len;
    }
    return true;
}
static u64 symbol(Loader *l, Module *m, const char *name, u16 ordinal) {
    Directory d = m->pe->dir[0];
    Export e;
    if (d.size < sizeof(e) || !read_at(l,m,d.rva,&e,sizeof(e)) || e.named > 65536) return 0;
    u32 index = ordinal - e.first;
    if (name) {
        index = UINT32_MAX;
        for (u64 i = 0; i < e.named; ++i) {
            u32 rva;
            u16 n;
            char s[128];
            if (!read_at(l,m,e.names+i*4,&rva,4) || !read_name(l,m,rva,s,sizeof(s))) return 0;
            if (!equal(s,name)) continue;
            if (!read_at(l,m,e.ordinals+i*2,&n,2)) return 0;
            index = n;
            break;
        }
    }
    u32 rva;
    if (index >= e.count || !read_at(l,m,e.functions+(u64)index*4,&rva,4) ||
        !rva || !inside(m,rva,1) || (rva >= d.rva && rva-d.rva < d.size)) return 0;
    return m->base + rva;
}
static Module *map_image(Loader *, Node *, bool);
static Module *library(Loader *l, const char *name) {
    char path[PATH_MAX] = "/Windows/System32/";
    size_t off = strlen(path);
    if (!strcopy(path+off, sizeof(path)-off, name)) return NULL;
    Node *node = lookup(path,true);
    if (!node) {
        off = strlen(l->directory);
        memcpy(path,l->directory,off);
        if (!strcopy(path+off,sizeof(path)-off,name)) return NULL;
        node = lookup(path,true);
    }
    if (!node) return NULL;
    for (unsigned i = 0; i < l->count; ++i)
        if (l->mods[i].file == node) return &l->mods[i];
    return map_image(l,node,true);
}
static bool imports(Loader *l, Module *m) {
    Directory d = m->pe->dir[1];
    if (!d.size) return true;
    if (!inside(m,d.rva,d.size)) return false;
    for (u64 off = 0; off + sizeof(Import) <= d.size; off += sizeof(Import)) {
        Import imp;
        char name[128];
        if (!read_at(l,m,d.rva+off,&imp,sizeof(imp))) return false;
        if (!imp.dll) return true;
        if (!read_name(l,m,imp.dll,name,sizeof(name))) return false;
        Module *dll = library(l,name);
        if (!dll) { logstr("[pe] failed to load DLL "); logstr(name); putc('\n'); return false; }
        u64 src = imp.names ? imp.names : imp.iat;
        for (u64 i = 0;; i += 8) {
            u64 thunk, address;
            if (!read_at(l,m,src+i,&thunk,8)) return false;
            if (!thunk) break;
            if (thunk >> 63) address = symbol(l,dll,NULL,thunk);
            else {
                if (!read_name(l,m,thunk+2,name,sizeof(name))) return false;
                address = symbol(l,dll,name,0);
            }
            if (!address) { logstr("[pe] unresolved "); logstr(name); putc('\n'); return false; }
            if (!inside(m,imp.iat+i,8) || !vm_put(l->vm,m->base+imp.iat+i,&address,8)) return false;
            ++l->imports;
        }
    }
    return false;
}
/* The TLS directory contains virtual addresses after relocation, not RVAs. */
static bool register_module(Loader *l, Module *m, bool dll) {
    PeModule *mod = &l->start.modules[l->start.count];
    mod->base = m->base;
    if (dll && m->pe->entry) {
        if (!inside(m,m->pe->entry,1) || !vm_check(l->vm,m->base+m->pe->entry,1,REQUIRE_EXEC)) return false;
        mod->entry = m->base + m->pe->entry;
    }
    Directory d = m->pe->dir[9];
    if (d.size) {
        struct { u64 begin,end,index,callbacks; u32 zero,flags; } tls;
        if (d.size < sizeof(tls) || !read_at(l,m,d.rva,&tls,sizeof(tls)) || tls.end < tls.begin) return false;
        u64 n = tls.end-tls.begin;
        if ((n && !inside(m,tls.begin-m->base,n)) || !inside(m,tls.index-m->base,4)) return false;
        unsigned shift = (tls.flags >> 20) & 15;
        u64 offset = ROUND(l->next_tls, shift ? 1ull << (shift-1) : 16ull);
        if (offset + n + tls.zero > PAGE || !vm_put(l->vm,tls.index,&l->start.count,4)) return false;
        mod->initial_data = tls.begin;
        mod->initial_size = n;
        mod->tls_offset = offset;
        l->next_tls = offset + n + tls.zero;
        if (tls.callbacks) {
            for (u64 p = tls.callbacks;; p += 8) {
                u64 fn;
                if (!read_at(l,m,p-m->base,&fn,8)) return false;
                if (!fn) break;
                if (!inside(m,fn-m->base,1) || !vm_check(l->vm,fn,1,REQUIRE_EXEC)) return false;
            }
            mod->callbacks = tls.callbacks;
        }
    }
    ++l->start.count;
    return true;
}
static Module *map_image(Loader *l, Node *file, bool dll) {
    if (!node_load(file) || file->size < 64 || memcmp(file->data,"MZ",2) || l->count == COUNT(l->mods)) return NULL;
    u32 offset;
    memcpy(&offset, file->data+60, 4);
    if (offset > file->size || sizeof(Pe) > file->size-offset) return NULL;
    const Pe *pe = (const void *)(file->data+offset);
    if (pe->signature != 0x4550 || pe->machine != 0x8664 || pe->magic != 0x20b ||
        pe->optional != sizeof(*pe)-24 || pe->directories != 16 || !!(pe->flags & 0x2000) != dll ||
        !pe->count || pe->count > 96 || pe->align < PAGE || pe->size > 64*1024*1024 ||
        pe->headers > file->size || pe->headers > pe->size || pe->base % PAGE ||
        offset+sizeof(Pe)+pe->count*sizeof(Section) > pe->headers) return NULL;
    Module *m = &l->mods[l->count++];
    *m = (Module){file,pe,pe->base};
    if (!vm_map(l->vm,m->base,pe->size,NX)) {
        m->base = 0x700000000ull + l->count * 0x4000000ull;
        if (!vm_map(l->vm,m->base,pe->size,NX)) return NULL;
    }
    if (!vm_put(l->vm,m->base,file->data,pe->headers)) return NULL;
    const Section *s = (const void *)(pe+1);
    for (int i = 0; i < pe->count; ++i, ++s) {
        u32 len = s->size > s->raw ? s->size : s->raw;
        if (!len) continue;
        u64 flags = (s->flags & 0x80000000 ? RW : 0) | (s->flags & 0x20000000 ? 0 : NX);
        if (s->rva % PAGE || !inside(m,s->rva,len) || s->offset > file->size || s->raw > file->size-s->offset ||
            !vm_put(l->vm,m->base+s->rva,file->data+s->offset,s->raw) ||
            !vm_protect(l->vm,m->base+s->rva,len,flags)) return NULL;
    }
    /* Dependencies finish mapping first, so the startup list is in attach order. */
    if (!relocate(l,m) || !imports(l,m) || !register_module(l,m,dll)) return NULL;
    return m;
}

#define PEB 0x7ffdf000ull
#define TEB 0x7ffde000ull
bool setup_teb(Vm *vm, u64 addr, u64 top, int tid) {
    u64 teb[14] = {[1]=top,[2]=top-STACK_SIZE,[6]=addr,[8]=current->pid,[9]=tid,
                   [11]=addr+PE_TLS_VECTOR,[12]=PEB};
    return vm_put(vm,addr,teb,sizeof(teb));
}
/* Standard PEB ProcessParameters and UNICODE_STRING CommandLine. Our CRT
 * also consumes a pre-split ANSI argv and envp after the public fields. */
static bool parameters(Vm *vm, const Args *args) {
    u64 params = PEB+PAGE;
    u64 command = params + 0x2000, str = params + 0x400;
    /* The private CRT ABI fixes envp at argv + 17. */
    if (args->argc>16 || args->envc>16) return false;
    u64 vectors[2][17] = {0};
    u16 line[4096];
    unsigned used = 0;
    for (int env = 0; env < 2; ++env) {
        for (int i = 0; i < (env ? args->envc : args->argc); ++i) {
            const char *s = env ? args->env[i] : args->argv[i];
            if (str+strlen(s)+1>command) return false;
            vectors[env][i] = str;
            if (!vm_put(vm,str,s,strlen(s)+1)) return false;
            str += strlen(s)+1;
            if (env) continue;
            if (used+strlen(s)+4>COUNT(line)) return false;
            if (i) line[used++] = ' ';
            bool quoted = !*s;
            for (const char *p = s; *p; p++) if (*p == ' ') quoted = true;
            if (quoted) line[used++] = '"';
            while (*s) line[used++] = (u8)*s++;
            if (quoted) line[used++] = '"';
        }
    }
    line[used] = 0;
    u64 unicode[] = {used*2 | ((u64)(used+1)*2 << 16), command};
    return vm_put(vm,PEB+0x20,&params,8) && vm_put(vm,params+0x70,unicode,sizeof(unicode)) &&
           vm_put(vm,command,line,2*(used+1)) && vm_put(vm,params+0x100,vectors,sizeof(vectors));
}
bool load_pe(Node *file, Image *img, const Args *args) {
    Loader l = {.vm=img->vm,.next_tls=PE_TLS_DATA};
    size_t n = strlen(file->path);
    while (n && file->path[n-1] != '/') --n;
    memcpy(l.directory,file->path,n);
    if (!vm_map(l.vm,TEB,6*PAGE,RW | NX) || !parameters(l.vm,args)) return false;
    /* Reserve ntdll's preferred base before any library that can be rebased. */
    Module *ntdll = library(&l,"ntdll.dll");
    if (!ntdll) return false;
    Module *exe = map_image(&l,file,false);
    if (!exe || !inside(exe,exe->pe->entry,1)) return false;
    l.vm->thread_start = symbol(&l,ntdll,"RtlUserThreadStart",0);
    img->entry = symbol(&l,ntdll,"RtlUserProcessStart",0);
    l.start.executable = exe->base + exe->pe->entry;
    if (!vm_check(l.vm,img->entry,1,REQUIRE_EXEC) || !vm_check(l.vm,l.vm->thread_start,1,REQUIRE_EXEC) ||
        !vm_check(l.vm,l.start.executable,1,REQUIRE_EXEC) ||
        !vm_put(l.vm,PEB+PE_START_OFFSET,&l.start,sizeof(l.start))) return false;
    if (!setup_teb(l.vm,TEB,STACK_TOP,current->tid) || !vm_put(l.vm,PEB+16,&exe->base,8)) return false;
    img->abi = WINDOWS;
    img->gs = TEB;
    img->sp = STACK_TOP - 40;
    logstr("[pe] DLLs="); number(l.count-1); logstr(" IAT="); number(l.imports);
    logstr(" DIR64="); number(l.fixups); logstr(" exe="); hex(l.start.executable); putc('\n');
    return true;
}
