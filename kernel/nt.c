#include "kernel.h"
#include "nt_services.h"

#define NUMBER(name, id) name = id,
enum Service { NT_SERVICES(NUMBER) };
enum Status {
    SUCCESS=0, TIMEOUT=0x102, INVALID_HANDLE=0xc0000008, INVALID_PARAMETER=0xc000000d,
    NO_MEMORY=0xc0000017, DENIED=0xc0000022, BUFFER_SMALL=0xc0000023, FAULT=0xc0000005,
    NOT_FOUND=0xc0000034, EXISTS=0xc0000035, END_OF_FILE=0xc0000011, UNSUPPORTED=0xc0000002
};
typedef struct { u16 length, maximum; u32 pad; u64 buffer; } Unicode;
typedef struct { u64 size, root, name, flags, security, qos; } Attributes;
typedef struct { u64 status, info; } IoStatus;

/* Handles are aligned indices into the process object table. */
static u64 handle(int slot) { return (slot+1)*4; }
static int slot(u64 h) { return h && !(h & 3) && h <= MAX_FD*4 ? (int)(h/4)-1 : -1; }
static u32 publish(int index, u64 ptr) {
    if (index < 0) return NO_MEMORY;
    u64 h = handle(index);
    if (copyout(ptr,&h,8)) return SUCCESS;
    close_fd(index);
    return FAULT;
}
static bool unicode(u64 ptr, char *out, size_t n) {
    Unicode s;
    if (!copyin(&s,ptr,sizeof(s)) || s.length > s.maximum || s.length%2 || s.length/2 >= n) return false;
    for (unsigned i=0; i<s.length/2; i++) {
        u16 ch;
        if (!copyin(&ch,s.buffer+i*2,2) || ch >= 128 || !ch) return false;
        out[i] = ch;
    }
    out[s.length/2] = 0;
    return true;
}
static bool prefix(const char *s, const char *pattern) {
    while (*pattern) {
        if (!*s || (*s | 32) != (*pattern | 32)) return false;
        ++s; ++pattern;
    }
    return true;
}
static bool file_path(u64 ptr, char *out) {
    Attributes attr;
    char buf[PATH_MAX];
    if (!copyin(&attr,ptr,sizeof(attr)) || (u32)attr.size < sizeof(attr) || attr.root ||
        !unicode(attr.name,buf,sizeof(buf))) return false;
    const char *p = buf;
    if (prefix(p,"\\??\\") || prefix(p,"\\\\?\\")) p += 4;
    if (iequal(p,"\\Device\\Null") || iequal(p,"NUL")) return strcopy(out,PATH_MAX,"/dev/null");
    if (iequal(p,"\\Device\\Console") || iequal(p,"CONOUT$")) return strcopy(out,PATH_MAX,"/dev/console");
    const char *volume = "\\Device\\HarddiskVolume1";
    if (prefix(p,volume)) p += strlen(volume);
    else if (prefix(p,"C:")) p += 2;
    size_t i = 0;
    if (*p != '\\' && *p != '/') out[i++] = '/';
    while (*p && i < PATH_MAX-1) {
        char c = *p++;
        if (c == '\\') c = '/';
        out[i++] = (c >= 'A' && c <= 'Z') ? c+32 : c;
    }
    out[i] = 0;
    return !*p;
}
static u32 create_file(u64 *a) {
    char path[PATH_MAX];
    if (!file_path(a[2],path)) return INVALID_PARAMETER;
    if (!vm_check(current->vm,a[0],8,RW) || !vm_check(current->vm,a[3],16,RW)) return FAULT;
    unsigned disposition = (u32)a[7];
    bool write = a[1] & 0x40000006, read = a[1] & 0x80000001;
    unsigned flags = write ? (read ? 2 : 1) : 0;
    if (disposition > 5) return INVALID_PARAMETER;
    if (disposition != 1 && disposition != 4) flags |= 64;
    if (disposition == 2) flags |= 128;
    if (disposition == 0 || disposition >= 4) flags |= 512;
    bool exists = lookup(path,true) != NULL;
    int fd = open_file(path,flags,true);
    if (fd < 0) return fd == -E_NOENT ? NOT_FOUND : fd == -E_EXIST ? EXISTS : DENIED;
    IoStatus io = {SUCCESS,exists ? 1 : 2};
    copyout(a[3],&io,sizeof(io));
    return publish(fd,a[0]);
}
static u32 io_file(u64 *a, bool write) {
    int fd = slot(a[0]);
    if (!object(fd,FILE_OBJ)) return INVALID_HANDLE;
    if (!vm_check(current->vm,a[4],16,RW)) return FAULT;
    u64 offset = 0, *at = NULL;
    if (a[7]) {
        if (!copyin(&offset,a[7],8)) return FAULT;
        if (offset != (u64)-2) at = &offset;
    }
    i64 len = write ? file_write(fd,a[5],(u32)a[6],at) : file_read(fd,a[5],(u32)a[6],at);
    IoStatus io = {len < 0 ? (len == -E_FAULT ? FAULT : DENIED) :
                   !write && !len && (u32)a[6] ? END_OF_FILE : SUCCESS, len > 0 ? len : 0};
    copyout(a[4],&io,sizeof(io));
    return io.status;
}
static u32 protection(u64 flags) {
    if (flags & NOACCESS) return 1;
    return (flags & RW ? 4u : 2u) << (flags & NX ? 0 : 4);
}
static u64 vm_permissions(u32 protect) {
    if (protect == 1) return NOACCESS | NX;
    return (protect & 0x44 ? RW : 0) | (protect & 0x70 ? 0 : NX);
}
static u32 query_memory(u64 *a) {
    if (a[0] != UINT64_MAX || (u32)a[2] || a[4] < 48) return INVALID_PARAMETER;
    u64 base = FLOOR(a[1]), flags;
    if (!vm_flags(current->vm,base,&flags)) return INVALID_PARAMETER;
    u64 info[6] = {base,base,protection(flags),PAGE,0x1000 | ((u64)protection(flags) << 32),0x20000};
    u64 len = sizeof(info);
    if (a[5] && !copyout(a[5],&len,8)) return FAULT;
    return copyout(a[3],info,len) ? SUCCESS : FAULT;
}
static u32 protect_memory(u64 *a) {
    u64 addr, size, old;
    if (a[0] != UINT64_MAX) return INVALID_HANDLE;
    if (!copyin(&addr,a[1],8) || !copyin(&size,a[2],8) || !vm_check(current->vm,a[4],4,RW)) return FAULT;
    if (!size || !vm_flags(current->vm,addr,&old) ||
        !vm_protect(current->vm,addr,size,vm_permissions(a[3]))) return INVALID_PARAMETER;
    u32 prev = protection(old);
    return copyout(a[4],&prev,4) ? SUCCESS : FAULT;
}
static u32 virtual_memory(u64 *a, bool allocate) {
    u64 addr, size, sizeptr = a[allocate ? 3 : 2];
    if (a[0] != UINT64_MAX) return INVALID_HANDLE;
    Vm *vm = current->vm;
    if (!copyin(&addr,a[1],8) || !copyin(&size,sizeptr,8) ||
        !vm_check(vm,a[1],8,RW) || !vm_check(vm,sizeptr,8,RW)) return FAULT;
    if (size > 64*1024*1024 || addr % PAGE) return INVALID_PARAMETER;
    size = ROUND(size,PAGE);
    if (allocate) {
        if (!size || !(a[4] & 0x3000)) return INVALID_PARAMETER;
        unsigned i = 0;
        while (i < COUNT(vm->regions) && vm->regions[i].base) ++i;
        if (i == COUNT(vm->regions)) return NO_MEMORY;
        if (!addr) addr = vm->next;
        if (!vm_map(vm,addr,size,vm_permissions(a[5]))) return NO_MEMORY;
        vm->regions[i].base = addr;
        vm->regions[i].size = size;
        if (addr == vm->next) vm->next += ROUND(size,65536ull);
    } else {
        if (!addr) return INVALID_PARAMETER;
        unsigned i = 0;
        while (i < COUNT(vm->regions) && vm->regions[i].base != addr) ++i;
        if (i == COUNT(vm->regions)) return INVALID_PARAMETER;
        if ((u32)a[3] == 0x8000 && !size) size = vm->regions[i].size;
        else if ((u32)a[3] != 0x4000 || size != vm->regions[i].size) return INVALID_PARAMETER;
        vm_unmap(vm,addr,size);
        vm->regions[i].base = 0;
    }
    return copyout(a[1],&addr,8) && copyout(sizeptr,&size,8) ? SUCCESS : FAULT;
}

/* Volatile hierarchy, with paths rooted at \Registry. */
typedef struct { int parent; char name[64]; } Key;
typedef struct { int key; char name[64]; u32 type, len; u8 bytes[256]; } Value;
static Key keys[48] = {{-1,""},{0,"Registry"},{1,"Machine"},{1,"User"},{2,"Software"},{3,"Current"}};
static unsigned key_count = 6;
static Value values[64];
static unsigned value_count;

static u32 key_open(u64 *a, bool create) {
    Attributes attr;
    char path[PATH_MAX];
    if (!copyin(&attr,a[2],sizeof(attr)) || !unicode(attr.name,path,sizeof(path))) return INVALID_PARAMETER;
    int parent = 0;
    if (attr.root) {
        Object *o = object(slot(attr.root),KEY_OBJ);
        if (!o) return INVALID_HANDLE;
        parent = o->id;
    }
    bool made = false;
    for (char *p = path; *p;) {
        if (*p == '\\') { p++; continue; }
        char *part = p;
        while (*p && *p != '\\') ++p;
        if (*p) *p++ = 0;
        unsigned k = 1;
        while (k < key_count && (keys[k].parent != parent || !iequal(keys[k].name,part))) k++;
        if (k == key_count) {
            if (!create || !parent) return NOT_FOUND;
            if (k == COUNT(keys) || !strcopy(keys[k].name,sizeof(keys[k].name),part)) return NO_MEMORY;
            keys[k].parent = parent;
            made = true; key_count++;
        }
        parent = k;
    }
    if (!parent) return NOT_FOUND;
    u32 disposition = made ? 1 : 2;
    if (create && a[6] && !copyout(a[6],&disposition,4)) return FAULT;
    return publish(install(KEY_OBJ,parent),a[0]);
}
static u32 key_value(u64 *a, bool set) {
    Object *key = object(slot(a[0]),KEY_OBJ);
    if (!key) return INVALID_HANDLE;
    char name[64];
    if (!unicode(a[1],name,sizeof(name))) return INVALID_PARAMETER;
    unsigned i = 0;
    while (i < value_count && (values[i].key != key->id || !iequal(values[i].name,name))) ++i;
    if (set) {
        if (i == COUNT(values) || (u32)a[5] > 256) return NO_MEMORY;
        Value v = {.key=key->id, .type=a[3], .len=a[5]};
        strcopy(v.name,sizeof(v.name),name);
        if (!copyin(v.bytes,a[4],v.len)) return FAULT;
        values[i] = v;
        if (i == value_count) ++value_count;
        return SUCCESS;
    }
    if (i == value_count) return NOT_FOUND;
    if ((u32)a[2] != 2) return UNSUPPORTED;
    Value *v = &values[i];
    u32 len = 12 + v->len, header[3] = {0,v->type,v->len};
    if (!copyout(a[5],&len,4)) return FAULT;
    if ((u32)a[4] < len) return BUFFER_SMALL;
    return copyout(a[3],header,12) && copyout(a[3]+12,v->bytes,v->len) ? SUCCESS : FAULT;
}
static u32 create_thread(u64 *a) {
    if (a[3] != UINT64_MAX || (u32)a[6]) return INVALID_PARAMETER;
    if (!vm_check(current->vm,a[0],8,RW)) return FAULT;
    int index = install(THREAD_OBJ,0);
    if (index < 0) return NO_MEMORY;
    int tid = nt_thread(a[4],a[5],current->vm->thread_start);
    if (tid < 0) { close_fd(index); return INVALID_PARAMETER; }
    object(index,THREAD_OBJ)->id = tid;
    return publish(index,a[0]);
}
static u32 wait(u64 *a, bool delay) {
    u64 deadline = 0, ptr = a[delay ? 1 : 2];
    if (ptr) {
        i64 value;
        if (!copyin(&value,ptr,8)) return FAULT;
        if (value > 0) return UNSUPPORTED;
        deadline = ticks + (0ull-value+99999)/100000;
        if (!deadline) deadline = 1;
    }
    if (delay) {
        if (!ptr) return INVALID_PARAMETER;
        current->wake_at = deadline;
        current->state = SLEEPING;
        return SUCCESS;
    }
    Object *o = object(slot(a[0]),MUTEX_OBJ);
    if (o) return mutex_acquire(o,deadline);
    o = object(slot(a[0]),THREAD_OBJ);
    if (!o) return INVALID_HANDLE;
    return wait_thread(o->id,deadline);
}
static u32 window_service(u32 nr, u64 *a) {
    if (nr == NtUserCreateWindowEx) {
        Window *win = kmalloc(sizeof(*win));
        if (!win) return 0;
        if (!userstr(win->title,sizeof(win->title),a[0]) || !copyin(&win->x,a[1],4*sizeof(u32))) {
            kfree(win); return 0;
        }
        int fd = install(WINDOW_OBJ,0);
        if (fd < 0) { kfree(win); return 0; }
        object(fd,WINDOW_OBJ)->window = win;
        return handle(fd);
    }
    int fd = slot(a[0]);
    Object *o = object(fd,WINDOW_OBJ);
    if (!o) return 0;
    Window *win = o->window;
    if (nr == NtUserDestroyWindow) return close_fd(fd) == 0;
    if (nr == NtUserShowWindow) return paint_window(win,(u32)a[1] != 0);
    unsigned n = (u32)a[2];
    if (n >= sizeof(win->message) || !copyin(win->message,a[1],n)) return 0;
    win->message[n] = 0;
    return win->visible && paint_window(win,true) ? 16 : 0;
}
static u32 dispatch(u32 nr, u64 *a) {
    switch (nr) {
    case NtCreateFile: return create_file(a);
    case NtReadFile: case NtWriteFile: return io_file(a,nr == NtWriteFile);
    case NtClose: return close_fd(slot(a[0])) ? INVALID_HANDLE : SUCCESS;
    case NtAllocateVirtualMemory: case NtFreeVirtualMemory: return virtual_memory(a,nr == NtAllocateVirtualMemory);
    case NtProtectVirtualMemory: return protect_memory(a);
    case NtQueryVirtualMemory: return query_memory(a);
    case NtCreateThreadEx: return create_thread(a);
    case NtCreateMutant: {
        if (a[2]) return UNSUPPORTED;
        int i = install(MUTEX_OBJ,0);
        if (i < 0) return NO_MEMORY;
        if ((u8)a[3]) mutex_acquire(object(i,MUTEX_OBJ),0);
        return publish(i,a[0]);
    }
    case NtReleaseMutant: {
        Object *o = object(slot(a[0]),MUTEX_OBJ);
        if (!o) return INVALID_HANDLE;
        int previous = 1 - o->mutex.depth;
        if (a[1] && !copyout(a[1],&previous,4)) return FAULT;
        return mutex_release(o) ? SUCCESS : DENIED;
    }
    case NtQueryInformationThread: {
        Object *o = object(slot(a[0]),THREAD_OBJ);
        if (!o) return INVALID_HANDLE;
        if ((u32)a[1] != 0 || (u32)a[3] < 48) return INVALID_PARAMETER;
        u64 info[6] = {0,0,current->pid,o->id,1,0};
        return copyout(a[2],info,sizeof(info)) ? SUCCESS : FAULT;
    }
    case NtWaitForSingleObject: case NtDelayExecution: return wait(a,nr == NtDelayExecution);
    case NtTerminateThread: case NtTerminateProcess:
        task_exit(a[1],nr == NtTerminateProcess); return SUCCESS;
    case NtOpenKey: case NtCreateKey: return key_open(a,nr == NtCreateKey);
    case NtSetValueKey: case NtQueryValueKey: return key_value(a,nr == NtSetValueKey);
    case NtUserCreateWindowEx: case NtUserShowWindow: case NtUserDrawText: case NtUserDestroyWindow:
        return window_service(nr,a);
    case NtUserMessageBox: {
        char title[96], message[256];
        if (!userstr(title,sizeof(title),a[0]) || !userstr(message,sizeof(message),a[1])) return 0;
        return show_window(title,message);
    }
    default: return UNSUPPORTED;
    }
}
void nt_call(Frame *f) {
    u64 a[11] = {f->r10,f->rdx,f->r8,f->r9};
    unsigned extra = 0;
    switch ((u32)f->rax) {
    case NtCreateFile: case NtCreateThreadEx: extra = 7; break;
    case NtReadFile: case NtWriteFile: extra = 5; break;
    case NtCreateKey: extra = 3; break;
    case NtQueryValueKey: case NtSetValueKey: case NtAllocateVirtualMemory: case NtQueryVirtualMemory: extra = 2; break;
    case NtQueryInformationThread: case NtProtectVirtualMemory: extra = 1; break;
    }
    if (extra && !copyin(a+4,f->rsp+40,8*extra)) { f->rax = FAULT; return; }
    f->rax = dispatch(f->rax,a);
}
