#include "kernel.h"
#include "virtio.h"
#include <ext4.h>

/* Separate from the boot disk. lwext4's physical I/O buffers must be DMA-able. */
bool external_root,volume_ready;
static int noop(struct ext4_blockdev *dev) { (void)dev; return 0; }
#ifndef __aarch64__
static DiskPerformance performance={.name={'S','F','e','x','t','4'}};
void volume_performance(DiskPerformance *out) {
    *out=performance;
    out->query_time=arch_time();
    out->idle_time=out->query_time-out->read_time-out->write_time;
}
#endif
static int transfer_sectors(bool write,u64 lba,void *buf,u32 n) {
#ifndef __aarch64__
    u64 start=arch_time();
#endif
    if (!data_sector(write,lba,buf,n)) return E_IO;
#ifndef __aarch64__
    if (write) {
        performance.writes++; performance.write_bytes+=(u64)n*512;
        performance.write_time+=arch_time()-start;
    } else {
        performance.reads++; performance.read_bytes+=(u64)n*512;
        performance.read_time+=arch_time()-start;
    }
#endif
    return 0;
}
static int bread(struct ext4_blockdev *dev,void *buf,u64 lba,u32 n) {
    (void)dev;
    return transfer_sectors(false,lba,buf,n);
}
static int bwrite(struct ext4_blockdev *dev,const void *buf,u64 lba,u32 n) {
    (void)dev;
    return transfer_sectors(true,lba,(void *)buf,n);
}
EXT4_BLOCKDEV_STATIC_INSTANCE(device,512,0,noop,bread,bwrite,noop,NULL,NULL);
void volume_init(void) {
    u64 size=block_init();
    if (!size) return;
    device.bdif->ph_bcnt=size;
    device.part_size=size*512;
    CHECK(!ext4_device_register(&device,"root"));
    int rc=ext4_mount("root","/",false);
    if (rc) { logstr("[volume] mount failed errno="); number(rc); putc('\n'); return; }
    volume_ready=true;
    logstr("[volume] ext mounted rw\n");
}
int volume_sync(bool close) {
    if (!volume_ready) return 0;
    int rc=ext4_cache_flush("/");
    if (!rc && close) { rc=ext4_umount("/"); volume_ready=rc!=0; }
    return rc || !data_flush() ? -E_IO : 0;
}
int volume_stats(StatFs *st) {
    struct ext4_mount_stats info;
    if (!volume_ready || ext4_mount_point_stats("/",&info)) return -E_IO;
    *st=(StatFs){.type=0xef53,.bsize=info.block_size,.frsize=info.block_size,
        .blocks=info.blocks_count,.bfree=info.free_blocks_count,.bavail=info.free_blocks_count,
        .files=info.inodes_count,.ffree=info.free_inodes_count,.fsid=2,.namelen=255,.flags=32};
    return 0;
}
const char *disk_path(const char *path) {
    if (!volume_ready) return NULL;
    if (!external_root) return starts(path,"/vol/")?path+4:equal(path,"/vol")?"/":NULL;
    if (starts(path,"/dev/") || starts(path,"/proc/") || starts(path,"/sys/") || starts(path,"/tmp/")) return NULL;
    return path;
}
bool volume_stat(Node *n) {
    struct ext4_inode raw;
    const char *path=disk_path(n->path);
    if (!path || ext4_raw_inode_fill(path,&n->ino,&raw)) return false;
    n->mode=raw.mode; n->uid=raw.uid; n->gid=raw.gid; n->links=raw.links_count;
    n->atime=raw.access_time; n->mtime=raw.modification_time;
    n->disk=true;
    n->size=raw.size_lo;
    n->kind=(raw.mode&0170000)==0040000?DIRECTORY:(raw.mode&0170000)==0120000?SYMLINK:REGULAR;
    return true;
}
bool node_load(Node *n) {
    if (!n || n->data || !n->disk || n->kind!=REGULAR) return n && n->data;
    const char *path=disk_path(n->path);
    ext4_file f;
    if (!path || n->size>128*1024*1024 || ext4_fopen(&f,path,"r")) return false;
    u8 *buf=kmalloc(n->size+1);
    size_t len=0;
    int rc=buf && n->size?ext4_fread(&f,buf,n->size,&len):0;
    ext4_fclose(&f);
    if (!buf || rc || len!=n->size) { kfree(buf); return false; }
    n->data=buf; return true;
}
int volume_link(const char *name,char *out) {
    const char *path=disk_path(name);
    size_t n=0;
    if (!path || ext4_readlink(path,out,PATH_MAX-1,&n)) return -E_INVAL;
    out[n]=0; return n;
}
/* Only the NT namespace folds case. Look beyond the VFS cache on ext. */
bool volume_case(const char *dir,const char *name,char *out) {
    const char *path=disk_path(dir);
    ext4_dir d;
    if (!path || ext4_dir_open(&d,path)) return false;
    const ext4_direntry *entry;
    bool found=false;
    size_t n=strlen(name);
    while ((entry=ext4_dir_entry_next(&d))) {
        if (entry->name_length!=n) continue;
        memcpy(out,entry->name,n); out[n]=0;
        if (iequal(out,name)) { found=true; break; }
    }
    ext4_dir_close(&d);
    return found;
}
int volume_item(const char *name,u64 *off,char *out,unsigned *ino,unsigned *type) {
    const char *path=disk_path(name);
    ext4_dir d;
    if (!path || ext4_dir_open(&d,path)) return -E_NOTDIR;
    d.next_off=*off;
    const ext4_direntry *e=ext4_dir_entry_next(&d);
    int rc=0;
    if (e) {
        static const unsigned types[]={0,8,4,2,6,1,12,10};
        *ino=e->inode; *type=types[e->inode_type&7];
        *off=d.next_off; rc=e->name_length;
        memcpy(out,e->name,rc); out[rc]=0;
    }
    ext4_dir_close(&d); return rc;
}
static int extend(ext4_file *f,u64 end) {
    static const char zero[4096];
    if (end>128*1024*1024) return E_FBIG;
    while (f->fsize<end) {
        size_t done=0;
        f->fpos=f->fsize;
        int rc=ext4_fwrite(f,zero,MIN(sizeof(zero),end-f->fsize),&done);
        if (rc || !done) return rc?rc:E_IO;
    }
    return 0;
}
i64 volume_write(Node *n,u64 offset,const void *src,size_t len) {
    const char *path=disk_path(n->path);
    ext4_file f;
    if (!path || ext4_fopen(&f,path,"r+")) return -E_IO;
    int rc=extend(&f,offset); size_t done=0;
    f.fpos=offset;
    if (!rc) rc=ext4_fwrite(&f,src,len,&done);
    ext4_fclose(&f);
    if (!rc && done) rc=ext4_mtime_set(path,boot_time+ticks/HZ);
    invalidate_node(n->path);
    return rc?-(i64)rc:(i64)done;
}
/* lwext4 only renames to an unused name. On this single-CPU kernel the
 * syscall cannot be interleaved with another lookup. Save the old destination
 * until the new name has been linked, so a failed replacement can roll back. */
static int rename_disk(const char *src,const char *dst,const char *path,const char *other) {
    Node *from=lookup(src,false),*to=lookup(dst,false);
    if (!from) return E_NOENT;
    if (!from->disk || (to && !to->disk)) return E_ROFS;
    if (to && to->ino==from->ino) return 0;
    if (to) {
        if (to->kind==DIRECTORY) return from->kind==DIRECTORY?E_NOTEMPTY:E_ISDIR;
        if (from->kind==DIRECTORY) return E_NOTDIR;
        if (to->opens && !node_load(to)) return E_BUSY;
        char backup[]="/.sf-rename-00000000";
        int rc=E_EXIST;
        for (unsigned i=0;i<32 && rc==E_EXIST;i++) {
            for (unsigned j=0;j<8;j++) backup[sizeof(backup)-2-j]="0123456789abcdef"[((to->ino+i)>>(j*4))&15];
            if (!equal(path,backup) && !equal(other,backup)) rc=ext4_frename(other,backup);
        }
        if (rc) return rc;
        rc=ext4_frename(path,other);
        if (rc) return ext4_frename(backup,other)?E_IO:rc;
        rc=ext4_fremove(backup);
        if (!to->opens) { kfree((void *)to->data); to->data=NULL; }
        to->path[0]=0;
        if (rc) { strcopy(from->path,PATH_MAX,dst); return rc; }
    } else {
        int rc=ext4_frename(path,other);
        if (rc) return rc;
    }
    strcopy(from->path,PATH_MAX,dst);
    return 0;
}
int volume_change(enum Mutation op,const char *src,const char *dst,u64 a,u64 b) {
    const char *path=disk_path(src),*other=dst && op!=SYM?disk_path(dst):dst;
    if (!path || (dst && !other)) return -E_ROFS;
    if (equal(path,"/")) return -16;
    ext4_file f;
    int rc=0;
    switch (op) {
    case CREATE_FILE:
        rc=ext4_fopen2(&f,path,O_CREAT|O_WRONLY|O_EXCL);
        if (!rc) { ext4_fclose(&f); rc=ext4_mode_set(path,a&07777); }
        break;
    case REMOVE_FILE: rc=ext4_fremove(path); break;
    case MKDIR:
        if (!ext4_inode_exist(path,EXT4_DE_DIR)) return -E_EXIST;
        rc=ext4_dir_mk(path);
        if (!rc) rc=ext4_mode_set(path,a&07777);
        break;
    case RMDIR: {
        u64 off=0; char name[256]; unsigned ino,type;
        while (volume_item(src,&off,name,&ino,&type)>0)
            if (!equal(name,".") && !equal(name,"..")) return -39;
        rc=ext4_dir_rm(path); break;
    }
    case RENAME: rc=rename_disk(src,dst,path,other); break;
    case LINK: rc=ext4_flink(path,other); break;
    case SYM: rc=ext4_fsymlink(other,path); break;
    case TRUNCATE:
        rc=ext4_fopen(&f,path,"r+");
        if (!rc) { rc=a>f.fsize?extend(&f,a):ext4_ftruncate(&f,a); ext4_fclose(&f); }
        break;
    case CHMOD: rc=ext4_mode_set(path,a&07777); break;
    case CHOWN: rc=ext4_owner_set(path,a,b); break;
    case TIMES: rc=ext4_atime_set(path,a); if (!rc) rc=ext4_mtime_set(path,b); break;
    }
    if (!rc && (op==CREATE_FILE || op==MKDIR || op==TRUNCATE)) {
        u32 now=boot_time+ticks/HZ;
        if (op!=TRUNCATE) rc=ext4_atime_set(path,now);
        if (!rc) rc=ext4_mtime_set(path,now);
    }
    if (!rc) {
        invalidate_node(src);
        if (dst && op!=SYM) invalidate_node(dst);
    }
    return -rc;
}
