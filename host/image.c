/* Host block adapter for the same lwext4 configuration as kernel/volume.c.
 * Native mmap/exec need ordinary Linux files. Materialize a private tree, then
 * reconcile its changes after the last guest task exits. Keep dirty blocks
 * private until all filesystem operations, including unmount, have succeeded. */
#include "sf.h"
#include <errno.h>
#include <fcntl.h>
#include <ftw.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ext4.h>

static int disk;
static bool writable,changed;
static uint64_t offset,length;
static unsigned char **pages;
static const char *root;
static size_t prefix_len;
static unsigned char buffer[65536];

static size_t page_size(uint64_t i) {
    return length-i*4096<4096?length-i*4096:4096;
}
static int io(void *data,uint64_t lba,uint32_t count,bool write) {
    if (lba>length/512 || count>length/512-lba) return EIO;
    unsigned char *p=data;
    while (count) {
        uint64_t i=lba/8;
        unsigned off=lba%8,blocks=count<8-off?count:8-off;
        size_t n=blocks*512;
        if (write && !pages[i]) {
            pages[i]=malloc(4096);
            if (!pages[i]) return ENOMEM;
            if (pread(disk,pages[i],page_size(i),offset+i*4096)!=(ssize_t)page_size(i)) return EIO;
        }
        if (write) memcpy(pages[i]+off*512,p,n);
        else if (pages[i]) memcpy(p,pages[i]+off*512,n);
        else if (pread(disk,p,n,offset+lba*512)!=(ssize_t)n) return EIO;
        count-=blocks; lba+=blocks; p+=n;
    }
    return 0;
}
static int noop(struct ext4_blockdev *d) { (void)d; return 0; }
static int read_blocks(struct ext4_blockdev *d,void *p,uint64_t lba,uint32_t n) {
    (void)d; return io(p,lba,n,false);
}
static int write_blocks(struct ext4_blockdev *d,const void *p,uint64_t lba,uint32_t n) {
    (void)d; return io((void *)p,lba,n,true);
}
EXT4_BLOCKDEV_STATIC_INSTANCE(device,512,0,noop,read_blocks,write_blocks,noop,NULL,NULL);

typedef struct Entry {
    struct Entry *next,*link_next;
    struct stat before,after;
    uint32_t inode;
    char *target;
    bool retargeted,hardlink;
    char path[];
} Entry;
static Entry *index_by_name[8192],*links[4096],**entries;
static size_t used,capacity;
static Entry *entry(const char *name) {
    unsigned hash=0;
    for (const unsigned char *p=(const void *)name;*p;p++) hash=hash*31+*p;
    Entry **slot=index_by_name+hash%COUNT(index_by_name);
    for (Entry *e=*slot;e;e=e->next) if (!strcmp(e->path,name)) return e;
    if (used==capacity) {
        capacity=capacity?capacity*2:256;
        entries=realloc(entries,capacity*sizeof(*entries));
        if (!entries) die("image index");
    }
    Entry *e=calloc(1,sizeof(*e)+strlen(name)+1);
    if (!e) die("image entry");
    strcpy(e->path,name); e->next=*slot; *slot=e;
    entries[used++]=e;
    return e;
}
/* Index one path per hard-linked file. Extraction uses ext inodes, reconciliation
 * uses the inodes from the private tree, which can differ from the ext ones. */
static Entry *linked_file(Entry *e,bool save) {
    uint64_t ino=save?e->after.st_ino:e->inode;
    Entry **slot=links+ino%COUNT(links);
    for (Entry *p=*slot;p;p=p->link_next)
        if ((save?p->after.st_ino:p->inode)==ino) return p;
    e->link_next=*slot; *slot=e;
    return NULL;
}
static int copy_file(const char *path,const char *host,bool save) {
    int fd=open(host,(save?O_RDONLY:O_WRONLY|O_CREAT|O_EXCL)|O_NOFOLLOW|O_CLOEXEC,0600);
    if (fd<0) return errno;
    ext4_file f;
    int rc=ext4_fopen(&f,path,save?"w":"r");
    if (!rc) {
        for (;;) {
            size_t n=0;
            if (save) {
                ssize_t bytes=read(fd,buffer,sizeof(buffer));
                if (bytes<0) { rc=errno; break; }
                if (!bytes) break;
                rc=ext4_fwrite(&f,buffer,bytes,&n);
                if (!rc && n!=(size_t)bytes) rc=ENOSPC;
            } else {
                rc=ext4_fread(&f,buffer,sizeof(buffer),&n);
                if (rc || !n) break;
                if (write(fd,buffer,n)!=(ssize_t)n) rc=EIO;
            }
            if (rc) break;
        }
        int err=ext4_fclose(&f); if (!rc) rc=err;
    }
    if (close(fd) && !rc) rc=errno;
    return rc;
}
static int extract_tree(char *host,size_t len,unsigned depth) {
    if (depth>256) return ELOOP;
    ext4_dir d;
    int rc=ext4_dir_open(&d,depth?host+prefix_len:"/"); if (rc) return rc;
    const ext4_direntry *item;
    while ((item=ext4_dir_entry_next(&d))) {
        size_t n=item->name_length;
        if (!n || memchr(item->name,'/',n) || memchr(item->name,0,n)) { rc=EIO; break; }
        if (len+n+2>PATH_MAX) { rc=ENAMETOOLONG; break; }
        host[len]='/'; memcpy(host+len+1,item->name,n); host[len+n+1]=0;
        if (!strcmp(host+len,"/.") || !strcmp(host+len,"/..")) continue;
        const char *path=host+prefix_len;
        struct ext4_inode raw;
        rc=ext4_raw_inode_fill(path,NULL,&raw); if (rc) break;
        if (!S_ISREG(raw.mode) && !S_ISDIR(raw.mode) && !S_ISLNK(raw.mode)) continue;
        Entry *e=entry(path);
        e->inode=item->inode;
        if (S_ISDIR(raw.mode)) {
            if (mkdir(host,0700)) { rc=errno; break; }
            rc=extract_tree(host,len+n+1,depth+1);
        } else if (S_ISLNK(raw.mode)) {
            size_t size;
            rc=ext4_readlink(path,(char *)buffer,PATH_MAX-1,&size);
            if (!rc) {
                buffer[size]=0;
                e->target=strdup((char *)buffer);
                if (!e->target || symlink(e->target,host)) rc=errno;
            }
        } else {
            e->hardlink=raw.links_count>1;
            Entry *prev=e->hardlink?linked_file(e,false):NULL;
            if (prev) {
                char *old=(char *)buffer;
                strcpy(old,root); strcat(old,prev->path);
                if (link(old,host)) rc=errno;
            } else rc=copy_file(path,host,false);
        }
        if (rc) break;
        if (!S_ISLNK(raw.mode) && chmod(host,(raw.mode&0777)|(S_ISDIR(raw.mode)?0700:0600))) { rc=errno; break; }
        struct timespec times[]={{raw.access_time,0},{raw.modification_time,0}};
        if (utimensat(AT_FDCWD,host,times,AT_SYMLINK_NOFOLLOW) || lstat(host,&e->before)) { rc=errno; break; }
    }
    host[len]=0; ext4_dir_close(&d);
    return rc;
}
static uint64_t partition(const unsigned char *field) {
    uint32_t sectors;
    memcpy(&sectors,field,sizeof(sectors));
    return (uint64_t)sectors*512;
}
static int mount_part(uint64_t start,uint64_t size,bool ro) {
    offset=start;
    device.part_size=length=size;
    device.bdif->ph_bcnt=length/512;
    pages=calloc((length+4095)/4096,sizeof(*pages)); if (!pages) return ENOMEM;
    int rc=ext4_device_register(&device,"root");
    return rc?rc:ext4_mount("root","/",ro);
}
static int boot_part(uint64_t start,uint64_t size,const char *work) {
    int rc=mount_part(start,size,true);
    if (rc) return rc;
    ext4_file file;
    rc=ext4_fopen(&file,"/boot/initramfs.cpio","r");
    if (rc) return rc;
    uint64_t n=ext4_fsize(&file);
    if (n>64*1024*1024) return EFBIG;
    void *data=malloc(n);
    if (!data) return ENOMEM;
    size_t got;
    rc=ext4_fread(&file,data,n,&got);
    if (!rc) rc=got==n?boot_extract(data,n,work):EIO;
    free(data);
    ext4_fclose(&file);
    if (!rc) rc=ext4_umount("/");
    if (!rc) rc=ext4_device_unregister("root");
    free(pages);
    return rc;
}
int image_unpack(const char *src,const char *dest,bool snapshot,const char *work) {
    disk=snapshot?-1:open(src,O_RDWR|O_CLOEXEC);
    writable=disk>=0;
    if (!writable) disk=open(src,O_RDONLY|O_CLOEXEC);
    if (disk<0 || flock(disk,(writable?LOCK_EX:LOCK_SH)|LOCK_NB)) return errno;
    /* QEMU uses byte-range locks, independent from flock. Take the entire
     * image before reading the MBR and keep it locked through writeback. */
    struct flock lock={.l_type=writable?F_WRLCK:F_RDLCK,.l_whence=SEEK_SET};
    if (fcntl(disk,F_SETLK,&lock)<0) return errno;
    struct stat st;
    if (fstat(disk,&st)) return errno;
    if (!S_ISREG(st.st_mode) || st.st_size<2048 || st.st_size%512) return EINVAL;
    unsigned char mbr[512];
    if (pread(disk,mbr,sizeof(mbr),0)!=sizeof(mbr)) return EIO;
    uint64_t start=0,size=st.st_size;
    if (!memcmp(mbr+440,"SFR1",4)) {
        uint64_t boot=partition(mbr+454),bytes=partition(mbr+458);
        start=partition(mbr+486); size=partition(mbr+490);
        uint64_t fat=partition(mbr+470),fat_size=partition(mbr+474);
        if (mbr[510]!=0x55 || mbr[511]!=0xaa || mbr[450]!=0x83 || mbr[482]!=0x83 ||
            boot<512 || bytes<2048 || boot+bytes>fat || fat+fat_size>start ||
            size<2048 || start+size>(uint64_t)st.st_size) return EINVAL;
        if (work) {
            int rc=boot_part(boot,bytes,work);
            if (rc) return rc;
        }
    }
    int rc=mount_part(start,size,snapshot);
    if (rc) return rc;
    root=dest; prefix_len=strlen(root);
    char host[PATH_MAX]; strcpy(host,root);
    rc=extract_tree(host,prefix_len,0);
    /* Creating a subsequent hard link changes ctime for every other name. */
    for (size_t i=0;!rc && i<used;i++) {
        Entry *e=entries[i];
        if (!e->hardlink) continue;
        strcpy(host+prefix_len,e->path);
        if (lstat(host,&e->before)) rc=errno;
    }
    return rc;
}
void image_detach(void) { close(disk); }
static int inventory(const char *host,const struct stat *st,int type,struct FTW *info) {
    if (!info->level) return 0;
    if (type==FTW_DNR || type==FTW_NS) return EACCES;
    if (S_ISREG(st->st_mode) || S_ISLNK(st->st_mode) || S_ISDIR(st->st_mode)) {
        Entry *e=entry(host+prefix_len);
        e->after=*st;
        /* unlink followed by symlink can immediately reuse the same inode. */
        if (S_ISLNK(st->st_mode) && e->target) {
            ssize_t len=readlink(host,(char *)buffer,PATH_MAX);
            if (len<0) return errno;
            e->retargeted=(size_t)len!=strlen(e->target) || memcmp(e->target,buffer,len);
        }
    }
    return 0;
}
static int order(const void *left,const void *right) {
    return strcmp((*(Entry *const *)left)->path,(*(Entry *const *)right)->path);
}
static int update(Entry *e) {
    struct stat *a=&e->before,*b=&e->after;
    if (!b->st_mode) return 0;
    const char *path=e->path;
    char host[PATH_MAX];
    if (strlen(path)+prefix_len>=sizeof(host)) return ENAMETOOLONG;
    strcpy(host,root); strcat(host,path);
    bool fresh=!a->st_mode;
    int rc=0;
    if (S_ISREG(b->st_mode)) {
        if (fresh && b->st_nlink>1) {
            Entry *prev=linked_file(e,true);
            if (prev) { changed=true; return ext4_flink(prev->path,path); }
        }
        if (fresh || a->st_size!=b->st_size || a->st_mtime!=b->st_mtime ||
            a->st_mtim.tv_nsec!=b->st_mtim.tv_nsec || a->st_ctime!=b->st_ctime ||
            a->st_ctim.tv_nsec!=b->st_ctim.tv_nsec) {
            changed=true; rc=copy_file(path,host,true);
        }
    } else if (S_ISDIR(b->st_mode)) {
        if (fresh) { changed=true; rc=ext4_dir_mk(path); }
    } else if (fresh) {
        ssize_t size=readlink(host,(char *)buffer,PATH_MAX-1); if (size<0) return errno;
        buffer[size]=0; changed=true; rc=ext4_fsymlink((char *)buffer,path);
    }
    if (!rc && !S_ISLNK(b->st_mode) && (fresh || a->st_mode!=b->st_mode)) {
        changed=true; rc=ext4_mode_set(path,b->st_mode&07777);
    }
    if (!rc && (fresh || a->st_mtime!=b->st_mtime)) {
        changed=true; rc=ext4_mtime_set(path,b->st_mtime);
    }
    return rc;
}
int image_save(void) {
    int rc=nftw(root,inventory,32,FTW_PHYS);
    if (rc) return rc<0?errno:rc;
    qsort(entries,used,sizeof(*entries),order);
    memset(links,0,sizeof(links));
    /* Children are removed first. Create new parents before their contents. */
    for (size_t i=used;i && !rc;i--) {
        Entry *e=entries[i-1];
        if (e->before.st_mode && (e->retargeted || e->before.st_ino!=e->after.st_ino ||
                ((e->before.st_mode^e->after.st_mode)&S_IFMT))) {
            changed=true;
            rc=S_ISDIR(e->before.st_mode)?ext4_dir_rm(e->path):ext4_fremove(e->path);
            e->before.st_mode=0;
        } else if (S_ISREG(e->before.st_mode) && e->after.st_nlink>1) {
            /* An existing path is a valid source even if a new name sorts first. */
            linked_file(e,true);
        }
    }
    for (size_t i=0;i<used && !rc;i++) rc=update(entries[i]);
    if (!rc) rc=ext4_cache_flush("/");
    if (!rc) rc=ext4_umount("/");
    if (rc || !changed) return rc;
    if (!writable) return EROFS;
    for (uint64_t i=0;i*4096<length;i++) if (pages[i]) {
        if (pwrite(disk,pages[i],page_size(i),offset+i*4096)!=(ssize_t)page_size(i)) return EIO;
    }
    return fsync(disk)?errno:0;
}
