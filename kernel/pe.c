#include "kernel.h"
#include "pe_start.h"

/* Normalize PE32 headers to PE32+ internally. RVAs stay image-relative. */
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
typedef struct { char path[PATH_MAX]; Pe header; const Pe *pe; u64 base; bool mapped; } Module;
typedef struct PeLoader {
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
            u64 rva = (u64)block.page + (entry & 4095), val=0;
            unsigned width=l->vm->pe32?4:8;
            if ((entry >> 12) != (width==4?3:10) || !read_at(l,m,rva,&val,width)) return false;
            val += delta;
            if (!vm_put(l->vm,m->base+rva,&val,width)) return false;
            l->fixups++;
        }
        at += block.len;
    }
    return true;
}
static Module *library(Loader *,const char *,bool);
static u64 symbol(Loader *l, Module *m, const char *name, u16 ordinal,unsigned depth) {
    if (depth>8) return 0;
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
        !rva || !inside(m,rva,1)) return 0;
    if (rva>=d.rva && rva-d.rva<d.size) {
        char text[160];
        if (!read_name(l,m,rva,text,MIN(sizeof(text),d.size-(rva-d.rva)))) return 0;
        char *p=text;
        while (*p && *p!='.') p++;
        if (!*p || p==text || !p[1]) return 0;
        *p++=0;
        Module *target=library(l,text,true);
        if (!target) return 0;
        if (*p!='#') return symbol(l,target,p,0,depth+1);
        unsigned n=0;
        while (*++p) {
            if (*p<'0' || *p>'9' || (n=n*10+*p-'0')>65535) return 0;
        }
        return symbol(l,target,NULL,n,depth+1);
    }
    return m->base + rva;
}
enum ImageType { PROGRAM, LIBRARY, DRIVER };
static Module *map_image(Loader *, Node *, enum ImageType);
static Module *library(Loader *l, const char *name,bool load) {
    char path[PATH_MAX],leaf[PATH_MAX];
    size_t n=strlen(name);
    if (!n || n+4>=sizeof(leaf)) return NULL;
    bool qualified=false,ext=false;
    for (size_t i=0;i<=n;i++) {
        char c=name[i];
        if (c=='/' || c=='\\' || c==':') { qualified=true; ext=false; }
        if (c=='.') ext=true;
        leaf[i]=(c>='A' && c<='Z')?c+32:c;
    }
    if (!ext) memcpy(leaf+n,".dll",5);
    if (equal(leaf,"ntoskrnl.exe")) name="ntoskrnl.dll";
    else if (starts(leaf,"api-ms-win-crt-")) name="ucrtbase.dll";
    else if (starts(leaf,"api-ms-win-core-path-") || equal(leaf,"pathcch.dll")) name="kernelbase.dll";
    else if (starts(leaf,"api-ms-win-core-") || starts(leaf,"ext-ms-win-kernel32-")) name="kernel32.dll";
    else if (starts(leaf,"api-ms-win-security-")) name="advapi32.dll";
    else if (!ext) { memcpy(leaf,name,n); name=leaf; }
    if (qualified) {
        if (win_path(name,path)) return NULL;
    } else {
        for (unsigned i=0;i<l->count;i++) {
            const char *base=l->mods[i].path;
            for (const char *q=base;*q;q++) if (*q=='/') base=q+1;
            if (iequal(base,name)) return &l->mods[i];
        }
        if (!load) return NULL;
        char full[PATH_MAX]="/Windows/System32/";
        if (l->vm->pe32) strcopy(full,sizeof(full),"/Windows/SysWOW64/");
        size_t prefix=strlen(full);
        if (!strcopy(full+prefix,sizeof(full)-prefix,name)) return NULL;
        if (win_path(full,path) || !lookup(path,false)) {
            size_t off=strlen(l->directory);
            memcpy(full,l->directory,off);
            if (!strcopy(full+off,sizeof(full)-off,name) || win_path(full,path)) return NULL;
        }
    }
    for (unsigned i=0;i<l->count;i++) if (iequal(l->mods[i].path,path)) return &l->mods[i];
    Node *node=load?lookup(path,false):NULL;
    return node?map_image(l,node,LIBRARY):NULL;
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
        Module *dll = library(l,name,true);
        if (!dll) { logstr("[pe] failed to load DLL "); logstr(name); putc('\n'); return false; }
        u64 src = imp.names ? imp.names : imp.iat;
        unsigned width=l->vm->pe32?4:8;
        for (u64 i = 0;; i += width) {
            u64 thunk=0, address;
            if (!read_at(l,m,src+i,&thunk,width)) return false;
            if (!thunk) break;
            bool ordinal=thunk >> (width*8-1);
            if (ordinal) address = symbol(l,dll,NULL,thunk,0);
            else {
                if (!read_name(l,m,thunk+2,name,sizeof(name))) return false;
                address = symbol(l,dll,name,0,0);
            }
            if (!address) {
                logstr("[pe] unresolved "); logstr(dll->path); putc('!');
                if (ordinal) { putc('#'); number((u16)thunk); } else logstr(name);
                putc('\n'); return false;
            }
            if (!inside(m,imp.iat+i,width) || !vm_put(l->vm,m->base+imp.iat+i,&address,width)) return false;
            ++l->imports;
        }
    }
    return false;
}
/* The TLS directory contains virtual addresses after relocation, not RVAs. */
static bool register_module(Loader *l, Module *m, bool dll) {
    PeModule *mod = &l->start.modules[l->start.count];
    *mod=(PeModule){0};
    mod->base = m->base;
    if (dll && m->pe->entry) {
        if (!inside(m,m->pe->entry,1) || !vm_check(l->vm,m->base+m->pe->entry,1,REQUIRE_EXEC)) return false;
        mod->entry = m->base + m->pe->entry;
    }
    Directory d = m->pe->dir[9];
    if (d.size) {
        struct { u64 begin,end,index,callbacks; u32 zero,flags; } tls;
        if (l->vm->pe32) {
            u32 words[6];
            if (d.size<sizeof(words) || !read_at(l,m,d.rva,words,sizeof(words))) return false;
            tls=(typeof(tls)){words[0],words[1],words[2],words[3],words[4],words[5]};
        } else if (d.size < sizeof(tls) || !read_at(l,m,d.rva,&tls,sizeof(tls))) return false;
        if (tls.end < tls.begin) return false;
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
            unsigned width=l->vm->pe32?4:8;
            for (u64 p = tls.callbacks;; p += width) {
                u64 fn=0;
                if (!read_at(l,m,p-m->base,&fn,width)) return false;
                if (!fn) break;
                if (!inside(m,fn-m->base,1) || !vm_check(l->vm,fn,1,REQUIRE_EXEC)) return false;
            }
            mod->callbacks = tls.callbacks;
        }
    }
    ++l->start.count;
    return true;
}
static bool header(Node *file,Pe *pe,const Section **sections) {
    if (!node_load(file) || file->size<64 || memcmp(file->data,"MZ",2)) return false;
    u32 offset;
    memcpy(&offset, file->data+60, 4);
    if (offset>file->size || file->size-offset<26) return false;
    const u8 *raw=file->data+offset;
    memcpy(pe,raw,26);
    bool x86=pe->machine==0x14c && pe->magic==0x10b;
    size_t size=sizeof(Pe)-(x86?16:0);
    if (pe->signature!=0x4550 || (!x86 && (pe->machine!=0x8664 || pe->magic!=0x20b)) ||
        pe->optional!=size-24 || file->size-offset<size) return false;
    if (x86) {
        memcpy(pe,raw,offsetof(Pe,stack));
        pe->base>>=32; /* BaseOfData precedes the 32-bit ImageBase. */
        memcpy(&pe->loader_flags,raw+112,8+sizeof(pe->dir));
    } else memcpy(pe,raw,sizeof(*pe));
    if (pe->directories!=16 ||
        !pe->count || pe->count > 96 || pe->align < PAGE || pe->size > 64*1024*1024 ||
        pe->headers > file->size || pe->headers > pe->size || pe->base % PAGE ||
        offset+size+pe->count*sizeof(Section) > pe->headers) return false;
    *sections=(const void *)(raw+size);
    return true;
}
/* GetBinaryType and CreateProcess use the same header decoder. */
int pe_binary_type(Node *file) {
    Pe pe={0}; const Section *sections;
    if (!header(file,&pe,&sections) || (pe.flags&0x2000) || pe.subsystem==1 ||
        !(pe.flags&2) || !pe.entry || pe.entry>=pe.size) return -1;
    return pe.machine==0x14c?0:6;
}
static Module *map_image(Loader *l, Node *file, enum ImageType type) {
    Pe decoded={0}; const Pe *pe=&decoded; const Section *s;
    if (l->count==COUNT(l->mods) || !header(file,&decoded,&s) || (pe->machine==0x14c)!=l->vm->pe32 ||
        (type==DRIVER ? pe->subsystem!=1 || !pe->entry || l->vm->pe32 : !!(pe->flags & 0x2000)!=(type==LIBRARY)) ||
        (type==PROGRAM && pe->subsystem==1)) return NULL;
    Module *m = &l->mods[l->count++];
    *m = (Module){.header=*pe,.base=pe->base};
    m->pe=&m->header;
    strcopy(m->path,PATH_MAX,file->path);
    if ((l->vm->pe32 && m->base+pe->size>0x80000000) || !vm_map(l->vm,m->base,pe->size,NX)) {
        m->base = l->vm->pe32 ? 0x10000000ull+l->count*0x2000000ull : 0x700000000ull + l->count * 0x4000000ull;
        if (!vm_map(l->vm,m->base,pe->size,NX)) return NULL;
    }
    m->mapped=true;
    if (!vm_put(l->vm,m->base,file->data,pe->headers)) return NULL;
    for (int i = 0; i < pe->count; ++i, ++s) {
        u32 len = s->size > s->raw ? s->size : s->raw;
        if (!len) continue;
        u64 flags = (s->flags & 0x80000000 ? RW : 0) | (s->flags & 0x20000000 ? 0 : NX);
        if (!policy_memory(flags) || s->rva % PAGE || !inside(m,s->rva,len) || s->offset > file->size || s->raw > file->size-s->offset ||
            !vm_put(l->vm,m->base+s->rva,file->data+s->offset,s->raw) ||
            !vm_protect(l->vm,m->base+s->rva,len,flags)) return NULL;
    }
    /* Dependencies finish mapping first, so the startup list is in attach order. */
    if (!relocate(l,m) || !imports(l,m) || !register_module(l,m,type==LIBRARY)) return NULL;
    return m;
}

#define PEB 0x7ff9f000ull
#define TEB (PEB-PAGE)
bool setup_teb(Vm *vm, u64 addr, u64 top, int tid) {
    if (vm->pe32) {
        u32 teb[13]={[0]=UINT32_MAX,[1]=top,[2]=top-STACK_SIZE,[6]=addr,[8]=current->pid,[9]=tid,
                     [11]=addr+PE_TLS_VECTOR,[12]=PEB};
        return vm_put(vm,addr,teb,sizeof(teb));
    }
    u64 teb[14] = {[1]=top,[2]=top-STACK_SIZE,[6]=addr,[8]=current->pid,[9]=tid,
                   [11]=addr+PE_TLS_VECTOR,[12]=PEB};
    return vm_put(vm,addr,teb,sizeof(teb));
}
static u32 next_utf8(const char **cursor) {
    const u8 *p=(const u8 *)*cursor;
    u32 c=*p++;
    (*cursor)++;
    if (c<128) return c;
    if (c<194 || c>244) return 0xfffd;
    int n=c<224?1:c<240?2:3;
    c&=0x7f>>(n+1);
    for (int i=0;i<n;i++) {
        if ((p[i]&192)!=128) return 0xfffd;
        c=(c<<6)|(p[i]&63);
    }
    if ((n==2 && c<2048) || (n==3 && c<65536) || c>0x10ffff || (c>=0xd800 && c<=0xdfff)) return 0xfffd;
    *cursor+=n;
    return c;
}
unsigned next_utf16(const char **cursor,u16 *out) {
    u32 c=next_utf8(cursor);
    if (c<=65535) { out[0]=c; return 1; }
    c-=65536;
    out[0]=0xd800+(c>>10); out[1]=0xdc00+(c&1023);
    return 2;
}
/* The shell has already split the arguments. Escape quotes and trailing
 * backslashes when rebuilding the Windows command line for other CRTs. */
static bool parameters(Vm *vm, const Args *args) {
    u64 params = PEB+PAGE;
    u64 command = params + 0x12000, str = params + 0x600;
    u64 vectors[2][MAX_ARGS+1] = {0};
    u16 line[32768];
    unsigned used = 0;
    for (int env = 0; env < 2; ++env) {
        for (int i = 0; i < (env ? args->envc : args->argc); ++i) {
            const char *s = env ? args->env[i] : args->argv[i];
            char executable[PATH_MAX];
            /* Windows parsers can treat slashes in a Unix argv[0] as options. */
            if (!env && !i && *s=='/') {
                if (!dos_path(s,executable)) return false;
                s=executable;
            }
            if (env && starts(s,"PATH=/")) s="PATH=C:\\Windows\\System32;C:\\Windows;C:\\Apps";
            if (str+strlen(s)+1>command) return false;
            vectors[env][i] = str;
            if (!vm_put(vm,str,s,strlen(s)+1)) return false;
            str += strlen(s)+1;
            if (env) continue;
            size_t length=strlen(s);
            if (i) line[used++] = ' ';
            bool quoted = !*s;
            for (const char *p = s; *p; p++) if (*p == ' ' || *p=='\t' || *p=='"') quoted = true;
            if (used+length+2*quoted>=COUNT(line)-1) return false;
            if (quoted) line[used++] = '"';
            while (*s) {
                unsigned slashes=0;
                while (*s=='\\') { ++slashes; ++s; }
                if (*s=='"' || (quoted && !*s)) slashes=slashes*2+(*s=='"');
                if (used+slashes+4>=COUNT(line)) return false;
                while (slashes--) line[used++]='\\';
                if (*s) used+=next_utf16(&s,line+used);
            }
            if (quoted) line[used++] = '"';
        }
    }
    line[used] = 0;
    /* Only descriptors surviving exec become Win32 standard handles. */
    u64 stdio[3]={0};
    for (unsigned i=0;i<COUNT(stdio);i++)
        if (current->files->slot[i] && !(current->files->cloexec&(1u<<i))) stdio[i]=(i+1)*4;
    if (vm->pe32) {
        u32 block=params,handles[]={stdio[0],stdio[1],stdio[2]},unicode[]={used*2|((used+1)*2<<16),command};
        u32 pointers[2][MAX_ARGS+1];
        for (unsigned i=0;i<2;i++) for (unsigned j=0;j<=MAX_ARGS;j++) pointers[i][j]=vectors[i][j];
        return vm_put(vm,PEB+0x10,&block,4) && vm_put(vm,params+0x18,handles,sizeof(handles)) &&
               vm_put(vm,params+0x40,unicode,sizeof(unicode)) && vm_put(vm,command,line,2*(used+1)) &&
               vm_put(vm,params+PE_ARGV,pointers[0],sizeof(pointers[0])) &&
               vm_put(vm,params+PE_ENVP,pointers[1],sizeof(pointers[1]));
    }
    u64 unicode[] = {used*2 | ((u64)(used+1)*2 << 16), command};
    return vm_put(vm,PEB+0x20,&params,8) && vm_put(vm,params+PE_STDIO,stdio,sizeof(stdio)) &&
           vm_put(vm,params+0x70,unicode,sizeof(unicode)) &&
           vm_put(vm,command,line,2*(used+1)) && vm_put(vm,params+PE_ARGV,vectors[0],sizeof(vectors[0])) &&
           vm_put(vm,params+PE_ENVP,vectors[1],sizeof(vectors[1]));
}

/* The kernel owns the image metadata. On a failed late import discard just
 * the mappings added by this call, leaving the running program intact. */
u64 pe_module(u64 op,u64 handle,u64 arg,u64 len) {
    Loader *l=current->vm->loader;
    if (!l) return 0;
    unsigned count=l->count,registered=l->start.count,tls=l->next_tls;
    char name[PATH_MAX];
    Module *m=NULL;
    for (unsigned i=0;i<l->count;i++) if (l->mods[i].base==handle) m=l->mods+i;
    u64 value=0;
    if (op==0 || op==1) {
        if (!arg) return op==0?l->mods[1].base:0;
        if (!userstr(name,sizeof(name),arg)) return 0;
        m=library(l,name,op==1);
        if (m) value=m->base;
    } else if (op==2 && m) {
        if (arg>65535 && !userstr(name,sizeof(name),arg)) return 0;
        value=symbol(l,m,arg>65535?name:NULL,arg,0);
    } else if (op==3 && (m || !handle)) {
        if (!m) m=l->mods+1;
        if (!dos_path(m->path,name) || !len) return 0;
        size_t n=MIN(strlen(name),len-1); name[n]=0;
        return copyout(arg,name,n+1)?n:0;
    } else if (op==4) {
        char path[PATH_MAX];
        if (handle || !nt_unicode(arg,name,sizeof(name)) || win_path(name,path)) return 0;
        for (unsigned i=0;i<l->count;i++) if (iequal(l->mods[i].path,path)) m=l->mods+i;
        if (!m) m=map_image(l,lookup(path,false),DRIVER);
        if (m && m->header.subsystem==1 && inside(m,m->header.entry,1) &&
            vm_check(l->vm,m->base+m->header.entry,1,REQUIRE_EXEC)) {
            u64 entry=m->base+m->header.entry;
            if (copyout(len,&entry,8)) value=m->base;
        }
    }
    if (value && l->count!=count && !copyout(PEB+PE_START_OFFSET,&l->start,sizeof(l->start))) value=0;
    if (!value) {
        while (l->count>count) {
            m=l->mods+--l->count;
            if (m->mapped) vm_unmap(l->vm,m->base,m->header.size);
        }
        l->start.count=registered; l->next_tls=tls;
    }
    return value;
}
bool load_pe(Node *file, Image *img, const Args *args) {
    Pe main={0}; const Section *sections;
    if (!header(file,&main,&sections) || !(main.flags&2) || !main.entry) return false;
    bool x86=img->vm->pe32=main.machine==0x14c;
    const u32 top=0x7f000000;
    if (x86) {
        vm_unmap(img->vm,STACK_TOP-STACK_SIZE,STACK_SIZE);
        if (!vm_map(img->vm,top-STACK_SIZE,STACK_SIZE,RW|NX)) return false;
        img->vm->next=0x2000000;
        img->vm->thread_top=top-2*STACK_SIZE;
    }
    Loader *l=kmalloc(sizeof(*l));
    if (!l) return false;
    img->vm->loader=l;
    l->vm=img->vm; l->next_tls=PE_TLS_DATA;
    size_t n = strlen(file->path);
    while (n && file->path[n-1] != '/') --n;
    memcpy(l->directory,file->path,n);
    if (!vm_map(l->vm,TEB,2*PAGE+PE_PARAMS_SIZE,RW | NX) || !parameters(l->vm,args)) return false;
    /* KUSER_SHARED_DATA: version and native architecture read directly by CRTs. */
    u32 shared=0x7ffe0000,version[]={10,0},build=22621,arch=9u<<16|1;
    static const u16 system_root[]=u"C:\\Windows";
    if (!vm_map(l->vm,shared,PAGE,NX) || !vm_put(l->vm,shared+0x26c,version,8) ||
        !vm_put(l->vm,shared+0x30,system_root,sizeof(system_root)) ||
        !vm_put(l->vm,shared+0x260,&build,4) || !vm_put(l->vm,shared+0x268,&arch,4)) return false;
    /* Reserve ntdll's preferred base before any library that can be rebased. */
    Module *ntdll = library(l,"ntdll.dll",true);
    if (!ntdll) return false;
    Module *exe = map_image(l,file,PROGRAM);
    if (!exe || !inside(exe,exe->pe->entry,1)) return false;
    l->vm->thread_start = symbol(l,ntdll,"RtlUserThreadStart",0,0);
    img->entry = symbol(l,ntdll,"RtlUserProcessStart",0,0);
    l->start.executable = exe->base + exe->pe->entry;
    if (!vm_check(l->vm,img->entry,1,REQUIRE_EXEC) || !vm_check(l->vm,l->vm->thread_start,1,REQUIRE_EXEC) ||
        !vm_check(l->vm,l->start.executable,1,REQUIRE_EXEC) ||
        !vm_put(l->vm,PEB+PE_START_OFFSET,&l->start,sizeof(l->start))) return false;
    if (!setup_teb(l->vm,TEB,x86?top:STACK_TOP,current->tid) ||
        !vm_put(l->vm,PEB+(x86?8:16),&exe->base,x86?4:8)) return false;
    img->abi = WINDOWS;
    img->gs = TEB;
    img->sp = x86?top-4:STACK_TOP-40;
    if (!quiet_exec) {
        logstr("[pe] DLLs="); number(l->count-1); logstr(" IAT="); number(l->imports);
        logstr(x86?" HIGHLOW=":" DIR64="); number(l->fixups); logstr(" exe="); hex(l->start.executable); putc('\n');
    }
    return true;
}
