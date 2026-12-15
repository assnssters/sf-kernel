#include "kernel.h"
#include "nt_services.h"
#include "nt_files.h"

#define NUMBER(name, id) name = id,
enum Service { NT_SERVICES(NUMBER) };
enum Status {
    SUCCESS=0, TIMEOUT=0x102, INVALID_HANDLE=0xc0000008, INVALID_PARAMETER=0xc000000d,
    NO_MEMORY=0xc0000017, DENIED=0xc0000022, BUFFER_SMALL=0xc0000023, FAULT=0xc0000005,
    NOT_FOUND=0xc0000034, EXISTS=0xc0000035, END_OF_FILE=0xc0000011, UNSUPPORTED=0xc0000002,
    NAME_EXISTS=0x40000000, TYPE_MISMATCH=0xc0000024, ADDRESS_CONFLICT=0xc0000018,
    NOT_MAPPED=0xc0000019, INVALID_VIEW_SIZE=0xc000001f, SECTION_TOO_BIG=0xc0000040,
    EMPTY_FILE=0xc000011e, MAPPED_ALIGNMENT=0xc0000220, USER_MAPPED_FILE=0xc0000243,
    NO_MORE_FILES=0x80000006, DELETE_PENDING=0xc0000056, DIR_NOT_EMPTY=0xc0000101,
    NOT_DIRECTORY=0xc0000103, IS_DIRECTORY=0xc00000ba, REPARSE_ENCOUNTERED=0xc000050b,
    SHARING_VIOLATION=0xc0000043, CANCELLED=0xc0000120
};
typedef struct { u16 length, maximum; u32 pad; u64 buffer; } Unicode;
typedef struct { u64 size, root, name, flags, security, qos; } Attributes;
typedef struct { u64 status, info; } IoStatus;

/* Handles are aligned indices into the process object table. */
static u64 handle(int slot) { return (slot+1)*4; }
static int slot(u64 h) { return h && !(h & 3) && h <= MAX_FD*4 ? (int)(h/4)-1 : -1; }
enum { PROCESS_TERMINATE=1, PROCESS_QUERY=0x400, PROCESS_LIMITED=0x1000, SYNCHRONIZE=0x100000, PROCESS_ALL=0x1fffff };
enum { SECTION_QUERY=1, SECTION_WRITE=2, SECTION_READ=4, SECTION_ALL=0xf001f,
       SEC_FILE=0x800000, SEC_COMMIT=0x8000000, VIEW_ALIGN=65536 };
enum { PAGE_NONE=1, PAGE_READ=2, PAGE_WRITE=4, PAGE_COPY=8 };
enum { FILE_READ=1, FILE_WRITE=2, FILE_APPEND=4, FILE_EXECUTE=0x20, FILE_WRITE_ATTRIBUTES=0x100, DELETE_ACCESS=0x10000,
       FILE_DIRECTORY=1, FILE_NON_DIRECTORY=0x40, FILE_DELETE_ON_CLOSE=0x1000, FILE_OPEN_LINK=0x200000,
       FILE_DISPOSITION=13, FILE_DISPOSITION_EX=64 };
enum { SHARE_READ=1, SHARE_WRITE=2, SHARE_DELETE=4, SHARE_ALL=7 };
static u32 publish(int index, u64 ptr) {
    if (index < 0) return NO_MEMORY;
    u64 h = handle(index);
    if (copyout(ptr,&h,8)) return SUCCESS;
    close_fd(index);
    return FAULT;
}
bool nt_unicode(u64 ptr, char *out, size_t n) {
    Unicode s;
    if (!copyin(&s,ptr,sizeof(s)) || s.length > s.maximum || s.length%2 || s.length/2 >= n) return false;
    size_t used=0;
    for (unsigned i=0; i<s.length/2; i++) {
        u16 ch;
        if (!copyin(&ch,s.buffer+i*2,2) || !ch) return false;
        u32 c=ch;
        if (ch>=0xd800 && ch<=0xdfff) {
            if (ch>=0xdc00 || ++i>=s.length/2 || !copyin(&ch,s.buffer+i*2,2) || ch<0xdc00 || ch>0xdfff) return false;
            c=65536+((c-0xd800)<<10)+(ch-0xdc00);
        }
        unsigned bytes=c<128?1:c<2048?2:c<65536?3:4;
        if (used+bytes>=n) return false;
        for (unsigned j=bytes-1;j;j--) { out[used+j]=128+(c&63); c>>=6; }
        out[used]=c|(bytes==1?0:bytes==2?192:bytes==3?224:240);
        used+=bytes;
    }
    out[used]=0;
    return true;
}
static u32 file_access(u32 access) {
    u32 mask=access&0x0fffffff;
    if (access&0x80000000) mask|=0x120089;
    if (access&0x40000000) mask|=0x120116;
    if (access&0x20000000) mask|=0x1200a0;
    if (access&0x10000000) mask|=0x1f01ff;
    return mask;
}
/* Linux dup2 can put the same open PTY in all three slots. Classify each
 * slot once, preserving the direction and reduced rights of NT children. */
void nt_init_stdio(Vm *vm) {
    Files *f=current->files;
    vm->console=tty_session(current);
    for (int fd=0;fd<3;fd++) {
        Object *o=object(fd,FILE_OBJ);
        if (f->slot[fd] && (!o || !is_tty(o->node))) vm->explicit_stdio=true;
        if (!o || f->console[fd] || (o->node->kind!=CONSOLE && o->node->kind!=PTS)) continue;
        f->console[fd]=fd?WIN_CONSOLE_OUTPUT:WIN_CONSOLE_INPUT;
        unsigned mode=o->flags&3;
        f->access[fd]=file_access((mode!=1?0x80000000u:0)|(mode!=0?0x40000000u:0));
    }
}
/* Share reservations belong to the original open, even after a reduced-rights
 * duplicate outlives it. An open for attributes alone reserves no access.
 * A section must not prevent an already accepted disposition from committing. */
static u32 check_sharing(const Node *node,unsigned requested,unsigned allowed,bool section) {
    if ((!section && !requested) || (node->kind!=REGULAR && node->kind!=TMPFILE &&
                                    node->kind!=DIRECTORY && node->kind!=SYMLINK)) return SUCCESS;
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (!t || !t->files) continue;
        for (unsigned j=0;j<MAX_FD;j++) {
            Object *o=t->files->slot[j];
            if (!o || o->type!=FILE_OBJ || !o->share_access || !same_file(node,o->node)) continue;
            if (section && (o->delete_on_close || o->posix_delete || o->node->delete_pending)) return DELETE_PENDING;
            if ((requested&~o->share_allowed) || (o->share_access&~allowed)) return SHARING_VIOLATION;
        }
    }
    return SUCCESS;
}
static u32 deletion_status(Node *node,bool ignore_readonly) {
    int rc=vfs_can_delete(node,ignore_readonly);
    return !rc?SUCCESS:rc==-E_NOTEMPTY?DIR_NOT_EMPTY:rc==-E_BUSY?USER_MAPPED_FILE:
           rc==-E_NOENT?NOT_FOUND:DENIED;
}
static u32 file_path(u64 ptr,char *out,bool *inherit,u32 options,u8 *console) {
    Attributes attr;
    char buf[PATH_MAX];
    if (!copyin(&attr,ptr,sizeof(attr)) || (u32)attr.size < sizeof(attr) ||
        !nt_unicode(attr.name,buf,sizeof(buf))) return INVALID_PARAMETER;
    *inherit=attr.flags&2;
    Object *root=object(slot(attr.root),FILE_OBJ);
    if (attr.root && !root) return INVALID_HANDLE;
    unsigned mode=attr.flags&0x40?WIN_FOLD:0;
    if (options&FILE_OPEN_LINK) mode|=WIN_OPEN_LINK;
    if (attr.flags&0x1000) mode|=WIN_NO_REPARSE;
    int rc=win_open_path(buf,out,root?root->node:NULL,mode,console);
    return !rc?SUCCESS:rc==-E_NOENT?NOT_FOUND:rc==-E_NOTDIR?NOT_DIRECTORY:
           rc==-E_OPNOTSUPP?REPARSE_ENCOUNTERED:INVALID_PARAMETER;
}
static u32 create_file(u64 *a) {
    char path[PATH_MAX];
    bool inherit;
    u8 console=0;
    u32 options=a[8],access=file_access(a[1]);
    u32 status=file_path(a[2],path,&inherit,options,&console);
    if (status) return status;
    if (!vm_check(current->vm,a[0],8,RW) || !vm_check(current->vm,a[3],16,RW)) return FAULT;
    if (iequal(path,"/Device/Afd/Mio")) {
        IoStatus io={SUCCESS,1}; copyout(a[3],&io,sizeof(io));
        return publish(install(AFD_OBJ,0),a[0]);
    }
    unsigned disposition = (u32)a[7];
    bool write=access&(FILE_WRITE|FILE_APPEND),read=access&FILE_READ;
    unsigned flags = write ? (read ? 2 : 1) : 0;
    if (disposition>5 || ((u32)a[6]&~SHARE_ALL) || ((options&FILE_DIRECTORY) && (options&FILE_NON_DIRECTORY)))
        return INVALID_PARAMETER;
    bool on_close=options&FILE_DELETE_ON_CLOSE;
    if (on_close && !(access&DELETE_ACCESS)) return DENIED;
    if (disposition != 1 && disposition != 4) flags |= 64;
    if (disposition == 2) flags |= 128;
    if (disposition == 0 || disposition >= 4) flags |= 512;
    Node *existing=lookup(path,false);
    if (existing && existing->delete_pending) return DELETE_PENDING;
    if (options&FILE_DIRECTORY) {
        if (!existing && (flags&64)) return UNSUPPORTED;
        if (existing && existing->kind!=DIRECTORY) return NOT_DIRECTORY;
    }
    if (existing && existing->kind==DIRECTORY && ((options&FILE_NON_DIRECTORY) || (flags&512))) return IS_DIRECTORY;
    if (existing && existing->kind==SYMLINK && (write || (flags&512))) return DENIED;
    if (existing && write && !(existing->mode&0222) && existing->kind==REGULAR) return DENIED;
    if ((flags&512) && !(access&FILE_WRITE)) return DENIED;
    unsigned requested=(access&(FILE_READ|FILE_EXECUTE)?SHARE_READ:0) | (write?SHARE_WRITE:0) |
                       (access&DELETE_ACCESS?SHARE_DELETE:0);
    if (existing && disposition==2) return EXISTS;
    if (existing && (status=check_sharing(existing,requested,a[6],false))) return status;
    if (existing && on_close && (status=deletion_status(existing,false))) return status;
    int fd = open_file(path,flags,false);
    if (fd < 0) return fd == -E_NOENT || fd == -E_NXIO ? NOT_FOUND : fd == -E_EXIST ? EXISTS : fd == -E_BUSY ? USER_MAPPED_FILE : DENIED;
    current->files->handle_flags[fd]=inherit;
    current->files->access[fd]=access;
    Object *file=object(fd,FILE_OBJ);
    if (file->node->kind==CONSOLE || file->node->kind==PTS)
        current->files->console[fd]=console?console:write?WIN_CONSOLE_OUTPUT:WIN_CONSOLE_INPUT;
    file->nt_open=true;
    file->share_access=requested; file->share_allowed=a[6];
    file->delete_on_close=on_close;
    IoStatus io = {SUCCESS,existing ? 1 : 2};
    copyout(a[3],&io,sizeof(io));
    return publish(fd,a[0]);
}
static u32 io_file(u64 *a, bool write) {
    int fd = slot(a[0]);
    Object *file=object(fd,FILE_OBJ);
    if (!file && !object(fd,PIPE_OBJ)) return INVALID_HANDLE;
    u8 console=current->files->console[fd];
    if (console==(write?WIN_CONSOLE_INPUT:WIN_CONSOLE_OUTPUT)) return INVALID_HANDLE;
    u32 access=current->files->access[fd];
    unsigned required=!write?FILE_READ:console?FILE_WRITE:FILE_WRITE|FILE_APPEND;
    if (file && (file->node->kind==SYMLINK || ((file->nt_open || console) && !(access&required)))) return DENIED;
    if (!vm_check(current->vm,a[4],16,RW)) return FAULT;
    u64 offset = 0, *at = NULL;
    if (a[7]) {
        if (!copyin(&offset,a[7],8)) return FAULT;
        if (offset != (u64)-2) at = &offset;
    }
    if (write && file && (offset==UINT64_MAX || (file->nt_open && !(access&FILE_WRITE)))) {
        if (at) offset=file->node->size;
        else file->pos=file->node->size;
    }
    i64 len = write ? file_write(fd,a[5],(u32)a[6],at) : file_read(fd,a[5],(u32)a[6],at);
    if (current->state==IO_WAIT) {
        current->wait_out=console==WIN_CONSOLE_INPUT?a[4]:0;
        return current->frame.rax;
    }
    account_io(write,len);
    IoStatus io = {len < 0 ? (len == -E_FAULT ? FAULT : DENIED) :
                   !write && !len && (u32)a[6] ? END_OF_FILE : SUCCESS, len > 0 ? len : 0};
    copyout(a[4],&io,sizeof(io));
    return io.status;
}
/* Processed Ctrl+C completes pending console reads. Other threads keep their
 * waits, including socket polls, sleep deadlines and mutex ownership. */
void nt_interrupt_console(void) {
    IoStatus io={CANCELLED,0};
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (!t || t->pid!=current->pid || t->state!=IO_WAIT || t->frame.rax!=NtReadFile || !t->wait_out) continue;
        task_wake(t,copyout(t->wait_out,&io,sizeof(io))?CANCELLED:FAULT);
    }
}
/* A display VT can host several independent graphical terminals. The
 * original session ID also prevents a recycled PTY number matching here. */
static bool same_console(const Task *t,ConsoleSession s) {
    ConsoleSession own=current->vm->console;
    return own.sid && own.sid==s.sid && own.pty==s.pty && t->tty==current->tty;
}
static u32 console_processes(u64 list,u64 count) {
    u32 capacity,pids[MAX_TASK],used=0;
    if (!list || !copyin(&capacity,count,4) || !capacity) return INVALID_PARAMETER;
    if (!tty_session(current).pgid) return INVALID_HANDLE;
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (!t || process_find(t->pid)!=t) continue;
        ConsoleSession s=tty_session(t);
        if (s.pgid && same_console(t,s)) pids[used++]=t->pid;
    }
    if (capacity>=used && !copyout(list,pids,used*sizeof(*pids))) return FAULT;
    return copyout(count,&used,4)?SUCCESS:FAULT;
}
static u32 free_console(u64 streams) {
    Files *f=current->files;
    u64 stdio[3];
    if (!copyin(stdio,streams,sizeof(stdio))) return FAULT;
    for (unsigned i=0;i<COUNT(stdio);i++) {
        int fd=slot(stdio[i]);
        if (fd>=0 && f->console[fd]) stdio[i]=0;
    }
    if (!copyout(streams,stdio,sizeof(stdio))) return FAULT;
    nt_interrupt_console();
    for (int fd=0;fd<MAX_FD;fd++) if (f->console[fd]) close_fd(fd);
    current->vm->console.pgid=0;
    current->vm->console_handler=0;
    return SUCCESS;
}
static u32 attach_console(u32 pid,u64 streams) {
    Vm *vm=current->vm;
    ConsoleSession saved=vm->console;
    if (tty_session(current).pgid || !saved.sid) return DENIED;
    Task *t=process_find(pid==UINT32_MAX?current->ppid:(int)pid);
    if (!t) return INVALID_PARAMETER;
    ConsoleSession target=tty_session(t);
    if (!target.pgid) return INVALID_HANDLE;
    if (!same_console(t,target)) return DENIED;

    /* Reopen the terminal itself, independently of the target's redirected
     * streams. Publish all handles in one syscall, or roll back every open. */
    u64 stdio[3];
    int opened[3]={-1,-1,-1};
    Files *f=current->files;
    if (!copyin(stdio,streams,sizeof(stdio))) return FAULT;
    vm->console=target;
    u32 status=FAULT;
    for (int i=0;i<3;i++) {
        if (vm->explicit_stdio && stdio[i]) continue;
        int fd=open_file("/dev/tty",2,false);
        if (fd<0) {
            status=fd==-E_MFILE || fd==-E_NOMEM?NO_MEMORY:INVALID_HANDLE;
            goto fail;
        }
        /* The CRT uses slots 0..2 directly. A redirected file can still
         * occupy one of them even after SetStdHandle(NULL). */
        if (!f->slot[i]) {
            f->slot[i]=f->slot[fd]; f->slot[fd]=NULL;
            fd=i;
        }
        f->slot[fd]->stream=i;
        f->console[fd]=i?WIN_CONSOLE_OUTPUT:WIN_CONSOLE_INPUT;
        f->access[fd]=file_access(0xc0000000);
        opened[i]=fd;
        stdio[i]=handle(fd);
    }
    if (!copyout(streams,stdio,sizeof(stdio))) goto fail;
    vm->console_handler=0;
    return SUCCESS;
fail:
    for (int i=0;i<3;i++) if (opened[i]>=0) close_fd(opened[i]);
    vm->console=saved;
    return status;
}
static bool directory_link(Node *node) {
    char path[PATH_MAX];
    if (node->kind!=SYMLINK || !*node->path || resolve_path("/",node->path,path,true)) return false;
    Node *target=lookup(path,false);
    return target && target->kind==DIRECTORY;
}
static SfInfo describe(Node *n) {
    if (!n) return (SfInfo){.type=3}; /* pipe */
    bool file=n->kind==REGULAR || n->kind==TMPFILE || n->kind==DIRECTORY || n->kind==SYMLINK;
    bool dir=n->kind==DIRECTORY || directory_link(n);
    return (SfInfo){.bytes=n->kind==SYMLINK?0:n->size,.type=file?1:2,.inode=node_id(n),.links=n->disk?n->links:!!*n->path,
                    .attributes=(dir?16u:32u) | (!(n->mode&0222)?1u:0u) | (n->kind==SYMLINK?0x400u:0),
                    .access=n->atime,.modified=n->mtime};
}
static u32 disposition(Object *o,u64 *a) {
    if (!o || !(current->files->access[slot(a[0])]&DELETE_ACCESS)) return DENIED;
    bool extended=(u32)a[4]==FILE_DISPOSITION_EX;
    u32 bits=0,len=extended?4:1;
    if ((u32)a[3]<len) return INVALID_PARAMETER;
    if (!copyin(&bits,a[2],len)) return FAULT;
    if (!extended) bits=!!bits;
    if (bits&~0x13u) return INVALID_PARAMETER;
    if (bits&1) {
        u32 rc=deletion_status(o->node,bits&16);
        if (rc) return rc;
    } else if (o->node->disk && !permitted(DISK_WRITE)) return DENIED;
    o->posix_delete=(bits&3)==3;
    if (!o->posix_delete) o->node->delete_pending=bits&1;
    return SUCCESS;
}
static u32 file_info(u64 *a,bool set) {
    Object *o=object(slot(a[0]),FILE_OBJ);
    if (!o && !object(slot(a[0]),PIPE_OBJ)) return INVALID_HANDLE;
    if (!vm_check(current->vm,a[1],16,RW)) return FAULT;
    SfInfo info=describe(o?o->node:NULL);
    if (o) info.position=o->pos;
    u64 data[3]={0};
    void *result=data;
    unsigned len=8;
    if (set && ((u32)a[4]==FILE_DISPOSITION || (u32)a[4]==FILE_DISPOSITION_EX)) {
        u32 rc=disposition(o,a);
        if (rc) return rc;
        len=0;
    } else if (set) {
        if (!o || info.type!=1 || (u32)a[3]<8 || !copyin(data,a[2],8) || (i64)data[0]<0) return INVALID_PARAMETER;
        if ((u32)a[4]==0x5347) {
            if ((u32)a[3]<16 || !copyin(data,a[2],16)) return FAULT;
            if (o->nt_open?!(current->files->access[slot(a[0])]&FILE_WRITE_ATTRIBUTES):!(o->flags&3)) return DENIED;
            if (vfs_setattr(o->node,TIMES,data[0],data[1])) return DENIED;
        } else if ((u32)a[4]==14) o->pos=data[0];
        else if ((u32)a[4]==20) {
            if (!(o->flags&3) || (o->nt_open && !(current->files->access[slot(a[0])]&FILE_WRITE))) return DENIED;
            int rc=vfs_setattr(o->node,TRUNCATE,data[0],0);
            if (rc) return rc==-E_BUSY?USER_MAPPED_FILE:DENIED;
        } else return UNSUPPORTED;
        len=0;
    } else {
        switch ((u32)a[4]) {
        case 5: data[0]=ROUND(info.bytes,PAGE); data[1]=info.bytes;
            data[2]=info.links | ((u64)(o && (o->node->delete_pending || o->posix_delete || !*o->node->path))<<32) |
                    ((u64)!!(info.attributes&16)<<40); len=24; break;
        case 6: data[0]=info.inode; break;
        case 14: data[0]=info.position; break;
        case 0x5346: result=&info; len=sizeof(info); break;
        default: return UNSUPPORTED;
        }
        if ((u32)a[3]<len) return BUFFER_SMALL;
        if (!copyout(a[2],result,len)) return FAULT;
    }
    IoStatus io={SUCCESS,len};
    return copyout(a[1],&io,sizeof(io))?SUCCESS:FAULT;
}
static u32 path_service(u64 *a) {
    char path[PATH_MAX],buf[PATH_MAX],dst[PATH_MAX];
    if (a[0]==SF_SEARCH) {
        char search[ARG_SIZE]="C:\\Apps";
        if (!userstr(buf,sizeof(buf),a[1]) || (a[3] && !userstr(search,sizeof(search),a[3]))) return INVALID_PARAMETER;
        if (win_search(buf,search,path) || !dos_path(path,dst)) return NOT_FOUND;
        return copyout(a[2],dst,strlen(dst)+1)?SUCCESS:FAULT;
    }
    if (a[0]==SF_CWD) strcopy(path,PATH_MAX,current->cwd);
    else if (a[0]==SF_FULL) {
        if (!userstr(buf,sizeof(buf),a[1]) || win_full_path(buf,path)) return INVALID_PARAMETER;
        return copyout(a[2],path,strlen(path)+1)?SUCCESS:FAULT;
    }
    else if (a[0]==SF_REALPATH) {
        Object *o=object(slot(a[1]),FILE_OBJ);
        if (!o || !*o->node->path || !dos_path(o->node->path,buf)) return INVALID_HANDLE;
        return copyout(a[2],buf,strlen(buf)+1)?SUCCESS:FAULT;
    }
    else {
        bool link=a[0]==SF_DELETE || a[0]==SF_RMDIR || a[0]==SF_MOVE || a[0]==SF_LINK || a[0]==SF_INFO || a[0]==SF_SYMLINK;
        if (!userstr(buf,sizeof(buf),a[1]) || win_open_path(buf,path,NULL,WIN_FOLD|(link?WIN_OPEN_LINK:0),NULL)) return NOT_FOUND;
    }
    Node *node=lookup(path,false);
    if (!node && a[0]!=SF_MKDIR && a[0]!=SF_SYMLINK) return NOT_FOUND;
    int rc;
    switch (a[0]) {
    case SF_CWD:
        if (!dos_path(path,buf)) return INVALID_PARAMETER;
        return copyout(a[2],buf,strlen(buf)+1)?SUCCESS:FAULT;
    case SF_CHDIR:
        if (node->kind!=DIRECTORY) return NOT_FOUND;
        if (!node_access(node,1)) return DENIED;
        strcopy(current->cwd,PATH_MAX,path); return SUCCESS;
    case SF_BINARY: {
        if (!node_access(node,4)) return DENIED;
        int type=pe_binary_type(node);
        if (type<0) return 0xc000007b;
        return copyout(a[2],&type,4)?SUCCESS:FAULT;
    }
    case SF_INFO: {
        SfInfo info=describe(node);
        return copyout(a[2],&info,sizeof(info))?SUCCESS:FAULT;
    }
    case SF_MKDIR:
        if (node) return EXISTS;
        rc=vfs_change(MKDIR,path,NULL,0755); break;
    case SF_SYMLINK: {
        if (node) return EXISTS;
        if (!userstr(buf,sizeof(buf),a[2]) || !*buf) return INVALID_PARAMETER;
        /* A relative link must keep its target relative to the link's own
         * directory, including after the directory moves. */
        if (buf[0]=='/' || buf[0]=='\\' || buf[1]==':') {
            if (win_open_path(buf,dst,NULL,WIN_FOLD|WIN_OPEN_LINK,NULL)) return INVALID_PARAMETER;
        } else {
            strcopy(dst,sizeof(dst),buf);
            for (char *p=dst;*p;p++) if (*p=='\\') *p='/';
        }
        rc=vfs_change(SYM,path,dst,0); break;
    }
    case SF_RMDIR: case SF_DELETE: {
        if ((node->kind==DIRECTORY || directory_link(node))!=(a[0]==SF_RMDIR)) return DENIED;
        u32 status=check_sharing(node,SHARE_DELETE,SHARE_ALL,false);
        if (status) return status;
        status=deletion_status(node,false);
        if (status) return status;
        if (node->opened) {
            node->delete_pending=true;
            return SUCCESS;
        }
        rc=vfs_change(node->kind==DIRECTORY?RMDIR:REMOVE_FILE,path,NULL,0); break;
    }
    case SF_MODE: rc=vfs_setattr(node,CHMOD,(node->mode&~0222u)|(a[2]&1?0:0200),0); break;
    case SF_TIMES: rc=vfs_setattr(node,TIMES,a[2],a[3]); break;
    case SF_MOVE: case SF_LINK: {
        if (!userstr(buf,sizeof(buf),a[2]) || win_open_path(buf,dst,NULL,WIN_FOLD|WIN_OPEN_LINK,NULL)) return INVALID_PARAMETER;
        Node *old=lookup(dst,false);
        if (old && (!a[3] || a[0]==SF_LINK)) return EXISTS;
        if (node->delete_pending || (old && old->delete_pending)) return DELETE_PENDING;
        if (old && !(old->mode&0222)) return DENIED;
        if (a[0]==SF_MOVE && (check_sharing(node,SHARE_DELETE,SHARE_ALL,false) ||
                             (old && check_sharing(old,SHARE_DELETE,SHARE_ALL,false)))) return SHARING_VIOLATION;
        rc=vfs_change(a[0]==SF_MOVE?RENAME:LINK,path,dst,0); break;
    }
    default: return INVALID_PARAMETER;
    }
    return !rc?SUCCESS:rc==-E_EXIST?EXISTS:rc==-E_NOENT?NOT_FOUND:rc==-E_NOTEMPTY?DIR_NOT_EMPTY:
           rc==-E_BUSY?USER_MAPPED_FILE:DENIED;
}
static u32 directory(u64 *a) {
    Object *o=object(slot(a[0]),FILE_OBJ);
    if (!o || o->node->kind!=DIRECTORY) return INVALID_HANDLE;
    if (!(current->files->access[slot(a[0])]&FILE_READ)) return DENIED;
    SfDir item={0};
    if (!copyin(&item.offset,a[1],8)) return FAULT;
    u64 ino; u8 type;
    int rc=vfs_item(o->node,&item.offset,item.name,&ino,&type);
    if (rc<=0) return rc?NOT_FOUND:END_OF_FILE;
    return copyout(a[1],&item,sizeof(item))?SUCCESS:FAULT;
}
/* The NT records use byte lengths, no trailing NUL, and 8-byte alignment
 * between entries. Keep the next unread position on the open description. */
typedef struct {
    u32 next,index;
    u64 created,access,modified,changed,size,allocation;
    u32 attributes,length,ea;
    u8 short_length,reserved;
    u16 short_name[12];
    u64 id;
    u16 name[256];
} IdBothDir;
_Static_assert(offsetof(IdBothDir,name)==104,"FILE_ID_BOTH_DIR_INFORMATION layout");
static u32 query_directory(u64 *a) {
    int fd=slot(a[0]);
    Object *o=object(fd,FILE_OBJ);
    if (!o) return INVALID_HANDLE;
    Node *dir=o->node;
    if (dir->kind!=DIRECTORY && !directory_link(dir)) return NOT_DIRECTORY;
    if (!(current->files->access[fd]&FILE_READ)) return DENIED;
    if (a[1] || a[2] || a[3] || a[9]) return UNSUPPORTED;
    unsigned header;
    switch ((u32)a[7]) {
    case 1: header=64; break;  /* FileDirectoryInformation */
    case 2: header=68; break;  /* FileFullDirectoryInformation */
    case 3: header=94; break;  /* FileBothDirectoryInformation */
    case 37: header=offsetof(IdBothDir,name); break;
    default: return UNSUPPORTED;
    }
    u32 size=a[6],used=0,previous=0;
    if (size<header+2) return BUFFER_SMALL;
    if (!vm_check(current->vm,a[4],sizeof(IoStatus),RW)) return FAULT;
    u64 off=(u8)a[10]?0:o->dir_offset;
    while (dir->kind==DIRECTORY && *dir->path) {
        char name[256],path[PATH_MAX]; u64 ino; u8 type;
        int rc=vfs_item(dir,&off,name,&ino,&type);
        if (rc<0) return NOT_FOUND;
        if (!rc) break;
        Node *node;
        if (equal(name,".")) node=dir;
        else {
            if (resolve_path(dir->path,name,path,false)) return INVALID_PARAMETER;
            node=lookup(path,false);
            if (!node) return NOT_FOUND;
        }
        SfInfo f=describe(node);
        IdBothDir record={0};
        record.id=f.inode;
        record.attributes=f.attributes;
        record.created=record.modified=record.changed=(f.modified+11644473600ull)*10000000;
        record.access=(f.access+11644473600ull)*10000000;
        record.size=(f.attributes&16)?0:f.bytes;
        record.allocation=ROUND(record.size,PAGE);
        const char *p=name;
        u16 *wide=(u16 *)((u8 *)&record+header);
        while (*p) record.length+=2*next_utf16(&p,wide+record.length/2);
        u32 offset=ROUND(used,8ull),bytes=header+record.length;
        if (offset>size || bytes>size-offset) {
            if (!used) return BUFFER_SMALL;
            break;
        }
        if (!copyout(a[5]+offset,&record,bytes)) return FAULT;
        u32 delta=offset-previous;
        if (used && !copyout(a[5]+previous,&delta,4)) return FAULT;
        previous=offset; used=offset+bytes;
        o->dir_offset=off;
        if ((u8)a[8]) break;
    }
    IoStatus io={used?SUCCESS:NO_MORE_FILES,used};
    return copyout(a[4],&io,sizeof(io))?io.status:FAULT;
}
static u32 afd_poll(Object *,u64 *);
static u32 device_io(u64 *a) {
    Object *afd=object(slot(a[0]),AFD_OBJ);
    if (afd) return afd_poll(afd,a);
    Object *o=object(slot(a[0]),FILE_OBJ);
    if (!o) return INVALID_HANDLE;
    if (!vm_check(current->vm,a[4],16,RW)) return FAULT;
    u32 result[6]={0};
    DiskPerformance performance;
    const void *data=result;
    unsigned n;
    StatFs st;
    if ((u32)a[5]==0x70020 && volume_ready && (o->node->disk || equal(o->node->path,"/Windows") || equal(o->node->path,"/"))) {
        volume_performance(&performance); data=&performance; n=sizeof(performance); /* IOCTL_DISK_PERFORMANCE */
    } else if ((u32)a[5]==0x9003c && o->node->disk && !volume_stats(&st)) { /* FSCTL_GET_COMPRESSION */
        n=2;
    } else if ((u32)a[5]==0x2d1080 && o->node->disk) { /* IOCTL_STORAGE_GET_DEVICE_NUMBER */
        result[0]=7; n=12;
    } else if ((u32)a[5]==0x70000 && o->node->disk && !volume_stats(&st)) { /* IOCTL_DISK_GET_DRIVE_GEOMETRY */
        result[0]=st.blocks*st.bsize/(512*63*16); result[2]=12;
        result[3]=16; result[4]=63; result[5]=512; n=24;
    } else return UNSUPPORTED;
    if ((u32)a[9]<n) return BUFFER_SMALL;
    IoStatus io={SUCCESS,n};
    return copyout(a[8],data,n) && copyout(a[4],&io,16)?SUCCESS:FAULT;
}
static u32 protection(u64 flags) {
    if (flags & NOACCESS) return PAGE_NONE;
    if (flags & WRITE_COPY) return PAGE_COPY;
    return (flags & RW ? 4u : 2u) << (flags & NX ? 0 : 4);
}
static u64 vm_permissions(u32 protect) {
    if (protect == 1) return NOACCESS | NX;
    return (protect & 0x44 ? RW : 0) | (protect & 0x70 ? 0 : NX);
}
static VmRegion *region_at(Vm *vm,u64 address) {
    for (unsigned i=0;i<COUNT(vm->regions);i++) {
        VmRegion *r=vm->regions+i;
        if (address>=r->base && address-r->base<r->size) return r;
    }
    return NULL;
}
/* Skip fixed views and VirtualAlloc reservations ahead of the allocation
 * cursor. Their addresses need not be in creation order. */
static u64 next_address(Vm *vm,u64 size) {
    u64 base=vm->next;
    for (unsigned i=0;i<COUNT(vm->regions);) {
        VmRegion *r=vm->regions+i++;
        if (base<r->base+r->size && base+size>r->base) {
            base=ROUND(r->base+r->size,65536ull);
            i=0;
        }
    }
    return base;
}
static u32 query_memory(u64 *a) {
    if (a[0] != UINT64_MAX || (u32)a[2] || a[4] < 48) return INVALID_PARAMETER;
    u64 base = FLOOR(a[1]), flags;
    if (base>=USER_TOP) return INVALID_PARAMETER;
    u64 info[6]={base};
    if (!vm_flags(current->vm,base,&flags)) {
        info[3]=(base<USER_MIN?USER_MIN:vm_free_end(current->vm,base))-base;
        info[4]=0x10000 | ((u64)PAGE_NONE<<32); /* MEM_FREE */
    } else {
        info[1]=base; info[2]=protection(flags); info[3]=PAGE;
        info[4]=0x1000 | ((u64)protection(flags)<<32); info[5]=0x20000;
    }
    VmRegion *r=region_at(current->vm,base);
    if (r) {
        info[1]=r->base;
        info[2]=r->protection;
        if (r->section) info[5]=0x40000; /* MEM_MAPPED */
        u64 next;
        while (base+info[3]<r->base+r->size && vm_flags(current->vm,base+info[3],&next) && next==flags)
            info[3]+=PAGE;
    }
    u64 len = sizeof(info);
    if (a[5] && !copyout(a[5],&len,8)) return FAULT;
    return copyout(a[3],info,len) ? SUCCESS : FAULT;
}
static u32 protect_memory(u64 *a) {
    u64 addr, size, old;
    if (a[0] != UINT64_MAX) return INVALID_HANDLE;
    if (!copyin(&addr,a[1],8) || !copyin(&size,a[2],8) || !vm_check(current->vm,a[4],4,RW)) return FAULT;
    if (!size || addr>=USER_TOP || size>USER_TOP-addr || !vm_flags(current->vm,addr,&old)) return INVALID_PARAMETER;
    Vm *vm=current->vm;
    u32 requested=a[3];
    u64 perms=vm_permissions(requested);
    for (unsigned i=0;i<COUNT(vm->regions);i++) {
        VmRegion *r=vm->regions+i;
        if (!r->section || addr>=r->base+r->size || addr+size<=r->base) continue;
        if (addr<r->base || addr+size>r->base+r->size) return INVALID_PARAMETER;
        if (requested!=PAGE_NONE && (r->protection==PAGE_NONE ||
            (requested!=PAGE_READ && requested!=PAGE_COPY && !(requested==PAGE_WRITE && r->protection==PAGE_WRITE))))
            return INVALID_PARAMETER;
        if (requested==PAGE_COPY) perms=NX|WRITE_COPY;
    }
    if (requested==PAGE_COPY && !(perms&WRITE_COPY)) return INVALID_PARAMETER;
    if (!policy_memory(perms)) return DENIED;
    if (!vm_protect(vm,addr,size,perms)) return INVALID_PARAMETER;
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
        if (!policy_memory(vm_permissions(a[5]))) return DENIED;
        if (!size || !(a[4] & 0x3000)) return INVALID_PARAMETER;
        unsigned i = 0;
        while (i < COUNT(vm->regions) && vm->regions[i].base) ++i;
        if (i == COUNT(vm->regions)) return NO_MEMORY;
        bool automatic=!addr;
        if (automatic) addr=next_address(vm,size);
        if (vm->pe32 && (addr>=0x80000000 || size>0x80000000-addr)) return NO_MEMORY;
        if (!vm_map(vm,addr,size,vm_permissions(a[5]))) return NO_MEMORY;
        vm->regions[i]=(VmRegion){.base=addr,.size=size,.protection=a[5]};
        if (automatic) vm->next=addr+ROUND(size,65536ull);
    } else {
        VmRegion *r=region_at(vm,addr);
        if (!r || r->base!=addr || r->section) return INVALID_PARAMETER;
        if ((u32)a[3] == 0x8000 && !size) size = r->size;
        else if ((u32)a[3] != 0x4000 || size != r->size) return INVALID_PARAMETER;
        vm_unmap(vm,addr,size);
        *r=(VmRegion){0};
    }
    return copyout(a[1],&addr,8) && copyout(sizeptr,&size,8) ? SUCCESS : FAULT;
}

/* The first six slots are predefined hives. Persist indexes and data only,
 * never the per-process handles. RAM-only boot archives keep volatile keys. */
typedef struct { int parent; char name[64]; } Key;
typedef struct { int key; char name[64]; u32 type, len; u8 bytes[256]; } Value;
static Key keys[48] = {{-1,""},{0,"Registry"},{1,"Machine"},{1,"User"},{2,"Software"},{3,"Current"}};
static unsigned key_count = 6;
static Value values[64];
static unsigned value_count;
typedef struct {
    char magic[4];
    u32 nk,nv;
    Key k[COUNT(keys)];
    Value v[COUNT(values)];
} Registry;
static bool registry_loaded;
/* A deleted key's handles must not refer to a later occupant of its slot. */
static int key_ids[COUNT(keys)],last_key_id;
static int key_index(Object *o) {
    if (o) for (unsigned i=1;i<key_count;i++) if (key_ids[i]==o->id) return i;
    return 0;
}
static u32 restore_registry(void) {
    if (registry_loaded) return SUCCESS;
    Node *n=external_root?lookup(SF_REGISTRY_DB,false):NULL;
    if (n) {
        if (!n->disk || n->kind!=REGULAR || n->links!=1 || n->size<offsetof(Registry,v) ||
            n->size>sizeof(Registry) || !node_load(n)) return INVALID_PARAMETER;
        const Registry *db=(const void *)n->data;
        if (memcmp(db->magic,"SFK1",4) || db->nk<key_count || db->nk>COUNT(keys) ||
            db->nv>COUNT(values) || n->size!=offsetof(Registry,v)+db->nv*sizeof(Value) ||
            memcmp(db->k,keys,key_count*sizeof(Key))) return INVALID_PARAMETER;
        for (unsigned i=key_count;i<db->nk;i++) {
            const Key *k=db->k+i;
            if (k->parent<=0 || (unsigned)k->parent>=i || !*k->name || k->name[63]) return INVALID_PARAMETER;
        }
        for (unsigned i=0;i<db->nv;i++) {
            const Value *v=db->v+i;
            if (v->key<=0 || (unsigned)v->key>=db->nk || v->name[63] || v->len>sizeof(v->bytes)) return INVALID_PARAMETER;
        }
        key_count=db->nk; value_count=db->nv;
        memcpy(keys,db->k,key_count*sizeof(Key));
        memcpy(values,db->v,value_count*sizeof(Value));
    }
    /* Like wine.inf, provide the empty home-page key that Internet Options
     * opens for writing. Keep the six SFK1 hive indexes stable on old disks. */
    const char *defaults[]={"Software","Microsoft","Internet Explorer","Main"};
    unsigned parent=5,used=key_count;
    for (unsigned i=0;i<COUNT(defaults);i++) {
        unsigned k=1;
        while (k<used && (keys[k].parent!=(int)parent || !iequal(keys[k].name,defaults[i]))) k++;
        if (k==COUNT(keys)) break;
        if (k==used) {
            keys[k]=(Key){.parent=parent};
            strcopy(keys[k].name,sizeof(keys[k].name),defaults[i]);
            used++;
        }
        parent=k;
        if (i+1==COUNT(defaults)) key_count=used;
    }
    for (unsigned i=1;i<key_count;i++) key_ids[i]=++last_key_id;
    registry_loaded=true;
    return SUCCESS;
}
static u32 store_registry(Registry *db) {
    if (!external_root) return SUCCESS;
    if (!permitted(DISK_WRITE)) return DENIED;
    memcpy(db->magic,"SFK1",4);
    memset(db->k+db->nk,0,(COUNT(keys)-db->nk)*sizeof(Key));
    size_t bytes=offsetof(Registry,v)+db->nv*sizeof(Value);
    return save_database(SF_REGISTRY_DB,db,bytes)?0xc0000185:SUCCESS;
}
static u32 save_registry(void) {
    if (!external_root) return SUCCESS;
    size_t bytes=offsetof(Registry,v)+value_count*sizeof(Value);
    Registry *db=kmalloc(bytes);
    if (!db) return NO_MEMORY;
    db->nk=key_count; db->nv=value_count;
    memcpy(db->k,keys,key_count*sizeof(Key));
    memcpy(db->v,values,value_count*sizeof(Value));
    u32 rc=store_registry(db);
    kfree(db);
    return rc;
}
static u32 remove_key(int index,unsigned op) {
    if (!permitted(REGISTRY_WRITE) || index<6) return DENIED;
    if (op==SF_DELETE_KEY) for (unsigned i=index+1;i<key_count;i++)
        if (keys[i].parent==index) return DENIED;
    /* Parents always precede children. Repack a candidate database first,
     * then publish the new indexes and values together after the disk write. */
    Registry *db=kmalloc(sizeof(*db));
    if (!db) return NO_MEMORY;
    int map[COUNT(keys)]={0};
    db->k[0]=keys[0]; db->nk=1; db->nv=0;
    for (unsigned i=1;i<key_count;i++) {
        int parent=keys[i].parent;
        if (((int)i==index && op!=SF_CLEAR_TREE) || parent==index || (parent && !map[parent])) continue;
        map[i]=db->nk;
        db->k[db->nk]=keys[i];
        db->k[db->nk++].parent=map[parent];
    }
    for (unsigned i=0;i<value_count;i++) {
        int k=values[i].key;
        if (k==index || !map[k]) continue;
        db->v[db->nv]=values[i];
        db->v[db->nv++].key=map[k];
    }
    u32 rc=store_registry(db);
    if (!rc) {
        for (unsigned i=1;i<key_count;i++) if (map[i]) key_ids[map[i]]=key_ids[i];
        key_count=db->nk; value_count=db->nv;
        memcpy(keys,db->k,key_count*sizeof(Key));
        memcpy(values,db->v,value_count*sizeof(Value));
    }
    kfree(db);
    return rc;
}

static u32 key_open(u64 *a, bool create) {
    if (create && !permitted(REGISTRY_WRITE)) return DENIED;
    Attributes attr;
    char path[PATH_MAX];
    if (!copyin(&attr,a[2],sizeof(attr)) || !nt_unicode(attr.name,path,sizeof(path))) return INVALID_PARAMETER;
    int parent = 0;
    if (attr.root) {
        parent=key_index(object(slot(attr.root),KEY_OBJ));
        if (!parent) return INVALID_HANDLE;
    }
    u32 rc=restore_registry();
    if (rc) return rc;
    unsigned count=key_count;
    for (char *p = path; *p;) {
        if (*p == '\\') { p++; continue; }
        char *part = p;
        while (*p && *p != '\\') ++p;
        if (*p) *p++ = 0;
        unsigned k = 1;
        while (k < count && (keys[k].parent != parent || !iequal(keys[k].name,part))) k++;
        if (k == count) {
            if (!create || !parent) return NOT_FOUND;
            if (k == COUNT(keys)) return NO_MEMORY;
            keys[k]=(Key){0};
            if (!strcopy(keys[k].name,sizeof(keys[k].name),part)) return NO_MEMORY;
            keys[k].parent = parent;
            count++;
        }
        parent = k;
    }
    if (!parent) return NOT_FOUND;
    u32 disposition = count!=key_count ? 1 : 2;
    if (create && a[6] && !copyout(a[6],&disposition,4)) return FAULT;
    if (count!=key_count) {
        unsigned previous=key_count;
        if (count-previous>0x7fffffffu-last_key_id) return NO_MEMORY;
        key_count=count;
        rc=save_registry();
        if (rc) { key_count=previous; return rc; }
        for (unsigned i=previous;i<count;i++) key_ids[i]=++last_key_id;
    }
    return publish(install(KEY_OBJ,key_ids[parent]),a[0]);
}
static u32 key_value(u64 *a, bool set) {
    if (set && !permitted(REGISTRY_WRITE)) return DENIED;
    int key=key_index(object(slot(a[0]),KEY_OBJ));
    if (!key) return INVALID_HANDLE;
    char name[64];
    if (!nt_unicode(a[1],name,sizeof(name))) return INVALID_PARAMETER;
    unsigned i = 0;
    while (i < value_count && (values[i].key != key || !iequal(values[i].name,name))) ++i;
    if (set) {
        if (i == COUNT(values) || (u32)a[5] > 256) return NO_MEMORY;
        Value v = {.key=key, .type=a[3], .len=a[5]};
        strcopy(v.name,sizeof(v.name),name);
        if (!copyin(v.bytes,a[4],v.len)) return FAULT;
        Value previous=values[i];
        unsigned count=value_count;
        values[i] = v;
        if (i == value_count) ++value_count;
        u32 rc=save_registry();
        if (rc) { values[i]=previous; value_count=count; }
        return rc;
    }
    if (i == value_count) return NOT_FOUND;
    if ((u32)a[2] != 2) return UNSUPPORTED;
    Value *v = &values[i];
    u32 len = 12 + v->len, header[3] = {0,v->type,v->len};
    if (!copyout(a[5],&len,4)) return FAULT;
    if ((u32)a[4] < len) return BUFFER_SMALL;
    return copyout(a[3],header,12) && copyout(a[3]+12,v->bytes,v->len) ? SUCCESS : FAULT;
}
static u32 pipe_service(u64 *a) {
    if (!a[0]) return pipe_create(a[1],0)?NO_MEMORY:SUCCESS;
    Object *o=object(slot(a[0]),PIPE_OBJ);
    if (!o || (o->flags&1)) return INVALID_HANDLE;
    Pipe *p=o->pipe;
    unsigned n=MIN((u32)a[2],p->used);
    if (!copyout(a[3],&p->used,4) || (n && !vm_check(current->vm,a[1],n,RW))) return FAULT;
    for (unsigned i=0;i<n;i++) ((u8 *)a[1])[i]=p->data[(p->head+i)%sizeof(p->data)];
    return SUCCESS;
}
static u32 spawn(u64 *a) {
    SfSpawnInfo req;
    char buf[PATH_MAX],path[PATH_MAX],cwd[PATH_MAX];
    if (!copyin(&req,a[0],sizeof(req)) || !vm_check(current->vm,a[1],24,RW)) return FAULT;
    if (!userstr(buf,sizeof(buf),req.path) || win_path(buf,path)) return NOT_FOUND;
    if (req.cwd) {
        if (!userstr(buf,sizeof(buf),req.cwd) || win_path(buf,cwd)) return NOT_FOUND;
        Node *dir=lookup(cwd,false);
        if (!dir || dir->kind!=DIRECTORY) return NOT_FOUND;
        if (!node_access(dir,1)) return DENIED;
    } else strcopy(cwd,sizeof(cwd),current->cwd);
    if (req.flags&~(SF_SPAWN_SUSPENDED|SF_SPAWN_DETACHED|SF_SPAWN_EXPLICIT_STDIO)) return INVALID_PARAMETER;
    NtSpawn opts={.stdio={-1,-1,-1},.suspended=req.flags&SF_SPAWN_SUSPENDED,
                  .detached=req.flags&SF_SPAWN_DETACHED,.inherit=req.inherit,
                  .explicit_stdio=req.flags&SF_SPAWN_EXPLICIT_STDIO,.console=tty_session(current)};
    for (int i=0;i<3;i++) if (req.stdio[i]) {
        int fd=slot(req.stdio[i]);
        if (!object(fd,FILE_OBJ) && !object(fd,PIPE_OBJ)) return INVALID_HANDLE;
        opts.stdio[i]=fd;
    }
    Args *args=kmalloc(sizeof(*args));
    if (!args) return NO_MEMORY;
    args->argc=copy_strings(req.argv,args->argv); args->envc=copy_strings(req.env,args->env);
    if (args->argc<=0 || args->envc<0) { kfree(args); return INVALID_PARAMETER; }
    int proc=install(PROCESS_OBJ,0),thread=install(THREAD_OBJ,0);
    int id=proc<0 || thread<0?-E_NOMEM:nt_spawn(path,cwd,args,&opts);
    kfree(args);
    if (id<0) {
        close_fd(proc); close_fd(thread);
        return id==-E_NOENT?NOT_FOUND:id==-E_NOMEM?NO_MEMORY:id==-E_NOEXEC?0xc000007b:DENIED;
    }
    object(proc,PROCESS_OBJ)->id=object(thread,THREAD_OBJ)->id=id;
    current->files->access[proc]=PROCESS_ALL;
    u64 result[]={handle(proc),handle(thread),((u64)id<<32)|id};
    return copyout(a[1],result,sizeof(result))?SUCCESS:FAULT;
}
static u32 create_thread(u64 *a) {
    if (a[3] != UINT64_MAX || (u32)a[6]>1) return INVALID_PARAMETER;
    if (!vm_check(current->vm,a[0],8,RW)) return FAULT;
    int index = install(THREAD_OBJ,0);
    if (index < 0) return NO_MEMORY;
    int tid = nt_thread(a[4],a[5],current->vm->thread_start);
    if (tid < 0) { close_fd(index); return INVALID_PARAMETER; }
    object(index,THREAD_OBJ)->id = tid;
    task_find(tid)->suspended=(u32)a[6];
    return publish(index,a[0]);
}
/* Only a stopped peer in this address space has a stable user context. */
static u32 thread_control(u32 nr,u64 *a) {
    Object *o=object(slot(a[0]),THREAD_OBJ);
    Task *t=o?task_find(o->id):NULL;
    if (!t || t==current || !t->vm) return INVALID_HANDLE;
    if (t->vm!=current->vm && !(t->nt_child && t->ppid==current->pid &&
        (nr==NtResumeThread || nr==NtSuspendThread))) return INVALID_HANDLE;
    if (nr==NtSuspendThread || nr==NtResumeThread) {
        if (nr==NtSuspendThread && t->suspended>=127) return INVALID_PARAMETER;
        if (a[1] && !copyout(a[1],&t->suspended,4)) return FAULT;
        if (nr==NtSuspendThread) t->suspended++;
        else if (t->suspended) t->suspended--;
        return SUCCESS;
    }
    if (!t->suspended || t->state!=READY) return DENIED;
    /* AMD64 CONTEXT through FltSave. The kernel owns segment selectors. */
    struct { u64 home[6]; u32 flags,mxcsr; u16 cs,ds,es,fs,gs,ss; u32 eflags;
             u64 dr[6],gpr[16],ip; u8 fx[512]; } c;
    _Static_assert(offsetof(typeof(c),fx)==256,"AMD64 CONTEXT");
    if (!copyin(&c,a[1],sizeof(c))) return FAULT;
    if ((c.flags&0xffff0000)!=0x100000 || (c.flags&0xffff)>15) return UNSUPPORTED;
    Frame *f=&t->frame;
    u64 *regs[]={&f->rax,&f->rcx,&f->rdx,&f->rbx,&f->rsp,&f->rbp,&f->rsi,&f->rdi,
                 &f->r8,&f->r9,&f->r10,&f->r11,&f->r12,&f->r13,&f->r14,&f->r15};
    bool set=nr==NtSetContextThread;
    if (c.flags&1) {
        if (set) {
            if (c.ip>=USER_TOP || c.gpr[4]>=USER_TOP) return INVALID_PARAMETER;
            f->rip=c.ip; f->flags=(c.eflags&0xcd5)|0x202;
        } else { c.ip=f->rip; c.eflags=f->flags; c.cs=f->cs; c.ss=f->ss; }
    }
    if ((c.flags&4) && !set) c.ds=c.es=c.fs=c.gs=0;
    for (unsigned i=0;i<16;i++) if (c.flags & (i==4?1:2)) {
        if (set) *regs[i]=c.gpr[i]; else c.gpr[i]=*regs[i];
    }
    if (c.flags&8) {
        if (set) {
            memcpy(t->fp,c.fx,512); *(u32 *)(t->fp+24)=c.mxcsr&0xffbf;
        } else { memcpy(c.fx,t->fp,512); c.mxcsr=*(u32 *)(t->fp+24); }
    }
    return set || copyout(a[1],&c,sizeof(c))?SUCCESS:FAULT;
}
/* A wait-all consumes auto-reset events and semaphore counts only after
 * checking the entire set in one kernel entry. No syscall is preempted. */
static u32 wait_set(u64 *handles,unsigned n,bool all,u64 deadline) {
    Object *items[MAX_FD];
    int selected=-1;
    bool ready=true;
    for (unsigned i=0;i<n;i++) {
        int fd=slot(handles[i]);
        Object *o=fd<0?NULL:current->files->slot[fd];
        if (!o) return INVALID_HANDLE;
        u8 console=current->files->console[fd];
        if (console && !(current->files->access[fd]&SYNCHRONIZE)) return DENIED;
        for (unsigned j=0;j<i;j++) if (all && items[j]==o &&
            current->files->console[slot(handles[j])]==console) return INVALID_PARAMETER;
        items[i]=o;
        bool available;
        if (o->type==EVENT_OBJ || o->type==SEMAPHORE_OBJ) available=o->pos!=0;
        else if (o->type==THREAD_OBJ || o->type==PROCESS_OBJ) {
            if (o->type==PROCESS_OBJ && !(current->files->access[fd]&SYNCHRONIZE)) return DENIED;
            Task *t=o->type==PROCESS_OBJ?process_find(o->id):task_find(o->id);
            available=!t || t->state==ZOMBIE;
        } else if (o->type==MUTEX_OBJ) available=!o->mutex.owner || o->mutex.owner==current->tid;
        else if (o->type==FILE_OBJ) available=console!=WIN_CONSOLE_INPUT || (tty_events(o)&1);
        else return INVALID_HANDLE;
        if (available && selected<0) selected=i;
        if (!available) ready=false;
    }
    if (selected>=0 && (!all || ready)) {
        current->io_deadline=0;
        for (unsigned i=0;i<n;i++) if (all || (int)i==selected) {
            Object *o=items[i];
            if (o->type==SEMAPHORE_OBJ || (o->type==EVENT_OBJ && o->flags)) o->pos--;
            if (o->type==MUTEX_OBJ) mutex_acquire(o,0);
        }
        return all?0:(u32)selected;
    }
    if (!current->io_deadline) current->io_deadline=deadline;
    if (current->io_deadline && current->io_deadline<=ticks) { current->io_deadline=0; return TIMEOUT; }
    return io_wait(0);
}
static u32 wait(u64 *a,u32 nr) {
    bool delay=nr==NtDelayExecution,many=nr==NtWaitForMultipleObjects;
    u64 deadline = 0, ptr = a[delay ? 1 : many ? 4 : 2];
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
    if (many) {
        u64 handles[MAX_FD]; unsigned n=a[0];
        if (!n || n>MAX_FD || (u32)a[2]>1) return INVALID_PARAMETER;
        if (!copyin(handles,a[1],8*n)) return FAULT;
        return wait_set(handles,n,!(u32)a[2],deadline);
    }
    Object *o = object(slot(a[0]),MUTEX_OBJ);
    if (o) return mutex_acquire(o,deadline);
    o = object(slot(a[0]),THREAD_OBJ);
    if (!o) return wait_set(a,1,false,deadline);
    return wait_thread(o->id,deadline);
}
/* Sections and synchronization objects share one namespace. Reserve the
 * handle before initializing a new object. No other thread runs until return. */
static u32 named_handle(enum ObjectKind kind,bool create,u64 attrs,u32 access,int *out,bool *found) {
    Attributes attr={0};
    char name[PATH_MAX]={0};
    if (attrs) {
        if (!copyin(&attr,attrs,sizeof(attr)) || (u32)attr.size<sizeof(attr)) return INVALID_PARAMETER;
        if (attr.root || attr.security || attr.qos) return UNSUPPORTED;
        if (attr.name && !nt_unicode(attr.name,name,sizeof(name))) return INVALID_PARAMETER;
    }
    if (!create && !*name) return INVALID_PARAMETER;
    Object *old=*name?named_object(name,attr.flags&64):NULL;
    if (old && old->type!=kind) return TYPE_MISMATCH;
    if (old && create && !(attr.flags&128)) return EXISTS;
    if (!old && !create) return NOT_FOUND;
    int fd=old?share_object(old):install(kind,0);
    if (fd<0) return NO_MEMORY;
    if (!old && *name) {
        Object *o=object(fd,kind);
        size_t n=strlen(name)+1;
        o->nt_name=kmalloc(n);
        if (!o->nt_name) { close_fd(fd); return NO_MEMORY; }
        memcpy(o->nt_name,name,n);
        o->tty=current->tty;
    }
    current->files->handle_flags[fd]=!!(attr.flags&2);
    current->files->access[fd]=access;
    *out=fd; *found=old!=NULL;
    return SUCCESS;
}
static u32 sync_handle(u32 nr,u64 *a) {
    bool create=nr==NtCreateEvent || nr==NtCreateSemaphore || nr==NtCreateMutant;
    enum ObjectKind kind=nr==NtCreateEvent || nr==NtOpenEvent?EVENT_OBJ:
                         nr==NtCreateMutant || nr==NtOpenMutant?MUTEX_OBJ:SEMAPHORE_OBJ;
    if (nr==NtCreateEvent && (u32)a[3]>1) return INVALID_PARAMETER;
    if (nr==NtCreateSemaphore && ((int)a[3]<0 || (int)a[4]<=0 || (int)a[3]>(int)a[4])) return INVALID_PARAMETER;
    int fd; bool old;
    u32 rc=named_handle(kind,create,a[2],a[1],&fd,&old);
    if (rc) return rc;
    if (!old) {
        Object *o=object(fd,kind);
        if (kind==MUTEX_OBJ) {
            if ((u8)a[3]) mutex_acquire(o,0);
        } else {
            o->flags=kind==EVENT_OBJ?(u32)a[3]:(u32)a[4];
            o->pos=kind==EVENT_OBJ?!!(u8)a[4]:(u32)a[3];
        }
    }
    rc=publish(fd,a[0]);
    return !rc && old && create?NAME_EXISTS:rc;
}
static u32 sync_object(u32 nr,u64 *a) {
    bool event=nr==NtSetEvent || nr==NtResetEvent;
    Object *o=object(slot(a[0]),event?EVENT_OBJ:SEMAPHORE_OBJ);
    if (!o) return INVALID_HANDLE;
    u64 old=a[event?1:2];
    if (!event && ((int)a[1]<=0 || o->pos+(u32)a[1]>o->flags)) return INVALID_PARAMETER;
    if (old && !copyout(old,&o->pos,4)) return FAULT;
    o->pos=event?nr==NtSetEvent:o->pos+(u32)a[1];
    return SUCCESS;
}
static u32 handle_flags(u64 *a) {
    int fd=slot(a[0]);
    Files *f=current->files;
    if (fd<0 || !f->slot[fd]) return INVALID_HANDLE;
    u32 mask=a[1],value=f->handle_flags[fd];
    if (mask&~3u) return INVALID_PARAMETER;
    if (a[3] && !copyout(a[3],&value,4)) return FAULT;
    f->handle_flags[fd]=(value&~mask)|(a[2]&mask);
    return SUCCESS;
}
static u32 duplicate(u64 *a) {
    if (a[0]!=UINT64_MAX || a[2]!=UINT64_MAX) return UNSUPPORTED;
    Files *f=current->files;
    u8 flags=(a[5]&2)?1:0;
    if (a[1]==UINT64_MAX || a[1]==UINT64_MAX-1) {
        bool process=a[1]==UINT64_MAX;
        int fd=install(process?PROCESS_OBJ:THREAD_OBJ,process?current->pid:current->tid);
        if (fd>=0) f->handle_flags[fd]=flags;
        if (fd>=0 && process) f->access[fd]=(a[6]&2)?PROCESS_ALL:(u32)a[4];
        return publish(fd,a[3]);
    }
    int src=slot(a[1]);
    if (src<0 || !f->slot[src]) return INVALID_HANDLE;
    if ((a[6]&1) && (f->handle_flags[src]&2)) return DENIED;
    u32 access=f->access[src];
    if (!(a[6]&2) && (f->slot[src]->type==PROCESS_OBJ || f->slot[src]->type==SECTION_OBJ ||
                      (f->slot[src]->type==FILE_OBJ && (f->slot[src]->nt_open || f->console[src])))) {
        u32 request=f->slot[src]->type==FILE_OBJ?file_access(a[4]):(u32)a[4];
        if (request&~access) return DENIED;
        access=request;
    }
    int fd=share_object(f->slot[src]);
    if (fd<0) return NO_MEMORY;
    f->handle_flags[fd]=flags;
    f->console[fd]=f->console[src];
    f->access[fd]=access;
    u32 rc=publish(fd,a[3]);
    if (!rc && (a[6]&1)) close_fd(src);
    return rc;
}
static bool section_write_allowed(Object *file) {
    return !file || !file->node->disk || permitted(DISK_WRITE);
}
static u32 init_section(Object *o,u64 file_handle,u64 size,u32 protect) {
    Object *file=NULL;
    if (file_handle) {
        file=object(slot(file_handle),FILE_OBJ);
        if (!file) return INVALID_HANDLE;
        if (file->node->delete_pending || !*file->node->path || check_sharing(file->node,0,SHARE_ALL,true)) return DELETE_PENDING;
        u32 required=FILE_READ|(protect==PAGE_WRITE?FILE_WRITE:0);
        if (file->nt_open && (current->files->access[slot(file_handle)]&required)!=required) return DENIED;
        if (file->node->kind!=REGULAR && file->node->kind!=TMPFILE) return INVALID_PARAMETER;
        if ((file->flags&3)==1 || (protect==PAGE_WRITE && ((file->flags&3)!=2 || !section_write_allowed(file))))
            return DENIED;
        if (!size) size=file->node->size;
        if (!size) return EMPTY_FILE;
    } else if (!size) return INVALID_PARAMETER;
    if (size>SECTION_LIMIT) return SECTION_TOO_BIG;
    if (file) {
        if (size>file->node->size) {
            if (protect!=PAGE_WRITE) return SECTION_TOO_BIG;
            if (vfs_setattr(file->node,TRUNCATE,size,0)) return DENIED;
        }
        if (size>file->node->size || !node_load(file->node)) return NO_MEMORY;
    } else size=ROUND(size,PAGE);
    o->section=section_create(file,size,protect);
    return o->section?SUCCESS:NO_MEMORY;
}
static u32 section_handle(u64 *a,bool create) {
    u32 access=a[1],protect=a[4];
    if (access&~SECTION_ALL) return DENIED;
    if (!vm_check(current->vm,a[0],8,RW)) return FAULT;
    u64 size=0;
    if (create) {
        if ((u32)a[5]!=SEC_COMMIT) return UNSUPPORTED;
        if (protect!=PAGE_WRITE && protect!=PAGE_READ && protect!=PAGE_COPY) return INVALID_PARAMETER;
        if (a[3] && !copyin(&size,a[3],8)) return FAULT;
    }
    int fd; bool old;
    u32 rc=named_handle(SECTION_OBJ,create,a[2],access,&fd,&old);
    if (rc) return rc;
    Object *o=object(fd,SECTION_OBJ);
    /* OBJ_OPENIF returns the original backing and size. In particular it
     * must not extend a different file supplied with a colliding name. */
    if (!old) rc=init_section(o,a[6],size,protect);
    else if ((access&SECTION_WRITE) && (o->section->protection!=PAGE_WRITE || !section_write_allowed(o->section->file)))
        rc=DENIED;
    if (rc) { close_fd(fd); return rc; }
    rc=publish(fd,a[0]);
    return !rc && old && create?NAME_EXISTS:rc;
}
static u32 query_section(u64 *a) {
    int fd=slot(a[0]);
    Object *o=object(fd,SECTION_OBJ);
    if (!o) return INVALID_HANDLE;
    if (!(current->files->access[fd]&SECTION_QUERY)) return DENIED;
    if ((u32)a[1]==1) return a[3]<64?0xc0000004:0xc0000049; /* not an image */
    if ((u32)a[1]) return UNSUPPORTED;
    SharedSection *s=o->section;
    u64 info[]={0,s->file?SEC_FILE:SEC_COMMIT,s->size},len=sizeof(info);
    if (a[3]<len) return 0xc0000004;
    if (a[4] && !copyout(a[4],&len,8)) return FAULT;
    return copyout(a[2],info,len)?SUCCESS:FAULT;
}
static u32 map_section(u64 h,u64 base_ptr,u64 base,u64 offset,u64 size_ptr,u64 size,u32 protect) {
    int fd=slot(h);
    Object *o=object(fd,SECTION_OBJ);
    if (!o) return INVALID_HANDLE;
    SharedSection *s=o->section;
    if ((offset|base)&(VIEW_ALIGN-1)) return MAPPED_ALIGNMENT;
    if (offset>=s->size || size>s->size-offset) return INVALID_VIEW_SIZE;
    if (protect!=PAGE_READ && protect!=PAGE_WRITE && protect!=PAGE_COPY && protect!=PAGE_NONE) return INVALID_PARAMETER;
    u32 required=protect==PAGE_WRITE?SECTION_WRITE:SECTION_READ;
    if (!(current->files->access[fd]&required)) return DENIED;
    if (protect==PAGE_WRITE && (s->protection!=PAGE_WRITE || !section_write_allowed(s->file))) return DENIED;
    if (!size) size=s->size-offset;
    size=ROUND(size,PAGE);
    Vm *vm=current->vm;
    if (!vm_check(vm,base_ptr,8,RW) || (size_ptr && !vm_check(vm,size_ptr,8,RW))) return FAULT;
    bool automatic=!base;
    if (automatic) base=next_address(vm,size);
    else if (base<USER_MIN || base>=USER_TOP || size>USER_TOP-base || vm_free_end(vm,base)<base+size)
        return ADDRESS_CONFLICT;
    unsigned i=0;
    while (i<COUNT(vm->regions) && vm->regions[i].base) ++i;
    u64 flags=protect==PAGE_COPY?NX|WRITE_COPY:vm_permissions(protect);
    if (i==COUNT(vm->regions) || !vm_map_pages(vm,base,s->pages+offset/PAGE,size/PAGE,flags|SHARED)) return NO_MEMORY;
    if (!copyout(base_ptr,&base,8) || (size_ptr && !copyout(size_ptr,&size,8))) {
        vm_unmap(vm,base,size); return FAULT;
    }
    o->refs++;
    vm->regions[i]=(VmRegion){.base=base,.size=size,.offset=offset,.section=o,.protection=protect};
    if (automatic) vm->next=base+ROUND(size,65536ull);
    return SUCCESS;
}
static u32 map_view(u64 *a) {
    if (a[1]!=UINT64_MAX) return INVALID_HANDLE;
    if (a[3] || a[4] || (u32)a[8]) return UNSUPPORTED;
    if ((u32)a[7]!=1 && (u32)a[7]!=2) return INVALID_PARAMETER;
    u64 base,offset=0,size;
    if (!copyin(&base,a[2],8) || !copyin(&size,a[6],8) || (a[5] && !copyin(&offset,a[5],8))) return FAULT;
    return map_section(a[0],a[2],base,offset,a[6],size,a[9]);
}
/* Older SF runtime DLLs use this combined create/map entry point. */
static u32 section(u64 *a) {
    u32 mode=a[4];
    if (a[0]) {
        if (mode!=SECTION_READ && mode!=SECTION_WRITE && mode!=6 && mode!=SECTION_ALL) return INVALID_PARAMETER;
        return map_section(a[0],a[3],0,a[1],0,a[2],mode&SECTION_WRITE?PAGE_WRITE:PAGE_READ);
    }
    if (!a[1]) return INVALID_HANDLE;
    if (mode!=PAGE_READ && mode!=PAGE_WRITE) return INVALID_PARAMETER;
    if (!vm_check(current->vm,a[3],8,RW)) return FAULT;
    int fd=install(SECTION_OBJ,0);
    if (fd<0) return NO_MEMORY;
    u32 rc=init_section(object(fd,SECTION_OBJ),a[1],a[2],mode);
    if (rc) { close_fd(fd); return rc; }
    current->files->handle_flags[fd]=!!a[5];
    current->files->access[fd]=SECTION_QUERY|SECTION_READ|(mode==PAGE_WRITE?SECTION_WRITE:0);
    return publish(fd,a[3]);
}
static u32 write_view(Task *owner,VmRegion *r,u64 begin,u64 end) {
    if (r->protection!=PAGE_WRITE) return SUCCESS;
    int rc=section_flush(owner,r->section->section,r->offset+begin,r->offset+end);
    return !rc?SUCCESS:rc==-E_ACCES?DENIED:0xc0000185; /* STATUS_IO_DEVICE_ERROR */
}
/* A service timeout may release a different process's address space. Its
 * writeback uses the owner's policy and kernel addresses exclusively. */
void nt_flush_views(Task *owner) {
    for (unsigned i=0;i<COUNT(owner->vm->regions);i++) {
        VmRegion *r=&owner->vm->regions[i];
        if (r->section && write_view(owner,r,0,r->size)) {
            logstr("[section] writeback failed pid="); number(owner->pid); putc('\n');
        }
    }
}
static u32 unmap_section(u64 *a) {
    if (a[0]!=UINT64_MAX) return INVALID_HANDLE;
    VmRegion *r=region_at(current->vm,a[1]);
    if (!r || !r->section) return NOT_MAPPED;
    u32 rc=write_view(current,r,0,r->size);
    if (rc) return rc;
    vm_unmap(current->vm,r->base,r->size);
    object_put(r->section);
    *r=(VmRegion){0};
    return SUCCESS;
}
static u32 flush_section(u64 address,u64 bytes,u64 *flushed) {
    VmRegion *r=region_at(current->vm,address);
    if (!r || !r->section) return NOT_MAPPED;
    u64 delta=address-r->base;
    if (bytes>r->size-delta) return INVALID_PARAMETER;
    u64 begin=FLOOR(delta);
    u64 end=bytes?ROUND(delta+bytes,PAGE):r->size;
    if (flushed) *flushed=end-begin;
    return write_view(current,r,begin,end);
}
static u32 flush_memory(u64 *a) {
    if (a[0]!=UINT64_MAX) return INVALID_HANDLE;
    u64 address,size,flushed=0;
    if (!copyin(&address,a[1],8) || !copyin(&size,a[2],8) || !vm_check(current->vm,a[1],8,RW) ||
        !vm_check(current->vm,a[2],8,RW) || !vm_check(current->vm,a[3],sizeof(IoStatus),RW)) return FAULT;
    u32 rc=flush_section(address,size,&flushed);
    IoStatus io={rc,rc?0:flushed};
    address=FLOOR(address);
    if (!rc && (!copyout(a[1],&address,8) || !copyout(a[2],&flushed,8))) return FAULT;
    return copyout(a[3],&io,sizeof(io))?rc:FAULT;
}
typedef struct { u64 key,ptr,bytes; } Packet;
typedef struct { unsigned first,count; Packet data[64]; } Port;
typedef struct { u64 timeout; u32 count,exclusive; u64 handle; u32 events,status; } PollInfo;
typedef struct { u64 iosb,context,output,serial; int pid; bool cancelled; PollInfo request; } Watch;
/* AFD_POLL keeps the IOSB and output buffer live until IOCP dequeue. Recheck
 * the mapping and socket identity on completion, including after close/reuse. */
static u32 afd_poll(Object *afd,u64 *a) {
    PollInfo info;
    if ((u32)a[5]!=0x12024 || a[1] || a[2] || !afd->completion) return UNSUPPORTED;
    if ((u32)a[7]<sizeof(info) || (u32)a[9]<sizeof(info) || !copyin(&info,a[6],sizeof(info)) ||
        info.count!=1 || !vm_check(current->vm,a[8],sizeof(info),RW)) return INVALID_PARAMETER;
    Object *sock=object(slot(info.handle),SOCK_OBJ);
    if (!sock) return INVALID_HANDLE;
    if (!afd->private) afd->private=kmalloc(MAX_FD*sizeof(Watch));
    Watch *list=afd->private;
    if (!list) return NO_MEMORY;
    for (unsigned i=0;i<MAX_FD;i++) if (!list[i].iosb) {
        IoStatus pending={0x103,0};
        if (!copyout(a[4],&pending,sizeof(pending))) return FAULT;
        list[i]=(Watch){a[4],a[3],a[8],sock->pos,current->pid,false,info};
        return 0x103;
    }
    return NO_MEMORY;
}
static u32 cancel_io(u64 *a) {
    Object *afd=object(slot(a[0]),AFD_OBJ);
    if (afd && afd->private) for (Watch *w=afd->private;w<(Watch *)afd->private+MAX_FD;w++) {
        if (!w->iosb || w->pid!=current->pid || (a[1] && w->iosb!=a[1])) continue;
        IoStatus result={0,0};
        if (!copyout(a[2],&result,sizeof(result))) return FAULT;
        w->cancelled=true; return SUCCESS;
    }
    return 0xc0000225;
}
static u32 poll_port(Object *port,u64 out) {
    for (int i=0;i<MAX_FD;i++) {
        Object *afd=object(i,AFD_OBJ);
        if (!afd || afd->completion!=port || !afd->private) continue;
        for (Watch *w=afd->private;w<(Watch *)afd->private+MAX_FD;w++) {
            if (!w->iosb || w->pid!=current->pid) continue;
            PollInfo info=w->request;
            Object *s=object(slot(info.handle),SOCK_OBJ);
            unsigned events=32; /* local close */
            if (s && s->pos==w->serial) {
                unsigned revents=socket_events(s);
                events=((revents&1?129:0)|(revents&4?4:0)|(revents&8?272:0)|(revents&16?8:0))&info.events;
                if (!events && !w->cancelled) continue;
            }
            info.events=w->cancelled?0:events; info.status=0;
            IoStatus iosb={w->cancelled?CANCELLED:0,w->cancelled?0:sizeof(info)};
            Packet pkt={afd->pos,w->context,iosb.info};
            if (!copyout(out,&pkt,sizeof(pkt))) return FAULT;
            bool ok=copyout(w->output,&info,sizeof(info)) && copyout(w->iosb,&iosb,sizeof(iosb));
            w->iosb=0; return ok?SUCCESS:FAULT;
        }
    }
    return TIMEOUT;
}
static u32 port(u64 *a) {
    if (!a[0]) {
        int fd=install(PORT_OBJ,0);
        if (fd<0) return NO_MEMORY;
        if (!(object(fd,PORT_OBJ)->private=kmalloc(sizeof(Port)))) { close_fd(fd); return NO_MEMORY; }
        return publish(fd,a[1]);
    }
    Object *o=object(slot(a[0]),PORT_OBJ);
    if (!o) return INVALID_HANDLE;
    Port *p=o->private;
    if (a[2]==2) {
        Object *afd=object(slot(a[1]),AFD_OBJ);
        if (!afd || afd->completion) return INVALID_PARAMETER;
        afd->completion=o; o->refs++; afd->pos=a[3]; return SUCCESS;
    }
    if (a[2]) {
        if (p->count==COUNT(p->data)) return NO_MEMORY;
        if (!copyin(&p->data[(p->first+p->count)%COUNT(p->data)],a[1],sizeof(Packet))) return FAULT;
        p->count++;
    } else {
        if (!p->count) return poll_port(o,a[1]);
        if (!copyout(a[1],&p->data[p->first],sizeof(Packet))) return FAULT;
        p->first=(p->first+1)%COUNT(p->data); p->count--;
    }
    return SUCCESS;
}
static u32 address_wait(u64 *a) {
    if (a[0]) { futex_wake(a[1],a[0]==1?1:MAX_FD); return SUCCESS; }
    u64 values[2],data=0;
    if (!copyin(values,a[2],sizeof(values)) || (values[1]!=1 && values[1]!=2 && values[1]!=4 && values[1]!=8)) return INVALID_PARAMETER;
    if (!copyin(&data,a[1],values[1])) return FAULT;
    if (data!=values[0]) return SUCCESS;
    if (!(u32)a[3]) return TIMEOUT;
    current->wait_key=a[1]; current->state=FUTEX;
    current->wake_at=(u32)a[3]==UINT32_MAX?0:ticks+((u64)(u32)a[3]*HZ+999)/1000;
    return SUCCESS;
}
static bool can_terminate(Task *);
/* Enumerate by immutable identity. A table slot may have been reused while
 * the caller was running its callback. Only local HWNDs expose a file slot. */
static int window_lookup(u64 id,u64 out,unsigned op) {
    SfWindowId result={0};
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (!t || !can_terminate(t)) continue;
        for (unsigned j=0;j<MAX_FD;j++) {
            Object *o=t->files->slot[j];
            if (!o || o->type!=WINDOW_OBJ) continue;
            Window *w=o->window;
            if (!w || w->pid!=(unsigned)t->pid) continue;
            if (op==SF_WINDOW_NEXT) {
                if (w->identity<=id || (result.serial && result.serial<=w->identity)) continue;
            } else if (id!=w->identity) continue;
            if (op==SF_WINDOW_CLOSE) {
                if (w->queued==COUNT(w->messages)) return 0;
                w->messages[(w->first+w->queued++)%COUNT(w->messages)]=(SfMessage){w->serial,0x10,0,0};
                return 1;
            }
            result=(SfWindowId){w->identity,w->pid,w->tid,t->pid==current->pid?handle(j):0};
        }
    }
    return result.serial && copyout(out,&result,sizeof(result));
}
static u32 window_service(u32 nr, u64 *a) {
    static u32 identity;
    if (nr==SfWindowMessage && a[2]>=SF_WINDOW_NEXT && a[2]<=SF_WINDOW_CLOSE)
        return window_lookup(a[0],a[1],a[2]);
    if (nr == NtUserCreateWindowEx) {
        Window *win = kmalloc(sizeof(*win));
        if (!win) return 0;
        win->tty=current->tty;
        win->pid=current->pid; win->tid=current->tid;
        if (!++identity) ++identity;
        win->identity=identity;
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
    if (!o) return nr==SfWindowPixels?INVALID_HANDLE:0;
    Window *win = o->window;
    if (nr==SfWindowControl) {
        if (!display_widgets(win->tty)) return 0;
        SfControl c;
        if (!copyin(&c,a[2],sizeof(c)) || !c.token) return 0;
        unsigned index=(c.token-1)%SF_CONTROL_COUNT;
        if (a[1]==SF_CONTROL_SET) {
            if (c.kind<SF_BUTTON || c.kind>SF_TRACKBAR || c.text[SF_CONTROL_TEXT-1]) return 0;
            if (!win->children) win->children=kmalloc(SF_CONTROL_COUNT*sizeof(c));
            if (!win->children) return 0;
            if ((c.kind==SF_DIALOG || c.kind==SF_FILE) && a[3]) {
                Object *owner=object(slot(a[3]),WINDOW_OBJ);
                if (owner && owner->window->tty==win->tty) win->owner=owner->window->serial;
            }
            if (win->children[index].token!=c.token || win->children[index].kind!=c.kind) {
                kfree(win->items[index]); win->items[index]=NULL;
            }
            win->children[index]=c;
        } else {
            if (!win->children || win->children[index].token!=c.token) return 0;
            if (a[1]==SF_CONTROL_GET) return copyout(a[2],win->children+index,sizeof(c));
            SfItems *items=NULL;
            if (a[1]==SF_CONTROL_ITEMS) {
                unsigned count,kind=win->children[index].kind;
                if ((kind!=SF_LISTVIEW && kind!=SF_MENU && kind!=SF_TAB) || !copyin(&count,a[3],sizeof(count)) || count>SF_ROWS) return 0;
                size_t bytes=offsetof(SfItems,rows)+count*sizeof(SfRow);
                items=kmalloc(bytes);
                if (!items) return 0;
                if (!copyin(items,a[3],bytes) || items->count!=count || items->columns>SF_COLS) {
                    kfree(items); return 0;
                }
                for (unsigned j=0;j<SF_COLS;j++) {
                    items->titles[j][63]=0;
                    for (unsigned i=0;i<count;i++) items->rows[i].text[j][127]=0;
                }
                win->children[index].checked=c.checked;
            } else if (a[1]==SF_CONTROL_REMOVE) win->children[index]=(SfControl){0};
            else return 0;
            kfree(win->items[index]); win->items[index]=items;
        }
        if (!++win->controls) ++win->controls;
        if (win->visible) display_input(win->tty,(SfInput){.type=SF_WINDOWS});
        return 1;
    }
    if (nr==SfWindowMessage) {
        if (!win->queued) return display_active(win->tty)?0:UINT32_MAX;
        SfMessage *message=&win->messages[win->first];
        if (!copyout(a[1],message,sizeof(*message))) return 0;
        if (a[2]) {
            if (message->msg==5) { /* WM_SIZE */
                win->client_w=message->param&65535; win->client_h=message->param>>16;
            }
            win->first=(win->first+1)%COUNT(win->messages); win->queued--;
        }
        return 1;
    }
    if (nr == NtUserDestroyWindow) return close_fd(fd) == 0;
    if (nr == NtUserShowWindow) return paint_window(win,(u32)a[1] != 0);
    if (nr==SfWindowPixels) {
        /* Keep the old surface available until the new client area is painted. */
        if (!win->visible || !display_active(win->tty)) return UNSUPPORTED;
        if (a[1]<160 || a[1]>SF_MAX_WIDTH || a[2]<120-SF_TITLE_HEIGHT || a[2]>SF_MAX_HEIGHT-SF_TITLE_HEIGHT ||
            a[4]>1) return INVALID_PARAMETER;
        bool resize=a[1]!=win->w || a[2]+SF_TITLE_HEIGHT!=win->h;
        if (resize && (a[1]!=win->client_w || a[2]!=win->client_h)) return INVALID_PARAMETER;
        size_t bytes=a[1]*a[2]*4;
        if (!vm_check(current->vm,a[3],bytes,0)) return FAULT;
        if (!win->pixels || resize) {
            u32 *pixels=kmalloc(bytes);
            if (!pixels) return NO_MEMORY;
            kfree(win->pixels); win->pixels=pixels;
            win->w=a[1]; win->h=a[2]+SF_TITLE_HEIGHT;
        }
        const u32 *data=(const u32 *)a[3];
        for (unsigned y=0;y<a[2];y++) {
            const u32 *row=data+(a[4]?a[2]-1-y:y)*win->w;
            for (unsigned x=0;x<win->w;x++) win->pixels[y*win->w+x]=row[x]&0xffffff;
        }
        if (!++win->revision) win->revision=1;
        display_input(win->tty,(SfInput){.type=SF_WINDOWS});
        return SUCCESS;
    }
    unsigned n = (u32)a[2];
    if (n >= sizeof(win->message) || !copyin(win->message,a[1],n)) return 0;
    win->message[n] = 0;
    kfree(win->pixels); win->pixels=NULL; win->revision=0;
    return win->visible && paint_window(win,true) ? 16 : 0;
}
/* One immutable set of entries per snapshot, with independent enumeration
 * cursors. Group by PID even if the original thread has already exited. */
typedef struct {
    unsigned processes,threads,process_pos,thread_pos;
    SfProcessEntry process[MAX_TASK];
    SfThreadEntry thread[MAX_TASK];
} Snapshot;
static unsigned handle_count(const Files *files) {
    unsigned n=0;
    for (unsigned i=0;i<MAX_FD;i++) if (files->slot[i]) n++;
    return n;
}
static void collect_tasks(Snapshot *s,SfStatsInfo *info) {
    int pids[MAX_TASK];
    unsigned processes=0,threads=0;
    for (unsigned i=0;i<MAX_TASK;i++) {
        Task *t=task_at(i);
        if (!t) continue;
        unsigned j=0;
        while (j<processes && pids[j]!=t->pid) j++;
        if (j==processes) {
            pids[processes++]=t->pid;
            if (info) info->handles+=handle_count(t->files);
            if (s) {
                SfProcessEntry *p=&s->process[j];
                p->pid=t->pid; p->parent=t->ppid;
                const char *base=t->name;
                for (const char *c=base;*c;c++) if (*c=='/') base=c+1;
                strcopy(p->name,sizeof(p->name),base);
            }
        }
        if (s) {
            s->process[j].threads++;
            s->thread[threads]=(SfThreadEntry){t->tid,t->pid};
        }
        threads++;
    }
    if (s) { s->processes=processes; s->threads=threads; }
    if (info) { info->processes=processes; info->threads=threads; }
}
static u32 snapshot(u64 *a) {
    if (a[0]==SF_SNAP_CREATE) {
        u32 flags=a[1];
        if (!(flags&6) || (flags&~0x80000006u)) return UNSUPPORTED;
        int fd=install(SNAPSHOT_OBJ,0);
        if (fd<0) return NO_MEMORY;
        Snapshot *s=kmalloc(sizeof(*s));
        if (!s) { close_fd(fd); return NO_MEMORY; }
        object(fd,SNAPSHOT_OBJ)->private=s;
        collect_tasks(s,NULL);
        if (!(flags&2)) s->processes=0;
        if (!(flags&4)) s->threads=0;
        current->files->handle_flags[fd]=flags>>31;
        return publish(fd,a[2]);
    }
    Object *o=object(slot(a[1]),SNAPSHOT_OBJ);
    if (!o) return INVALID_HANDLE;
    Snapshot *s=o->private;
    if (a[0]==SF_PROCESS_FIRST || a[0]==SF_PROCESS_NEXT) {
        if (a[0]==SF_PROCESS_FIRST) s->process_pos=0;
        if (s->process_pos>=s->processes) return 0x8000001a;
        if (!copyout(a[2],&s->process[s->process_pos],sizeof(SfProcessEntry))) return FAULT;
        s->process_pos++;
    } else if (a[0]==SF_THREAD_FIRST || a[0]==SF_THREAD_NEXT) {
        if (a[0]==SF_THREAD_FIRST) s->thread_pos=0;
        if (s->thread_pos>=s->threads) return 0x8000001a;
        if (!copyout(a[2],&s->thread[s->thread_pos],sizeof(SfThreadEntry))) return FAULT;
        s->thread_pos++;
    } else return INVALID_PARAMETER;
    return SUCCESS;
}
static bool can_terminate(Task *t) {
    return t->pid==current->pid || (t->pid>1 && t->abi==WINDOWS && !t->detached_console &&
           t->tty==current->tty && t->cred.uid[1]==current->cred.uid[1] && !(current->denied&~t->denied));
}
static u32 open_process(u64 *a) {
    Attributes attr;
    u64 client[2];
    if (!copyin(&attr,a[2],sizeof(attr)) || !copyin(client,a[3],sizeof(client))) return FAULT;
    if ((u32)attr.size<sizeof(attr) || attr.root || attr.name || client[1] || client[0]>INT32_MAX) return INVALID_PARAMETER;
    if (attr.security || attr.qos) return UNSUPPORTED;
    Task *t=process_find(client[0]);
    if (!t) return INVALID_PARAMETER;
    u32 access=a[1];
    if (t->pid!=current->pid && (access&~(PROCESS_QUERY|PROCESS_LIMITED|SYNCHRONIZE|PROCESS_TERMINATE))) return DENIED;
    if ((access&PROCESS_TERMINATE) && !can_terminate(t)) return DENIED;
    if (access&PROCESS_QUERY) access|=PROCESS_LIMITED;
    int fd=install(PROCESS_OBJ,t->pid);
    if (fd<0) return NO_MEMORY;
    current->files->access[fd]=access;
    current->files->handle_flags[fd]=!!(attr.flags&2);
    return publish(fd,a[0]);
}
static u32 query_process(u64 h,Task **task,Object **obj) {
    if (h==UINT64_MAX) { *task=current; *obj=NULL; return SUCCESS; }
    int fd=slot(h);
    *obj=object(fd,PROCESS_OBJ);
    if (!*obj) return INVALID_HANDLE;
    if (!(current->files->access[fd]&(PROCESS_QUERY|PROCESS_LIMITED))) return DENIED;
    *task=process_find((*obj)->id);
    return SUCCESS;
}
static u32 process_info(u64 *a) {
    Task *t; Object *o;
    u32 rc=query_process(a[0],&t,&o);
    if (rc) return rc;
    u32 cls=a[1],size=0;
    u64 info[6]={0};
    const void *out=info;
    SfVmCounters memory;
    char path[PATH_MAX];
    Vm *vm=t?t->vm:NULL;
    switch (cls) {
    case 0: /* ProcessBasicInformation */
        info[0]=t?0x103:o->flags; info[1]=t && t->pid==current->pid?0x7ff9f000:0;
        info[2]=1; info[3]=8; info[4]=t?t->pid:o->id; info[5]=t?t->ppid:o->parent;
        size=sizeof(info); break;
    case 2: /* ProcessIoCounters */
        if (!vm) return INVALID_HANDLE;
        out=&vm->io; size=sizeof(vm->io); break;
    case 3: /* ProcessVmCounters */
        if (!vm) return INVALID_HANDLE;
        memory=(SfVmCounters){.peak_virtual=vm->peak_mapped*PAGE,.virtual_size=vm->mapped*PAGE,
            .peak_working=vm->peak_mapped*PAGE,.working=vm->mapped*PAGE,.commit=vm->private_pages*PAGE,
            .peak_commit=vm->peak_private*PAGE,.private_bytes=vm->private_pages*PAGE};
        out=&memory; size=(u32)a[3]>=sizeof(memory)?sizeof(memory):offsetof(SfVmCounters,private_bytes); break;
    case 4: /* ProcessTimes */
        if (vm) process_times(vm,info,false);
        else out=o->times;
        size=32; break;
    case 20: info[0]=t?handle_count(t->files):0; size=4; break;
    case 24: info[0]=t?t->tty+1u:o->session; size=4; break;
    case 26: info[0]=vm && vm->pe32?0x7ff9f000:0; size=8; break; /* ProcessWow64Information */
    case 0x5346: /* SF DOS image path in UTF-8 */
        if (!t || !dos_path(t->name,path)) return NOT_FOUND;
        size=strlen(path)+1; out=path; break;
    default: return UNSUPPORTED;
    }
    if (a[4] && !copyout(a[4],&size,4)) return FAULT;
    if ((u32)a[3]<size) return 0xc0000004;
    return copyout(a[2],out,size)?SUCCESS:FAULT;
}
static u32 process_token(u64 *a) {
    Task *t; Object *o;
    u32 rc=query_process(a[0],&t,&o);
    if (rc) return rc;
    if (!t) return INVALID_HANDLE;
    if ((u32)a[1]!=8) return DENIED; /* TOKEN_QUERY for SF's single account */
    return publish(install(TOKEN_OBJ,t->tty+1),a[2]);
}
static u32 token_info(u64 *a) {
    Object *o=object(slot(a[0]),TOKEN_OBJ);
    if (!o) return INVALID_HANDLE;
    struct { u64 sid; u32 attributes,pad; u8 revision,count,authority[6]; u32 user; } data=
        {a[2]+16,0,0,1,1,{0,0,0,0,0,5},1000};
    u32 value=0,size=4;
    void *out=&value;
    switch ((u32)a[1]) {
    case 1: size=28; out=&data; break; /* TOKEN_USER and S-1-5-1000 */
    case 8: value=1; break; /* TokenPrimary */
    case 12: value=o->id; break;
    case 20: break; /* TokenElevation */
    default: return UNSUPPORTED;
    }
    if (!copyout(a[4],&size,4)) return FAULT;
    if (!a[2] || (u32)a[3]<size) return BUFFER_SMALL;
    return copyout(a[2],out,size)?SUCCESS:FAULT;
}
static u32 dispatch(u32 nr, u64 *a) {
    switch (nr) {
    case SfService: return scm_call(a[0],slot(a[1]),a[2],a[3]);
    case NtCancelIoFileEx: return cancel_io(a);
    case SfEnumKey: {
        int key=key_index(object(slot(a[0]),KEY_OBJ));
        if (!key) return INVALID_HANDLE;
        if (a[3]>=SF_DELETE_KEY && a[3]<=SF_DELETE_TREE) return remove_key(key,a[3]);
        if (a[3]==SF_ENUM_KEY) {
            for (unsigned i=1;i<key_count;i++) if (keys[i].parent==key && !a[1]--)
                return copyout(a[2],keys[i].name,strlen(keys[i].name)+1)?SUCCESS:FAULT;
            return 0x8000001a;
        }
        if (a[3]==SF_DELETE_VALUE) {
            char name[64];
            if (!permitted(REGISTRY_WRITE)) return DENIED;
            if (!userstr(name,sizeof(name),a[2])) return INVALID_PARAMETER;
            for (unsigned i=0;i<value_count;i++) if (values[i].key==key && iequal(values[i].name,name)) {
                Value previous=values[i];
                values[i]=values[--value_count];
                u32 rc=save_registry();
                if (rc) { values[i]=previous; value_count++; }
                return rc;
            }
            return NOT_FOUND;
        }
        if (a[3]!=SF_ENUM_VALUE) return INVALID_PARAMETER;
        for (unsigned i=0;i<value_count;i++) if (values[i].key==key && !a[1]--)
            return copyout(a[2],values[i].name,strlen(values[i].name)+1)?SUCCESS:FAULT;
        return 0x8000001a;
    }
    case SfRandom: return random_bytes(a[0],a[1])<0?0xc0000001:SUCCESS;
    case SfStats: {
        if (a[1]==2) return net_info(a[0])?SUCCESS:NOT_FOUND;
        if (a[1]==3) {
            u64 times[]={idle_time,arch_time()-user_time,user_time};
            return copyout(a[0],times,sizeof(times))?SUCCESS:FAULT;
        }
        if (a[1]==4) {
            u32 mhz=arch_reference_mhz();
            if (!mhz) return UNSUPPORTED;
            return copyout(a[0],&mhz,4)?SUCCESS:FAULT;
        }
        if (a[1]>1) return INVALID_PARAMETER;
        StatFs st={0};
        if (a[1] && volume_stats(&st)) return UNSUPPORTED;
        SfStatsInfo info={.pages=memory_pages(),.free=free_pages(),.ticks=ticks,.disk=st.blocks*st.bsize,
                          .available=st.bavail*st.bsize,.session=current->tty+1,.pid=current->pid};
        if (!a[1]) collect_tasks(NULL,&info);
        return copyout(a[0],&info,sizeof(info))?SUCCESS:FAULT;
    }
    case SfSnapshot: return snapshot(a);
    case NtOpenProcess: return open_process(a);
    case NtOpenProcessToken: return process_token(a);
    case NtQueryInformationToken: return token_info(a);
    case NtQueryInformationProcess: return process_info(a);
    case SfPath: return path_service(a);
    case SfPipe: return pipe_service(a);
    case SfSpawn: return spawn(a);
    case SfHandleFlags: return handle_flags(a);
    case SfExitCode: {
        Task *t; Object *o;
        u32 rc=query_process(a[0],&t,&o);
        if (rc) return rc;
        u32 code=t?0x103:o->flags;
        return copyout(a[1],&code,4)?SUCCESS:FAULT;
    }
    case SfRangeLock: {
        Object *o=object(slot(a[0]),FILE_OBJ);
        if (!o) return INVALID_HANDLE;
        if (a[3]>2) return INVALID_PARAMETER;
        int rc=range_lock(o,a[1],a[2],a[3]);
        return !rc?SUCCESS:rc==-E_AGAIN?0xc0000055:rc==-E_NOENT?0xc000007e:INVALID_PARAMETER;
    }
    case SfDirectory: return directory(a);
    case NtQueryDirectoryFile: return query_directory(a);
    case SfSection: return section(a);
    case SfFlushSection: return flush_section(a[0],a[1],NULL);
    case NtCreateSection: case NtOpenSection: return section_handle(a,nr==NtCreateSection);
    case NtQuerySection: return query_section(a);
    case NtMapViewOfSection: return map_view(a);
    case NtFlushVirtualMemory: return flush_memory(a);
    case NtUnmapViewOfSection: return unmap_section(a);
    case SfPort: return port(a);
    case SfWaitAddress: return address_wait(a);
    case NtSuspendThread: case NtResumeThread: case NtGetContextThread: case NtSetContextThread:
        return thread_control(nr,a);
    case SfProcessTimes: {
        u64 args[]={a[0],4,a[1],32,0};
        return process_info(args);
    }
    case SfConsole: {
        if (a[1]==SF_CONSOLE_ATTACH) return attach_console(a[0],a[2]);
        if (a[1]==SF_CONSOLE_FREE) return free_console(a[2]);
        if (a[1]==SF_CONSOLE_PROCESSES) return console_processes(a[0],a[2]);
        if (a[1]==SF_CONSOLE_HANDLER) {
            if (a[2] && !vm_check(current->vm,a[2],1,REQUIRE_EXEC)) return FAULT;
            current->vm->console_handler=a[2]; return SUCCESS;
        }
        int fd=slot(a[0]);
        Object *o=object(fd,FILE_OBJ);
        if (!o || !current->files->console[fd] || (o->node->kind!=CONSOLE && o->node->kind!=PTS)) return INVALID_HANDLE;
        bool input=current->files->console[fd]==WIN_CONSOLE_INPUT;
        if (input && (a[1]==SF_CONSOLE_CHECK_OUTPUT || a[1]==SF_CONSOLE_SIZE)) return INVALID_HANDLE;
        if (!input && (a[1]==SF_CONSOLE_CHECK_INPUT || a[1]==SF_CONSOLE_FLUSH || a[1]==SF_CONSOLE_PENDING)) return INVALID_HANDLE;
        bool write=a[1]==SF_CONSOLE_CHECK_OUTPUT || a[1]==SF_CONSOLE_FLUSH;
        if (!(current->files->access[fd]&(write?FILE_WRITE:FILE_READ))) return DENIED;
        if (a[1]==SF_CONSOLE_CHECK_OUTPUT || a[1]==SF_CONSOLE_CHECK_INPUT) return SUCCESS;
        if (a[1]==SF_CONSOLE_SIZE || a[1]==SF_CONSOLE_PENDING) {
            int rc=tty_ioctl(fd,a[1]==SF_CONSOLE_SIZE?0x5413:0x541b,a[2]);
            return !rc?SUCCESS:rc==-E_FAULT?FAULT:INVALID_HANDLE;
        }
        if (a[1]==SF_CONSOLE_FLUSH) return tty_ioctl(fd,0x540b,0)?INVALID_HANDLE:SUCCESS;
        if (a[1]!=SF_CONSOLE_GET_MODE && a[1]!=SF_CONSOLE_SET_MODE) return INVALID_PARAMETER;
        bool set=a[1]==SF_CONSOLE_SET_MODE;
        u32 mode=0;
        if (set && !copyin(&mode,a[2],sizeof(mode))) return FAULT;
        int rc=tty_console_mode(o,input,set,&mode);
        if (rc) return rc==-E_INVAL?INVALID_PARAMETER:rc==-E_OPNOTSUPP?UNSUPPORTED:INVALID_HANDLE;
        return set || copyout(a[2],&mode,sizeof(mode))?SUCCESS:FAULT;
    }
    case NtCreateEvent: case NtCreateSemaphore: case NtCreateMutant:
    case NtOpenEvent: case NtOpenSemaphore: case NtOpenMutant: return sync_handle(nr,a);
    case NtSetEvent: case NtResetEvent: case NtReleaseSemaphore: return sync_object(nr,a);
    case NtDuplicateObject: return duplicate(a);
    case NtDeviceIoControlFile: return device_io(a);
    case NtQueryInformationFile: case NtSetInformationFile: return file_info(a,nr==NtSetInformationFile);
    case NtFlushBuffersFile: {
        if (!object(slot(a[0]),FILE_OBJ)) return INVALID_HANDLE;
        IoStatus io={volume_sync(false)?DENIED:SUCCESS,0};
        return copyout(a[1],&io,16)?io.status:FAULT;
    }
    case NtQueryPerformanceCounter: {
        u64 hz=10000000,now=arch_time();
        return copyout(a[0],&now,8) && (!a[1] || copyout(a[1],&hz,8))?SUCCESS:FAULT;
    }
    case NtQuerySystemTime: {
        u64 now=(boot_time+11644473600ull)*10000000ull+arch_time();
        return copyout(a[0],&now,8)?SUCCESS:FAULT;
    }
    case NtCreateFile: return create_file(a);
    case NtReadFile: case NtWriteFile: return io_file(a,nr == NtWriteFile);
    case NtClose: {
        int fd=slot(a[0]);
        if (fd>=0 && (current->files->handle_flags[fd]&2)) return DENIED;
        return close_fd(fd) ? INVALID_HANDLE : SUCCESS;
    }
    case NtAllocateVirtualMemory: case NtFreeVirtualMemory: return virtual_memory(a,nr == NtAllocateVirtualMemory);
    case NtProtectVirtualMemory: return protect_memory(a);
    case NtQueryVirtualMemory: return query_memory(a);
    case NtCreateThreadEx: return create_thread(a);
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
        Task *t=task_find(o->id);
        u64 info[6] = {t && t->state!=ZOMBIE?0x103:o->flags,t && t->vm?(t->vm->pe32?t->fs:t->gs):0,t?t->pid:current->pid,o->id,1,0};
        u32 size=sizeof(info);
        if (a[4] && !copyout(a[4],&size,4)) return FAULT;
        return copyout(a[2],info,sizeof(info)) ? SUCCESS : FAULT;
    }
    case NtWaitForMultipleObjects: case NtWaitForSingleObject: case NtDelayExecution: return wait(a,nr);
    case NtTerminateThread: case NtTerminateProcess:
        if (nr==NtTerminateProcess && a[0] && a[0]!=UINT64_MAX) {
            int fd=slot(a[0]);
            Object *o=object(fd,PROCESS_OBJ);
            if (!o) return INVALID_HANDLE;
            Task *t=process_find(o->id);
            if (!(current->files->access[fd]&PROCESS_TERMINATE) || !t || !can_terminate(t)) return DENIED;
            if (t->pid!=current->pid) { process_terminate(t->pid,a[1]); return SUCCESS; }
            task_exit(a[1],true); return SUCCESS;
        }
        if (a[0] && a[0]!=(nr==NtTerminateProcess?UINT64_MAX:UINT64_MAX-1)) return DENIED;
        task_exit(a[1],nr == NtTerminateProcess); return SUCCESS;
    case NtOpenKey: case NtCreateKey: return key_open(a,nr == NtCreateKey);
    case NtSetValueKey: case NtQueryValueKey: return key_value(a,nr == NtSetValueKey);
    case SfDisplay: {
        int rc=display_read(a[0],a[1]);
        return !rc?SUCCESS:rc==-E_ACCES?DENIED:rc==-E_FAULT?FAULT:rc==-E_NODEV?UNSUPPORTED:INVALID_PARAMETER;
    }
    case NtUserCreateWindowEx: case NtUserShowWindow: case NtUserDrawText: case NtUserDestroyWindow:
    case SfWindowMessage: case SfWindowPixels: case SfWindowControl:
        return window_service(nr,a);
    case NtUserMessageBox: {
        char title[96], message[256];
        if (!userstr(title,sizeof(title),a[0]) || !userstr(message,sizeof(message),a[1])) return 0;
        return show_window(title,message);
    }
    default: return UNSUPPORTED;
    }
}
static i64 socket_poll(u64 ptr,u64 count,int timeout) {
    SfPoll items[MAX_FD];
    if (!count || count>MAX_FD) return -E_INVAL;
    if (!copyin(items,ptr,count*sizeof(*items))) return -E_FAULT;
    unsigned ready=0;
    for (unsigned i=0;i<count;i++) {
        Object *o=object(slot(items[i].handle),SOCK_OBJ);
        items[i].revents=o?(socket_events(o)&(items[i].events|24)):32;
        if (items[i].revents) ready++;
    }
    if (!ready && timeout) {
        if (!current->io_deadline) current->io_deadline=timeout<0?UINT64_MAX:ticks+((u64)timeout+9)/10;
        if (ticks<current->io_deadline) return io_wait(0);
    }
    return copyout(ptr,items,count*sizeof(*items))?(i64)ready:-E_FAULT;
}
static i64 winsock(u64 cmd,u64 ptr) {
    u64 arg[6];
    if (!copyin(arg,ptr,sizeof(arg))) return -E_FAULT;
    if (cmd==SF_SOCKET_POLL) return socket_poll(arg[0],arg[1],arg[2]);
    if (cmd==SF_SOCKET_RESOLVE) return net_resolve(arg[0],arg[1]);
    if (cmd==SF_SOCKET_MIB) return net_mib(arg[0],arg[1],arg[2]);
    if (cmd!=41) {
        int fd=slot(arg[0]); Object *o=object(fd,SOCK_OBJ);
        if (!o) return -E_BADF;
        if (cmd==16) {
            if (arg[1]!=SF_FIONBIO && arg[1]!=SF_FIONREAD) return -E_INVAL;
            return socket_ioctl(o,arg[1],arg[2]);
        }
        if (cmd==3) return close_fd(fd);
        arg[0]=fd;
    }
    if (cmd<41 || cmd>55 || cmd==53) return -E_INVAL;
    Frame call={.rax=cmd,.rdi=arg[0],.rsi=arg[1],.rdx=arg[2],.r10=arg[3],.r8=arg[4],.r9=arg[5]};
    /* WinSock accept inherits FIONBIO. Linux accept needs explicit SOCK_NONBLOCK. */
    if (cmd==43) { call.rax=288; call.r10=object(arg[0],SOCK_OBJ)->flags&2048; }
    i64 rc=socket_call(&call);
    if (current->state==IO_WAIT || rc<0) return rc;
    if (cmd>=44 && cmd<=47) account_io(cmd==44 || cmd==46,rc);
    return cmd==41 || cmd==43?(i64)handle(rc):rc;
}
/* The i386 runtime uses a fixed vector of widened slots. Only services whose
 * pointed-to data has the same layout on both sides are accepted here. */
void nt_call32(Frame *f) {
    u64 a[11];
    if (!copyin(a,(u32)f->rdx,sizeof(a))) { f->rax=FAULT; return; }
    switch ((u32)f->rax) {
    case SfModule:
        f->rax=a[0]<=3?pe_module(a[0],a[1],a[2],a[3]):0;
        return;
    case NtReadFile: case NtWriteFile: case NtClose: case NtTerminateProcess:
    case NtQueryPerformanceCounter: case NtQuerySystemTime: case NtDelayExecution:
    case NtAllocateVirtualMemory: case NtFreeVirtualMemory: case NtProtectVirtualMemory:
    case NtQueryVirtualMemory: case NtCreateFile: case NtUserMessageBox:
    case NtCreateThreadEx: case NtQueryInformationThread: case NtTerminateThread:
    case NtWaitForSingleObject: case NtResumeThread: case NtSuspendThread:
    case SfPath: case SfSpawn: case SfExitCode: case NtQueryInformationProcess:
        f->rax=dispatch(f->rax,a);
        if (current->state!=IO_WAIT) current->io_deadline=0;
        return;
    default: f->rax=UNSUPPORTED;
    }
}
void nt_call(Frame *f) {
    u64 a[11] = {f->r10,f->rdx,f->r8,f->r9};
    unsigned extra = 0;
    switch ((u32)f->rax) {
    case SfSocket:
        f->rax=winsock(a[0],a[1]);
        if (current->state!=IO_WAIT) current->io_deadline=0;
        return;
    case SfModule: f->rax=pe_module(a[0],a[1],a[2],a[3]); return;
    case NtDeviceIoControlFile: case NtMapViewOfSection: extra=6; break;
    case NtDuplicateObject: case NtCreateSection: extra=3; break;
    case NtCreateSemaphore: case NtCreateEvent: case NtWaitForMultipleObjects: extra=1; break;
    case SfSection: extra=2; break;
    case NtQueryInformationFile: case NtSetInformationFile: case NtQuerySection: extra=1; break;
    case NtCreateFile: case NtCreateThreadEx: case NtQueryDirectoryFile: extra = 7; break;
    case NtReadFile: case NtWriteFile: extra = 5; break;
    case NtCreateKey: extra = 3; break;
    case NtQueryValueKey: case NtSetValueKey: case NtAllocateVirtualMemory: case NtQueryVirtualMemory: extra = 2; break;
    case NtQueryInformationThread: case NtQueryInformationProcess: case NtQueryInformationToken:
    case NtProtectVirtualMemory: extra = 1; break;
    }
    if (extra && !copyin(a+4,f->rsp+40,8*extra)) { f->rax = FAULT; return; }
    f->rax = dispatch(f->rax,a);
}
