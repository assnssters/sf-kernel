#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "screen.h"

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int64_t i64;
#define PACKED __attribute__((packed))
#define COUNT(x) (sizeof(x) / sizeof((x)[0]))
#define MIN(a,b) ((a) < (b) ? (a) : (b))
#define ROUND(x,n) (((x) + (n) - 1) & ~((n) - 1))
#define CHECK(x) do { if (!(x)) panic(#x); } while (0)

void *memset(void *, int, size_t);
void *memcpy(void *, const void *, size_t);
int memcmp(const void *, const void *, size_t);
size_t strlen(const char *);
bool equal(const char *, const char *);
bool iequal(const char *, const char *);
bool starts(const char *, const char *);
bool strcopy(char *, size_t, const char *);
char *digits(char *,u64,unsigned,unsigned);
size_t kformat(char *,size_t,const char *,...) __attribute__((format(printf,3,4)));
void serial_init(void);
void serial_output(unsigned,const char *,size_t);
void putc(char);
void logstr(const char *);
void number(u64);
void hex(u64);
_Noreturn void panic(const char *);
_Noreturn void halt(int);

typedef struct { unsigned held; } Spinlock;
void lock(Spinlock *);
void unlock(Spinlock *);

#define PAGE 4096ull
#define FLOOR(x) ((x) & ~(PAGE - 1))
#define USER_MIN 0x200000ull
#define USER_TOP 0x800000000000ull
#define STACK_TOP 0x7ffffff00000ull
#define STACK_SIZE (512 * 1024ull)
#define RW 2ull
#define NOACCESS 0x200ull
#define WRITE_COPY 0x400ull
#define SHARED 0x800ull
#define REQUIRE_EXEC 0x1000ull /* vm_check only */
#define NX (1ull << 63)
#ifdef __aarch64__
#define ARCH_NAME "aarch64"
#define ELF_MACHINE 183
#define DIRECT 0ull
#define SYSCALL_SIZE 4
#else
#define ARCH_NAME "x86_64"
#define ELF_MACHINE 62
#define DIRECT 0xffff800000000000ull
#define SYSCALL_SIZE 2
#endif
static inline void *phys(u64 addr) { return (void *)(DIRECT + addr); }
typedef struct {
    u64 base, size, offset;
    struct Object *section;
    u32 protection;
} VmRegion;
typedef struct { u64 reads,writes,other,read_bytes,write_bytes,other_bytes; } IoCounters;
/* Win32 threads share a console. Keep the originating session when detached
 * (pgid == 0) so a child can reconnect only within that session. */
typedef struct { int sid,pgid; bool pty; } ConsoleSession;
typedef struct {
    u64 root, brk_base, brk, next, thread_top, thread_start;
    struct PeLoader *loader;
    u64 created, user_time, kernel_time, console_handler;
    ConsoleSession console;
    bool explicit_stdio,pe32;
    size_t mapped,peak_mapped,private_pages,peak_private;
    IoCounters io;
    VmRegion regions[128];
    unsigned refs;
} Vm;
void memory_init(void);
u64 page_alloc(void);
bool page_ref(u64);
void page_free(u64);
size_t free_pages(void);
size_t memory_pages(void);
size_t memory_info(char *,size_t,Vm *);
void *kmalloc(size_t);
void kfree(void *);
Vm *vm_create(void);
Vm *vm_copy(Vm *);
void vm_release(Vm *);
void vm_switch(Vm *);
bool vm_map(Vm *, u64, size_t, u64);
bool vm_map_pages(Vm *,u64,const u64 *,size_t,u64);
bool vm_protect(Vm *, u64, size_t, u64);
void vm_unmap(Vm *, u64, size_t);
bool vm_check(Vm *, u64, size_t, u64);
bool vm_flags(Vm *, u64, u64 *);
#ifndef __aarch64__
bool vm_write_copy(Vm *,u64);
u64 vm_free_end(Vm *,u64);
#endif
bool vm_get(Vm *, void *, u64, size_t);
bool vm_put(Vm *, u64, const void *, size_t);
bool vm_string(Vm *, char *, size_t, u64);
bool copyout(u64, const void *, size_t);
bool copyin(void *, u64, size_t);
bool userstr(char *, size_t, u64);

#ifdef __aarch64__
/* AArch64 exception frame. x0 is also the system call result. */
typedef struct {
    union { u64 x[31]; u64 rax; };
    u64 rsp,rip,flags,fpcr,fpsr;
} Frame;
typedef struct { u64 rax,rdi,rsi,rdx,r10,r8,r9; } Syscall;
void arm_call(Frame *);
#else
/* Layout shared with arch/x86_64/entry.S */
typedef struct {
    u64 r15,r14,r13,r12,r11,r10,r9,r8,rdi,rsi,rbp,rdx,rcx,rbx,rax;
    u64 vector,error,rip,cs,flags,rsp,ss;
} Frame;
typedef Frame Syscall;
#endif
void arch_init(void);
void arch_idle(void);
void arch_activate(Vm *, u64, u64);
void arch_reset_fp(void *);
_Noreturn void resume(Frame *);
extern u64 ticks;
extern u64 boot_time;
extern u64 preemptions;
extern unsigned load_average[3];
int last_task_id(void);
#define HZ 100
#ifdef __aarch64__
static inline u64 uptime_ticks(void) { return ticks; }
#endif
#ifndef __aarch64__
u64 arch_time(void); /* monotonic time in 100 ns units */
/* Process CPU accounting uses the calibrated clock, which also advances
 * during disk operations with the periodic timer masked. */
static inline u64 uptime_ticks(void) { return arch_time()/(10000000/HZ); }
u32 arch_reference_mhz(void);
extern u64 user_time,idle_time;
typedef struct {
    u64 read_bytes,write_bytes,read_time,write_time,idle_time;
    u32 reads,writes,queued,splits;
    u64 query_time;
    u32 number;
    u16 name[8];
    u32 reserved;
} DiskPerformance;
void volume_performance(DiskPerformance *);
#endif

enum { E_PERM=1, E_NOENT=2, E_SRCH=3, E_INTR=4, E_IO=5, E_NXIO=6, E_2BIG=7, E_NOEXEC=8, E_BADF=9,
       E_CHILD=10, E_AGAIN=11, E_NOMEM=12, E_ACCES=13, E_FAULT=14, E_BUSY=16, E_EXIST=17, E_XDEV=18,
       E_NODEV=19, E_NOTDIR=20, E_ISDIR=21, E_INVAL=22, E_MFILE=24, E_NOTTY=25, E_FBIG=27,
       E_SPIPE=29, E_ROFS=30, E_NOLCK=37, E_NOSYS=38, E_NOTEMPTY=39, E_OPNOTSUPP=95, E_TIMEDOUT=110 };

#define PATH_MAX 192
#define MAX_FD 64
#define MAX_TASK 256
enum Permission { DISK_WRITE, NETWORK, RAW_SOCKET, WRITE_EXEC, MOUNT_FS, REGISTRY_WRITE, SERVICE_CONTROL,
                  SCREEN_CAPTURE, PERMISSION_COUNT };
void policy_init(void);
bool permitted(enum Permission);
unsigned policy_exec(const char *);
bool policy_memory(u64);
enum NodeKind { REGULAR, DIRECTORY, CONSOLE, ZERO, NULLDEV, PROC, FREE_PAGES, TMPFILE, RANDOM, PROCS, MOUNTS, SYMLINK, MEMINFO, NETDEV, ROUTES, PTMX, PTS, SYSINFO, BLOCKDEV, FULLDEV, FRAMEBUFFER };
typedef struct Node {
    char path[PATH_MAX];
    enum NodeKind kind;
    const u8 *data;
    size_t size,capacity;
    u32 mode,rdev;
    u32 ino,uid,gid,links,atime,mtime;
    bool disk,delete_pending,recent,transient;
    u8 tmpfs;
    struct Object *opened;
} Node;
extern bool external_root,volume_ready;
extern u64 volume_sectors;
void sysfs_init(void);
void proc_init(void);
Node *vfs_pseudo(const char *,enum NodeKind,const void *,size_t);
int sysfs_read(const Node *,char *,size_t);
int proc_read(const Node *,char *,size_t);
Node *proc_lookup(const char *,Node *);
int proc_link(const Node *,char *);
int proc_item(const Node *,u64 *,char *,u64 *,u8 *);
int proc_pid_item(u64 *,char *,u64 *,u8 *);
int mount_list(char *,bool);
u32 fs_device(const Node *);
int block_ioctl(const Node *,unsigned,u64);
i64 block_read(const Node *,u64,size_t,u64 *);
#ifndef __aarch64__
bool video_geometry(unsigned *,unsigned *,unsigned *);
i64 framebuffer_read(u64,size_t,u64 *);
int framebuffer_ioctl(unsigned,u64);
#endif
typedef struct {
    u64 type,bsize,blocks,bfree,bavail,files,ffree,fsid,namelen,frsize,flags,spare[4];
} StatFs;
int volume_stats(StatFs *);
void volume_init(void);
int volume_sync(bool close);
const char *disk_path(const char *);
bool volume_stat(Node *);
bool node_load(Node *);
int volume_link(const char *,char *);
int volume_item(const char *,u64 *,char *,unsigned *,unsigned *);
bool volume_case(const char *,const char *,char *);
enum Mutation { CREATE_FILE, REMOVE_FILE, MKDIR, RMDIR, RENAME, LINK, SYM };
enum Attribute { TRUNCATE, CHMOD, CHOWN, TIMES };
int volume_setattr(Node *,enum Attribute,u64,u64);
int volume_change(enum Mutation,const char *,const char *,u64);
i64 volume_write(Node *,u64,const void *,size_t);
void invalidate_inode(u32);
bool prepare_unlink(Node *);
void unlink_disk(Node *);
int resolve_path(const char *,const char *,char *,bool);
int win_path(const char *,char *);
int win_search(const char *,const char *,char *);
enum { WIN_FOLD=1, WIN_OPEN_LINK=2, WIN_NO_REPARSE=4, WIN_LEXICAL=8 };
enum { WIN_CONSOLE_INPUT=1, WIN_CONSOLE_OUTPUT };
int win_open_path(const char *,char *,const Node *,unsigned,u8 *);
int win_full_path(const char *,char *);
bool dos_path(const char *,char *);
u64 pe_module(u64,u64,u64,u64);
bool nt_unicode(u64,char *,size_t);
unsigned next_utf16(const char **,u16 *);
int link_target(const char *,char *);
typedef struct { Spinlock guard; int owner; unsigned depth; } Mutex;
typedef struct {
    unsigned x,y,w,h;
    bool visible;
    char title[96], message[256];
    unsigned tty,serial,first,queued;
    unsigned pid,tid,identity;
    u32 revision,*pixels,client_w,client_h,controls,owner;
    SfControl *children;
    SfItems *items[SF_CONTROL_COUNT];
    SfMessage messages[16];
} Window;
bool display_widgets(unsigned tty);
typedef struct { unsigned ends, head, used; u8 data[8192]; } Pipe;
enum ObjectKind { FILE_OBJ, THREAD_OBJ, KEY_OBJ, MUTEX_OBJ, WINDOW_OBJ, PIPE_OBJ, SOCK_OBJ, EPOLL_OBJ,
                  EVENT_OBJ, SEMAPHORE_OBJ, SECTION_OBJ, PORT_OBJ, PROCESS_OBJ, AFD_OBJ, MEMFD_OBJ, COUNTER_OBJ,
                  SCM_OBJ, SERVICE_OBJ, SNAPSHOT_OBJ, TOKEN_OBJ, TIMER_OBJ, NOTIFY_OBJ };
typedef struct { size_t size; u64 *pages; unsigned seals; bool sealable; } Memfd;
typedef struct Object {
    enum ObjectKind type;
    unsigned refs;
    u64 pos;
    unsigned flags;
    unsigned flock;
    u8 stream,tty;
    bool nt_open,posix_delete,delete_on_close;
    u8 share_access,share_allowed;
    char *nt_name;
    struct Object *lock_next,*completion;
    struct Watch *watches;
    union {
        struct { Node *node; u64 dir_offset; struct Object *next_file; };
        struct { int id, parent; u32 session; u64 times[4]; };
        struct { int clock; u64 deadline,interval; } timer;
        Mutex mutex; Window *window; Pipe *pipe; void *private; struct SharedSection *section;
    };
} Object;
typedef struct {
    Object *slot[MAX_FD];
    unsigned refs;
    u64 cloexec;
    u8 handle_flags[MAX_FD];
    u8 console[MAX_FD]; /* Win32 input and output may share a single PTY description. */
    u32 access[MAX_FD];
} Files;
void vfs_init(void);
void vfs_reclaim(void);
void vfs_name(Node *,const char *);
Node *devpts_add(unsigned);
Node *lookup(const char *, bool);
bool same_file(const Node *,const Node *);
bool node_access(const Node *,unsigned);
u32 node_id(const Node *);
int vfs_can_delete(Node *,bool);
int vfs_setattr(Node *,enum Attribute,u64,u64);
int vfs_change(enum Mutation,const char *,const char *,u64);
Node *vfs_child(const Node *, unsigned);
int vfs_item(const Node *,u64 *,char *,u64 *,u8 *);
bool read_sector(u32, void *);
bool read_sectors(u32, unsigned, void *);
void ext2_init(void);
bool ext2_read_file(const char *, void **, size_t *, bool);
void fat32_init(void);
bool fat32_read_file(const char *, void **, size_t *);
Files *files_create(Files *);
void files_release(Files *);
Object *object(int, enum ObjectKind);
Object *named_object(const char *,bool);
int share_object(Object *);
void object_put(Object *);
int memfd_create(u64,unsigned);
int memfd_resize(Object *,size_t);
i64 memfd_seals(Object *,int,u64);
int inotify_call(unsigned,u64,u64,u64);
i64 inotify_read(Object *,u64,size_t);
unsigned inotify_events(Object *);
void inotify_release(Object *);
void inotify_event(const char *,u32,bool);
i64 memfd_io(Object *,u64,size_t,u64 *,bool);
#define SECTION_LIMIT (128ull*1024*1024)
typedef struct SharedSection {
    struct SharedSection *next;
    Object *file;
    u64 size;
    u32 protection;
    bool posix;
    u64 pages[];
} SharedSection;
SharedSection *section_create(Object *,u64,u32);
void section_release(SharedSection *);
bool section_busy(Node *,u64);
bool section_delete_busy(Node *);
void section_update(Node *,u64,const void *,size_t);
void read_regular(Node *,u64,void *,size_t);
#define SF_SERVICE_DB "/Windows/System32/config/SFServices"
#define SF_REGISTRY_DB "/Windows/System32/config/SFRegistry"
int save_database(const char *,const void *,size_t);
u32 scm_call(u32,int,u64,u64);
void scm_release(int);
void scm_detach(int,int);
void scm_tick(void);
void scm_boot(void);
bool scm_shutdown(void);
int install(enum ObjectKind, int);
int open_file(const char *, unsigned, bool);
int close_fd(int);
i64 file_lock(int,unsigned);
int range_lock(Object *,u64,u64,unsigned);
i64 record_lock(Object *,int,u64);
void unlock_records(int,Node *);
int pipe_create(u64,int);
void net_init(void);
void net_poll(void);
bool net_info(u64);
i64 net_mib(u64,u64,u64);
size_t net_proc(char *,size_t,bool);
int socket_ioctl(Object *,unsigned,u64);
i64 net_resolve(u64,u64);
void socket_free(void *);
unsigned socket_events(Object *);
i64 socket_io(Object *,u64,size_t,bool,int,u64,u64);
i64 socket_vector(Object *,u64,unsigned,bool);
i64 socket_call(Syscall *);
i64 poll_call(Syscall *);
void poll_release(Object *);
void poll_consumed(int);
u64 timer_expirations(Object *);
void set_dns(const char *);
int vfs_mount(const char *,const char *);
int vfs_unmount(const char *);
int tty_ioctl(int,unsigned,u64);
void tty_poll(void);
#define TTY_COUNT 4
static inline bool is_tty(const Node *n) { return n->kind==CONSOLE || n->kind==PTMX || n->kind==PTS; }
int tty_open(Object *);
int tty_console_mode(Object *,bool,bool,u32 *);
void tty_close(Object *);
void tty_end_session(int);
unsigned tty_events(Object *);
i64 tty_read(Object *,u64,size_t);
i64 tty_write(Object *,const char *,size_t);
void video_char(unsigned,char);
void video_switch(unsigned);
int display_ioctl(unsigned,unsigned,u64);
int display_read(unsigned,u64);
void display_detach(int);
bool display_input(unsigned,SfInput);
bool display_active(unsigned);
void mouse_enable(void);
i64 random_bytes(u64,size_t);
int process_list(char *,size_t);
void signal_group(int,unsigned);
i64 io_wait(unsigned);
i64 file_read(int, u64, size_t, u64 *);
i64 file_write(int, u64, size_t, u64 *);
i64 file_copy(int,u64,int,u64,size_t,unsigned);

enum Abi { LINUX, WINDOWS };
enum State { UNUSED, READY, ZOMBIE, WAIT_CHILD, WAIT_THREAD, FUTEX, SLEEPING, MUTEX_WAIT, IO_WAIT, WAIT_SERVICE, WAIT_SHUTDOWN, WAIT_SIGNAL };
typedef struct { u64 handler, flags, restorer, mask; } Action;
typedef struct {
    int signo,error,code,pad;
    union { u64 value; struct { int pid; u32 uid; }; };
    int status;
    u8 other[100];
} SignalInfo;
_Static_assert(sizeof(SignalInfo)==128,"Linux siginfo_t");
#ifdef __aarch64__
void arm_deliver(unsigned,Action *,u64,const SignalInfo *);
#endif
typedef struct {
    u32 uid[3],gid[3],groups[32],ngroups;
    u32 permitted,effective;
    bool keep_caps,no_new_privs;
} Credentials;
#define CAP_SETGID_BIT (1u<<6)
#define CAP_SETUID_BIT (1u<<7)
#define ID_CAPS (CAP_SETGID_BIT|CAP_SETUID_BIT)
i64 identity_call(unsigned,u64,u64,u64);
typedef struct task_struct {
    _Alignas(16) u8 fp[512];
    Credentials cred;
    Frame frame;
    Vm *vm;
    Object *waiting_on;
    Files *files;
    enum State state;
    enum Abi abi;
    int tid, pid, ppid, status;
    unsigned suspended;
    bool nt_child, vfork;
    u64 fs, gs, clear_tid, wake_at, wait_key, wait_out, thread_stack;
    u64 pending, sigmask;
    int sender[64];
    int child_status;
    u32 child_uid;
    Action actions[64];
    char name[PATH_MAX];
    char comm[16];
    char cwd[PATH_MAX];
    char cmdline[1024];
    unsigned cmdlen,umask;
    unsigned denied;
    u64 robust,io_deadline,alarm;
    int pgid, sid;
    u8 tty;
    bool detached_console;
    u32 dns_address;
    int dns_state;
    char dns_name[256];
} Task;
extern Task *current;
bool permitted_for(const Task *,enum Permission);
i64 write_regular(const Task *,Node *,u64,const void *,size_t);
int section_flush(const Task *,SharedSection *,u64,u64);
int linux_sync_views(Task *,u64,u64,bool);
void nt_flush_views(Task *);
int mutex_acquire(Object *, u64);
bool mutex_release(Object *);
_Noreturn void run_init(void);
Task *task_find(int);
Task *task_at(unsigned);
Task *process_find(int);
void process_times(Vm *,u64 *,bool);
void account_io(bool,i64);
int task_clone(u64, u64, u64, u64, u64);
int nt_thread(u64, u64, u64);
void process_abort(int,unsigned);
void task_wake(Task *,i64);
void task_exit(int, bool);
void process_terminate(int,u32);
void task_fault(unsigned);
int wait_child(int, u64, unsigned);
int wait_thread(int, u64);
int futex_wake(u64, int);
int send_signal(int, unsigned);
int signal_return(void);
void yield(void);
Frame *schedule(bool);
void linux_call(Syscall *);
ConsoleSession tty_session(const Task *);
void nt_init_stdio(Vm *);
void nt_interrupt_console(void);
void nt_call(Frame *);
void nt_call32(Frame *);

#define MAX_ARGS 64
#define ARG_SIZE 512
typedef struct { char argv[MAX_ARGS][ARG_SIZE], env[MAX_ARGS][ARG_SIZE]; int argc, envc; } Args;
extern bool strace_enabled,quiet_exec,host_stdio;
void strace_summary(void);
typedef struct { Vm *vm; u64 entry, sp, gs; enum Abi abi; } Image;
int exec_image(const char *, const Args *);
int copy_strings(u64,char [][ARG_SIZE]);
typedef struct {
    int stdio[3];
    bool suspended,inherit,detached,explicit_stdio;
    ConsoleSession console;
    unsigned denied;
} NtSpawn;
int nt_spawn(const char *,const char *,const Args *,const NtSpawn *);
bool load_elf(Node *, Image *, const Args *);
bool load_pe(Node *, Image *, const Args *);
int pe_binary_type(Node *);
bool setup_teb(Vm *, u64, u64, int);
void video_init(void);
int show_window(const char *, const char *);
bool paint_window(Window *, bool);
