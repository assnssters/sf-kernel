#define _GNU_SOURCE
#include "run.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ext4.h>

static int disk;
static int noop(struct ext4_blockdev *dev) { (void)dev; return 0; }
static int read_blocks(struct ext4_blockdev *dev,void *buf,uint64_t pos,uint32_t cnt) {
    (void)dev; return pread(disk,buf,512ul*cnt,pos*512)==512l*cnt?0:EIO;
}
static int write_blocks(struct ext4_blockdev *dev,const void *buf,uint64_t pos,uint32_t cnt) {
    (void)dev; return pwrite(disk,buf,512ul*cnt,pos*512)==512l*cnt?0:EIO;
}
EXT4_BLOCKDEV_STATIC_INSTANCE(dev,512,0,noop,read_blocks,write_blocks,noop,NULL,NULL);

/* Keep the inode relationship in both directions while staging a writable tree.
   Paths alone cannot distinguish a chmod, a replacement and a new hard link. */
struct Entry {
    struct Entry *next_host,*next_disk;
    ino_t host;
    uint32_t original,committed;
    struct timespec ctime;
    char *first;
};
#define BUCKETS 4096
static struct Entry *by_host[BUCKETS],*by_disk[BUCKETS];
static struct Entry *disk_entry(uint32_t ino) {
    for (struct Entry *e=by_disk[ino%BUCKETS];e;e=e->next_disk)
        if (e->original==ino) return e;
    return NULL;
}
static struct Entry *host_entry(ino_t ino) {
    struct Entry **head=&by_host[ino%BUCKETS];
    for (struct Entry *e=*head;e;e=e->next_host) if (e->host==ino) return e;
    struct Entry *e=calloc(1,sizeof(*e));
    if (e) { e->host=ino; e->next_host=*head; *head=e; }
    return e;
}
static int file_copy(const char *path,const char *host,bool out,int mode) {
    int fd=open(host,out?O_CREAT|O_EXCL|O_WRONLY:O_RDONLY|O_NOFOLLOW,0600);
    if (fd<0) return errno;
    ext4_file f; int rc=ext4_fopen(&f,path,out?"r":"w");
    if (rc) { close(fd); return rc; }
    char buf[65536]; size_t n;
    while (!rc) {
        if (out) {
            rc=ext4_fread(&f,buf,sizeof(buf),&n);
            if (rc || !n) break;
            if (write(fd,buf,n)!=(ssize_t)n) rc=EIO;
        } else {
            ssize_t bytes=read(fd,buf,sizeof(buf));
            if (bytes<=0) { if (bytes<0) rc=errno; break; }
            rc=ext4_fwrite(&f,buf,bytes,&n); if (n!=(size_t)bytes) rc=EIO;
        }
    }
    if (!rc && out && fchmod(fd,mode&0777)) rc=errno;
    if (close(fd) && !rc) rc=errno;
    int result=ext4_fclose(&f);
    return rc?rc:result;
}
static int unpack(const char *root,const char *path) {
    ext4_dir dir; int rc=ext4_dir_open(&dir,path); if (rc) return rc;
    const ext4_direntry *e;
    while (!rc && (e=ext4_dir_entry_next(&dir))) {
        char name[256]={0},child[PATH_MAX],host[PATH_MAX];
        memcpy(name,e->name,e->name_length);
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        if (strchr(name,'/') || snprintf(child,sizeof(child),"%s%s%s",path,strcmp(path,"/")?"/":"",name)>=PATH_MAX ||
            snprintf(host,sizeof(host),"%s%s",root,child)>=PATH_MAX) { rc=EINVAL; break; }
        struct ext4_inode inode; uint32_t ino;
        if ((rc=ext4_raw_inode_fill(child,&ino,&inode))) break;
        struct timespec t[2]={{inode.access_time,0},{inode.modification_time,0}};
        if (S_ISDIR(inode.mode)) {
            if (mkdir(host,0700)) rc=errno;
            else rc=unpack(root,child);
            if (!rc && (chmod(host,inode.mode&01777) || utimensat(AT_FDCWD,host,t,0))) rc=errno;
        } else if (S_ISLNK(inode.mode)) {
            char link[PATH_MAX]={0}; size_t len;
            rc=ext4_readlink(child,link,sizeof(link)-1,&len);
            if (!rc && symlink(link,host)) rc=errno;
        } else if (S_ISREG(inode.mode)) {
            struct Entry *item=disk_entry(ino);
            if (item) {
                if (link(item->first,host)) rc=errno;
            } else {
                rc=file_copy(child,host,true,inode.mode);
                if (!rc && utimensat(AT_FDCWD,host,t,0)) rc=errno;
            }
            struct stat st;
            if (!rc && lstat(host,&st)) rc=errno;
            if (rc) break;
            if (!item) {
                item=host_entry(st.st_ino);
                if (!item) { rc=ENOMEM; break; }
                item->original=ino;
                item->next_disk=by_disk[ino%BUCKETS]; by_disk[ino%BUCKETS]=item;
                if (inode.links_count>1 && !(item->first=strdup(host))) { rc=ENOMEM; break; }
            }
            item->ctime=st.st_ctim;
        }
    }
    ext4_dir_close(&dir); return rc;
}
static int sync_file(const char *path,const char *host,const struct stat *st,uint32_t ino,struct ext4_inode *orig) {
    struct Entry *e=host_entry(st->st_ino);
    if (!e) return ENOMEM;
    int rc=0;
    if (e->committed) {
        if (e->committed==ino) return 0;
        if (ino && (rc=ext4_fremove(path))) return rc;
        return ext4_flink(e->first,path);
    }
    if (ino && ino!=e->original) {
        if ((rc=ext4_fremove(path))) return rc;
        ino=0;
    }
    bool changed=!ino || st->st_size!=orig->size_lo || st->st_mtim.tv_sec!=orig->modification_time ||
                 st->st_mtim.tv_nsec || e->ctime.tv_sec!=st->st_ctim.tv_sec || e->ctime.tv_nsec!=st->st_ctim.tv_nsec;
    if (changed) {
        if (!(st->st_mode&0400) && chmod(host,st->st_mode|0400)) return errno;
        if ((rc=file_copy(path,host,false,0))) return rc;
        if ((rc=ext4_mtime_set(path,st->st_mtime))) return rc;
    }
    if (!ino || ((st->st_mode^orig->mode)&0777)) {
        if ((rc=ext4_mode_set(path,st->st_mode&0777))) return rc;
    }
    if (st->st_nlink>1) {
        if (!ino && (rc=ext4_raw_inode_fill(path,&ino,orig))) return rc;
        free(e->first); e->first=strdup(path);
        if (!e->first) return ENOMEM;
        e->committed=ino;
    }
    return 0;
}
static int update(const char *root,const char *path) {
    char host[PATH_MAX]; if (snprintf(host,sizeof(host),"%s%s",root,path)>=PATH_MAX) return ENAMETOOLONG;
    struct stat st; struct ext4_inode orig;
    uint32_t ino=0;
    int rc=ext4_raw_inode_fill(path,&ino,&orig);
    if (rc && rc!=ENOENT) return rc;
    bool exists=!rc;
    if (lstat(host,&st)) {
        if (errno!=ENOENT) return errno;
        if (!exists) return 0;
        return S_ISDIR(orig.mode)?ext4_dir_rm(path):ext4_fremove(path);
    }
    if (exists && ((orig.mode^st.st_mode)&S_IFMT)) {
        rc=S_ISDIR(orig.mode)?ext4_dir_rm(path):ext4_fremove(path);
        if (rc) return rc;
        exists=false; ino=0;
    }
    if (S_ISREG(st.st_mode)) return sync_file(path,host,&st,ino,&orig);
    if (S_ISLNK(st.st_mode)) {
        char to[PATH_MAX]={0},before[PATH_MAX]={0}; size_t n;
        if (readlink(host,to,sizeof(to)-1)<0) return errno;
        if (exists) {
            if (ext4_readlink(path,before,sizeof(before)-1,&n)) return EIO;
            if (!strcmp(to,before)) return 0;
            if (ext4_fremove(path)) return EIO;
        }
        return ext4_fsymlink(to,path);
    }
    if (!S_ISDIR(st.st_mode)) return 0;
    if (!exists && (rc=ext4_dir_mk(path))) return rc;
    if (strcmp(path,"/") && (!exists || ((orig.mode^st.st_mode)&01777))) {
        if ((rc=ext4_mode_set(path,st.st_mode&01777))) return rc;
    }
    if ((st.st_mode&0500)!=0500 && chmod(host,st.st_mode|0700)) return errno;
    DIR *dir=opendir(host); if (!dir) return errno;
    rc=0; struct dirent *entry;
    while (!rc && (entry=readdir(dir))) {
        const char *name=entry->d_name;
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        char child[PATH_MAX];
        if (snprintf(child,sizeof(child),"%s%s%s",path,strcmp(path,"/")?"/":"",name)>=PATH_MAX) rc=ENAMETOOLONG;
        else rc=update(root,child);
    }
    closedir(dir);
    if (rc) return rc;
    if (strcmp(path,"/") && (!exists || st.st_mtime!=orig.modification_time)) {
        if ((rc=ext4_mtime_set(path,st.st_mtime))) return rc;
    }
    if (!exists) return 0;
    ext4_dir original; if (ext4_dir_open(&original,path)) return EIO;
    const ext4_direntry *e;
    while (!rc && (e=ext4_dir_entry_next(&original))) {
        if (e->inode_type!=EXT4_DE_DIR && e->inode_type!=EXT4_DE_REG_FILE && e->inode_type!=EXT4_DE_SYMLINK) continue;
        char name[256]={0},child[PATH_MAX],file[PATH_MAX]; memcpy(name,e->name,e->name_length);
        if (!strcmp(name,".") || !strcmp(name,"..")) continue;
        if (snprintf(child,sizeof(child),"%s%s%s",path,strcmp(path,"/")?"/":"",name)>=PATH_MAX ||
            snprintf(file,sizeof(file),"%s%s",root,child)>=PATH_MAX) { rc=ENAMETOOLONG; break; }
        if (lstat(file,&st) && errno==ENOENT) rc=update(root,child);
    }
    ext4_dir_close(&original); return rc;
}
int image_open(const char *path,const char *root) {
    disk=open(path,O_RDWR|O_CLOEXEC); struct stat st;
    if (disk<0 || flock(disk,LOCK_EX|LOCK_NB) || fstat(disk,&st)) return -1;
    dev.bdif->ph_bcnt=st.st_size/512; dev.part_size=st.st_size;
    if (ext4_device_register(&dev,"disk") || ext4_mount("disk","/",false)) return -1;
    int rc=unpack(root,"/");
    if (rc) ext4_umount("/");
    return rc;
}
int image_close(const char *root) {
    int rc=update(root,"/");
    if (ext4_umount("/")) rc=EIO;
    if (fsync(disk)) rc=EIO;
    for (int i=0;i<BUCKETS;i++) while (by_host[i]) {
        struct Entry *e=by_host[i]; by_host[i]=e->next_host;
        free(e->first); free(e);
    }
    close(disk); return rc;
}
