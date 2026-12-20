#include "kernel.h"
#include "sfpkg.h"
#define TMP_MAX (32ull*1024*1024)
static Node *nodes;
#define NODE_COUNT 2048
static unsigned count;
static unsigned occupied;
/* Store slot+1 so the zero-initialized table is empty. The mount is checked
 * at lookup, since a tmpfs can shadow an existing name in another mount. */
static u16 heads[NODE_COUNT],links[NODE_COUNT];
static unsigned bucket(const char *path) {
    unsigned h=5381;
    while (*path) {
        unsigned c=(u8)*path++;
        h=h*33+(c>='A' && c<='Z'?c+32:c);
    }
    return h%NODE_COUNT;
}
static void index_node(Node *n) {
    unsigned i=n-nodes,b=bucket(n->path);
    links[i]=heads[b]; heads[b]=i+1;
}
void vfs_name(Node *n,const char *path) {
    unsigned i=n-nodes;
    u16 *link=heads+bucket(n->path);
    while (*link && *link!=i+1) link=links+*link-1;
    CHECK(*link);
    *link=links[i];
    CHECK(strcopy(n->path,PATH_MAX,path));
    if (*path) index_node(n);
}
static struct Record { Node *node; int pid; u16 type; u64 start,end; } records[128];
static Node *add(const char *,enum NodeKind,const void *,size_t);
static Node *ca_bundle;
void set_dns(const char *dns) {
    Node *n=lookup("/etc/resolv.conf",false);
    if (!n) n=add("/etc/resolv.conf",REGULAR,NULL,0);
    if (n) *n=(Node){.path="/etc/resolv.conf",.kind=REGULAR,.data=(const u8 *)dns,.size=strlen(dns),
                     .mode=0100444,.opened=n->opened};
}
/* The mounted root shadows the previous node at the same path. Keep the
 * original tree cached so that unmount exposes it again. */
static Node *mounts[8];
static bool below(const char *path,const char *dir) {
    return starts(path,dir) && path[strlen(dir)]=='/';
}
/* Internal databases use volume_change directly. Protect both the records and
 * their parent directories on the Linux and Windows syscall paths. */
static bool system_database(const char *path,bool subtree) {
#ifndef __aarch64__
    return external_root && (equal(path,SF_SERVICE_DB) || equal(path,SF_REGISTRY_DB) ||
           (subtree && (below(SF_SERVICE_DB,path) || below(SF_REGISTRY_DB,path))));
#else
    (void)path; (void)subtree;
    return false;
#endif
}
#ifndef __aarch64__
int save_database(const char *path,const void *data,size_t bytes) {
    /* An interrupted save may have left a staging file. Only write to a
     * fresh inode, as lwext4 does not enforce O_EXCL on existing files. */
    char temp[PATH_MAX];
    size_t n=strlen(path);
    if (n+6>sizeof(temp)) return -E_INVAL;
    memcpy(temp,path,n);
    memcpy(temp+n,".new0",6);
    for (;temp[n+4]<='9';temp[n+4]++) {
        if (lookup(temp,false)) continue;
        int rc=volume_change(CREATE_FILE,temp,NULL,0600);
        if (rc) return rc;
        Node *node=lookup(temp,false);
        if (!node || !node->disk || volume_write(node,0,data,bytes)!=(i64)bytes) rc=-E_IO;
        else rc=volume_change(RENAME,temp,path,0);
        if (rc) volume_change(REMOVE_FILE,temp,NULL,0);
        return rc;
    }
    return -E_EXIST;
}
#endif
static unsigned tmp_mount(const char *path) {
    unsigned id=0;
    for (unsigned i=0;i<COUNT(mounts);i++) if (mounts[i]) {
        const char *base=mounts[i]->path;
        if (equal(path,base) || below(path,base)) {
            if (!id || strlen(base)>strlen(mounts[id-1]->path)) id=i+1;
        }
    }
    return id;
}
static void unlink_tmp(Node *n) {
    vfs_name(n,"");
    if (!n->opened) { kfree((void *)n->data); n->data=NULL; }
}
int vfs_mount(const char *path,const char *type) {
    if (!permitted(MOUNT_FS) || system_database(path,true)) return -E_ACCES;
    if (!equal(type,"tmpfs")) return -E_INVAL;
    Node *dir=lookup(path,false);
    if (!dir || dir->kind!=DIRECTORY) return -E_NOTDIR;
    if (equal(path,"/")) return -E_BUSY;
    for (unsigned i=0;i<COUNT(mounts);i++)
        if (mounts[i] && (equal(path,mounts[i]->path) || below(mounts[i]->path,path))) return -E_BUSY;
    for (unsigned i=1;i<COUNT(mounts);i++) if (!mounts[i]) {
        Node *root=add(path,DIRECTORY,NULL,0);
        if (!root) return -E_NOMEM;
        root->tmpfs=i+1; root->mode=0041777; mounts[i]=root;
        return 0;
    }
    return -E_NOMEM;
}
int vfs_unmount(const char *path) {
    if (!permitted(MOUNT_FS)) return -E_ACCES;
    unsigned id=tmp_mount(path);
    if (id<=1 || !equal(path,mounts[id-1]->path)) return -E_INVAL;
    for (unsigned i=0;i<COUNT(mounts);i++) if (mounts[i] && below(mounts[i]->path,path)) return -E_BUSY;
    for (unsigned i=0;i<count;i++) if (nodes[i].tmpfs==id && nodes[i].opened) return -E_BUSY;
    mounts[id-1]=NULL;
    for (unsigned i=0;i<count;i++) if (nodes[i].tmpfs==id && nodes[i].path[0]) unlink_tmp(nodes+i);
    return 0;
}
u32 fs_device(const Node *node) {
    if (node->disk) return 252<<8;
    if (node->tmpfs) return 16+node->tmpfs;
    const char *p=node->path;
    if (equal(p,"/proc") || below(p,"/proc")) return 5;
    if (equal(p,"/sys") || below(p,"/sys")) return 6;
    if (equal(p,"/dev/pts") || below(p,"/dev/pts")) return 8;
    if (equal(p,"/dev") || below(p,"/dev")) return 7;
    if (!external_root && (equal(p,"/disk") || below(p,"/disk"))) return 0x301;
    if (!external_root && (equal(p,"/fat") || below(p,"/fat"))) return 0x302;
    return 1;
}
int mount_list(char *buf,bool info) {
    struct Mount { const char *path,*source,*type,*flags; unsigned dev; } list[16];
    unsigned count=0;
    if (!external_root) list[count++]=(struct Mount){"/","rootfs","rootfs","ro",1};
    if (volume_ready) list[count++]=(struct Mount){external_root?"/":"/vol","/dev/vda","ext4","rw",252<<8};
#ifndef __aarch64__
    if (!external_root) {
        list[count++]=(struct Mount){"/disk","/dev/hda1","ext2","ro",0x301};
        list[count++]=(struct Mount){"/fat","/dev/hda2","vfat","ro",0x302};
    }
#endif
    list[count++]=(struct Mount){"/proc","proc","proc","rw",5};
    list[count++]=(struct Mount){"/sys","sysfs","sysfs","ro",6};
    list[count++]=(struct Mount){"/dev","devtmpfs","devtmpfs","rw",7};
    list[count++]=(struct Mount){"/dev/pts","devpts","devpts","rw",8};
    for (unsigned i=0;i<COUNT(mounts);i++) if (mounts[i])
        list[count++]=(struct Mount){mounts[i]->path,"tmpfs","tmpfs","rw",17+i};
    size_t n=0;
    for (unsigned i=0;i<count;i++) {
        struct Mount *m=list+i;
        char path[4*PATH_MAX]; size_t pos=0;
        for (const char *p=m->path;*p;p++) {
            if (*p==' ' || *p=='\t' || *p=='\n' || *p=='\\') pos+=kformat(path+pos,sizeof(path)-pos,"\\%03o",*p);
            else path[pos++]=*p;
        }
        path[pos]=0;
        unsigned parent=0;
        for (unsigned j=1;j<i;j++) if (below(m->path,list[j].path) && strlen(list[j].path)>strlen(list[parent].path)) parent=j;
        if (info) n+=kformat(buf+n,1024,"%u %u %u:%u / %s %s - %s %s %s\n",i+1,i?parent+1:0,
                           m->dev>>8,m->dev&255,path,m->flags,m->type,m->source,m->flags);
        else n+=kformat(buf+n,1024,"%s %s %s %s 0 0\n",m->source,path,m->type,m->flags);
    }
    return n;
}

/* A syscall may borrow several Node pointers (e.g. both ends of a rename).
 * Recycle cold ext entries only between calls. Open descriptions, including
 * mapped files, pin the inode. Boot overlays and tmpfs have no backing copy. */
void vfs_reclaim(void) {
    if (occupied < NODE_COUNT*3/4) return;
    occupied=0;
    for (unsigned i=0;i<count;i++) {
        Node *n=nodes+i;
        if (!n->path[0] && !n->opened) continue;
        if (i && (n->disk || n->transient) && !n->opened && !n->recent) {
            vfs_name(n,"");
            kfree((void *)n->data);
            *n=(Node){0};
            continue;
        }
        n->recent=false;
        occupied++;
    }
}
static Node *add(const char *path, enum NodeKind kind, const void *data, size_t size) {
    unsigned slot=0;
    while (slot<count && (nodes[slot].path[0] || nodes[slot].opened)) slot++;
    if (slot == NODE_COUNT) return NULL;
    Node *node = &nodes[slot];
    *node=(Node){0};
    if (!strcopy(node->path, sizeof(node->path), path)) return NULL;
    node->kind = kind;
    node->data = data;
    node->size = size;
    node->mode = kind == DIRECTORY ? 0040555 : kind == REGULAR || kind == PROC || kind == FREE_PAGES ? 0100555 :
                 kind == TMPFILE ? 0100666 : 0020666;
    if (slot==count) count++;
    index_node(node);
    occupied++;
    return node;
}
Node *vfs_pseudo(const char *path,enum NodeKind kind,const void *data,size_t size) {
    Node *node=add(path,kind,data,size);
    if (!node) return NULL;
    node->mode=kind==DIRECTORY?0040555:kind==SYMLINK?0120777:0100444;
    return node;
}
static u32 parse_hex(const u8 *p) {
    u32 value = 0;
    for (int i = 0; i < 8; i++) {
        unsigned c = p[i];
        CHECK((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'));
        value = value * 16 + (c >= 'a' ? c - 'a' + 10 : c - '0');
    }
    return value;
}
static void unpack(const u8 *base, size_t size) {
    size_t pos = 0;
    for (;;) {
        CHECK(pos + 110 <= size && !memcmp(base + pos, "070701", 6));
        u32 mode = parse_hex(base + pos + 14), len = parse_hex(base + pos + 54);
        u32 namesz = parse_hex(base + pos + 94);
        pos += 110;
        CHECK(namesz && namesz < PATH_MAX && pos + namesz <= size && !base[pos + namesz - 1]);
        const char *name = (const char *)(base + pos);
        if (equal(name, "TRAILER!!!")) break;
        char path[PATH_MAX] = "/";
        CHECK(strcopy(path + 1, sizeof(path) - 1, name));
        pos = ROUND(pos + namesz, 4ull);
        CHECK(pos + len <= size);
        /* Back writable drive directories with the mounted volume. Runtime
         * files themselves come from the kernel disk on every boot. */
        enum NodeKind kind=(mode&0170000)==0040000?DIRECTORY:(mode&0170000)==0120000?SYMLINK:REGULAR;
        if (external_root && kind!=REGULAR && (equal(path,"/Windows") || below(path,"/Windows") ||
                equal(path,"/root") || below(path,"/root"))) {
            Node *entry=lookup(path,false);
            if (!entry && kind==DIRECTORY) volume_change(MKDIR,path,NULL,(mode&0777)|0200);
            if (!entry && kind==SYMLINK && len<PATH_MAX) {
                char target[PATH_MAX];
                memcpy(target,base+pos,len); target[len]=0;
                volume_change(SYM,path,target,0);
            }
            if (entry || lookup(path,false)) { pos=ROUND(pos+len,4ull); continue; }
        }
        Node *n = add(path,kind,base+pos,len);
        CHECK(n);
        n->mode = mode;
        pos = ROUND(pos + len, 4ull);
    }
}
void vfs_init(void) {
    nodes=kmalloc(NODE_COUNT*sizeof(Node));
    CHECK(nodes);
#ifdef __aarch64__
    volume_init();
    extern const u8 __archive[],__archive_end[];
    const u8 *archive=__archive;
    size_t length=__archive_end-__archive;
#else
    ext2_init();
    fat32_init();
    volume_init();
    void *archive;
    size_t length;
    CHECK(sfpkg_boot(&archive,&length) || ext2_read_file("boot/initramfs.cpio", &archive, &length, false));
#endif
    external_root=length>=110 && parse_hex((const u8 *)archive+94)==8 && !memcmp((u8 *)archive+110,".sfroot",8);
    if (external_root) {
        CHECK(volume_ready && lookup("/",false));
        unpack(archive,length);
        logstr("[vfs] external root mounted on /\n");
    } else {
        add("/", DIRECTORY, NULL, 0);
        unpack(archive,length);
        if (volume_ready) CHECK(lookup("/vol",false));
    }
    Node *bundle=lookup("/.sfca",false);
    if (bundle && !bundle->disk && !lookup("/etc/ssl/certs/ca-certificates.crt",false) &&
        !lookup("/etc/ssl/cert.pem",false)) {
        const char *parents[]={"/etc","/etc/ssl","/etc/ssl/certs"};
        for (unsigned i=0;i<COUNT(parents);i++) if (!lookup(parents[i],false)) {
            if (external_root) volume_change(MKDIR,parents[i],NULL,0755);
            else add(parents[i],DIRECTORY,NULL,0);
        }
        ca_bundle=bundle;
        logstr("[tls] public CA fallback available\n");
    }
    const char *dirs[] = {"/dev", "/proc", "/sys", "/sys/kernel", "/tmp", "/disk", "/fat", "/mnt"};
    for (size_t i = 0; i < COUNT(dirs); i++) add(dirs[i], DIRECTORY, NULL, 0);
    mounts[0]=lookup("/tmp",false);
    mounts[0]->tmpfs=1; mounts[0]->mode=0041777;
    if (!external_root) vfs_mount("/root/AppData/Local/Temp","tmpfs");
    add("/dev/pts",DIRECTORY,NULL,0);
    add("/dev/ptmx",PTMX,NULL,0)->rdev=0x502;
    add("/dev/console", CONSOLE, NULL, 0)->rdev=0x501;
    add("/dev/tty",CONSOLE,NULL,0)->rdev=0x500;
    add("/dev/ttyS0",CONSOLE,NULL,0)->rdev=0x440;
    for (unsigned i=0;i<TTY_COUNT;i++) {
        char name[]="/dev/tty1"; name[8]+=i;
        add(name,CONSOLE,NULL,0)->rdev=0x401+i;
    }
    add("/dev/urandom",RANDOM,NULL,0)->rdev=0x109;
    add("/dev/random",RANDOM,NULL,0)->rdev=0x108;
    add("/dev/null",NULLDEV,NULL,0)->rdev=0x103;
    add("/dev/zero",ZERO,NULL,0)->rdev=0x105;
    add("/dev/full",FULLDEV,NULL,0)->rdev=0x107;
    add("/dev/shm",DIRECTORY,NULL,0);
    vfs_mount("/dev/shm","tmpfs");
    proc_init();
    logstr("[vfs] dev, proc, sys, tmp mounted\n");
}
Node *devpts_add(unsigned index) {
    char name[24]="/dev/pts/";
    digits(name+9,index,10,0);
    Node *n=add(name,PTS,NULL,0);
    if (n) { n->ino=index; n->mode=0020620; n->rdev=(136<<8)|index; }
    return n;
}
void invalidate_inode(u32 ino) {
    for (unsigned i=0;i<count;i++) {
        Node *n=nodes+i;
        if (!n->disk || n->ino!=ino || !n->links || (!*n->path && !n->opened)) continue;
        volume_stat(n);
        kfree((void *)n->data); n->data=NULL; n->capacity=0;
    }
}
/* A removed name can still have open descriptions. While any hard link is
 * left, they address the live inode. lwext4 frees it on the last unlink, so
 * cache its contents before that operation and keep one shared copy. */
static Node *detached_alias(Node *node) {
    for (unsigned i=0;i<count;i++) {
        Node *n=nodes+i;
        if (n!=node && !*n->path && n->opened && same_file(n,node)) return n;
    }
    return NULL;
}
bool prepare_unlink(Node *node) {
    return node->kind!=REGULAR || node->links>1 || (!node->opened && !detached_alias(node)) || node_load(node);
}
void unlink_disk(Node *node) {
    Node *old=detached_alias(node);
    if (old) {
        while (old->opened) {
            Object *o=old->opened;
            old->opened=o->next_file;
            o->node=node; o->next_file=node->opened; node->opened=o;
        }
        for (unsigned i=0;i<COUNT(records);i++) if (records[i].node==old) records[i].node=node;
        kfree((void *)old->data); *old=(Node){0};
    }
    vfs_name(node,"");
    if (node->kind==DIRECTORY) node->links=0;
    else if (node->links) node->links--;
    if (node->links) invalidate_inode(node->ino);
    if (!node->opened) { kfree((void *)node->data); node->data=NULL; }
}
Node *lookup(const char *path, bool fold) {
    if (!*path) return NULL;
    unsigned mount=tmp_mount(path);
    bool proc=!mount && starts(path,"/proc/") && path[6]>='0' && path[6]<='9';
    for (unsigned id=heads[bucket(path)];id;id=links[id-1]) {
        unsigned i=id-1;
        if (nodes[i].tmpfs==mount && (fold ? iequal(nodes[i].path, path) : equal(nodes[i].path, path))) {
            nodes[i].recent=true;
            return proc?proc_lookup(path,nodes+i):&nodes[i];
        }
    }
    if (mount) return NULL;
    if (proc) return proc_lookup(path,NULL);
    if (ca_bundle && (equal(path,"/etc/ssl/certs/ca-certificates.crt") || equal(path,"/etc/ssl/cert.pem"))) {
        Node check={0};
        strcopy(check.path,PATH_MAX,path);
        if (!disk_path(path) || !volume_stat(&check)) return ca_bundle;
    }
    if (disk_path(path)) {
        Node temp={0};
        if (!strcopy(temp.path,PATH_MAX,path) || !volume_stat(&temp)) return NULL;
        Node *n=add(path,temp.kind,NULL,0);
        if (n) { temp.recent=true; *n=temp; }
        return n;
    }
#ifndef __aarch64__
    bool fat = starts(path,"/fat/");
    if (fat || starts(path, "/disk/")) {
        void *data;
        size_t len;
        if (fat ? fat32_read_file(path+5,&data,&len) : ext2_read_file(path+6,&data,&len,fold)) {
            Node *n = add(path, REGULAR, data, len);
            if (!n) kfree(data);
            return n;
        }
    }
#endif
    return NULL;
}
int link_target(const char *name,char *out) {
    Node *n=lookup(name,false);
    if (!n) return -E_NOENT;
    if (n->kind!=SYMLINK) return -E_INVAL;
    if (n->transient || equal(name,"/proc/self") || equal(name,"/proc/thread-self")) return proc_link(n,out);
    if (n->disk) return volume_link(name,out);
    if (n->size>=PATH_MAX) return -36;
    memcpy(out,n->data,n->size); out[n->size]=0;
    return n->size;
}
/* Resolve each component before processing '..'. A symlink is relative to its parent. */
int resolve_path(const char *base,const char *src,char *path,bool follow) {
    char pending[PATH_MAX],target[PATH_MAX];
    if (!*src) return -E_NOENT;
    if (!strcopy(pending,sizeof(pending),src) || !strcopy(path,PATH_MAX,*src=='/'?"/":base)) return -36;
    unsigned hops=0;
    char *p=pending;
    while (*p) {
        while (*p=='/') p++;
        char *start=p;
        while (*p && *p!='/') p++;
        size_t len=p-start,old=strlen(path),pos=old;
        if (!len || (len==1 && *start=='.')) continue;
        if (len==2 && !memcmp(start,"..",2)) {
            while (pos>1 && path[--pos]!='/') {}
            path[pos]=0; continue;
        }
        if (pos+len+(pos!=1)>=PATH_MAX) return -36;
        if (pos!=1) path[pos++]='/';
        memcpy(path+pos,start,len); path[pos+len]=0;
        if (!follow && !*p) break;
        Node *n=lookup(path,false);
        if (n && n->kind==SYMLINK) {
            if (++hops>40) return -40;
            int size=link_target(path,target);
            if (size<0) return size;
            if (!strcopy(target+size,PATH_MAX-size,p)) return -36;
            strcopy(pending,PATH_MAX,target); p=pending;
            path[*p=='/'?1:old]=0;
        } else if (n && *p && n->kind!=DIRECTORY) return -E_NOTDIR;
        else if (n && *p && !node_access(n,1)) return -E_ACCES;
        else if (!n && *p && (tmp_mount(path) || disk_path(path))) return -E_NOENT;
    }
    return 0;
}
static int tmp_parent(const char *path) {
    char parent[PATH_MAX];
    size_t len=strlen(path);
    while (len && path[len-1]!='/') len--;
    if (len<=1) return -E_INVAL;
    memcpy(parent,path,len-1); parent[len-1]=0;
    Node *dir=lookup(parent,false);
    return !dir?-E_NOENT:dir->kind==DIRECTORY?0:-E_NOTDIR;
}
/* Open files and section writeback use the cached path, even after a parent
 * directory moves. Check every suffix before committing the rename. */
static int rename_children(const char *src,const char *dst,unsigned mount,bool apply) {
    size_t from=strlen(src),to=strlen(dst);
    for (unsigned i=0;i<count;i++) {
        Node *child=nodes+i;
        if (!below(child->path,src)) continue;
        if (child->tmpfs!=mount || (!mount && !child->disk)) return -E_BUSY;
        if (to+strlen(child->path+from)>=PATH_MAX) return -36;
        if (apply) {
            char path[PATH_MAX]; memcpy(path,dst,to); strcopy(path+to,PATH_MAX-to,child->path+from);
            vfs_name(child,path);
        }
    }
    return 0;
}
static int tmp_rename(Node *n,Node *old,const char *dst) {
    int rc=tmp_parent(dst); if (rc) return rc;
    if (old) {
        if (old->kind==DIRECTORY && n->kind!=DIRECTORY) return -E_ISDIR;
        if (old->kind!=DIRECTORY && n->kind==DIRECTORY) return -E_NOTDIR;
        if (old->kind==DIRECTORY && vfs_child(old,0)) return -E_NOTEMPTY;
    }
    if (old) unlink_tmp(old);
    vfs_name(n,dst); return 0;
}
static int reserve_memory(Node *n,u64 end) {
    if (end>(n->disk?SECTION_LIMIT:TMP_MAX)) return -E_FBIG;
    if (end<=n->capacity) return 0;
    size_t capacity=PAGE;
    while (capacity<end) capacity*=2;
    void *data=kmalloc(capacity);
    if (!data) return -E_NOMEM;
    if (n->size) memcpy(data,n->data,n->size);
    kfree((void *)n->data);
    n->data=data; n->capacity=capacity;
    return 0;
}
int vfs_setattr(Node *n,enum Attribute attr,u64 a,u64 b) {
    if (current && current->cred.uid[1]) {
        if (attr==TRUNCATE) { if (!node_access(n,2)) return -E_ACCES; }
        else if (n->uid!=current->cred.uid[1] || (attr==CHOWN && (a!=n->uid || b!=n->gid))) return -E_PERM;
    }
    if (n->disk && (!permitted(DISK_WRITE) || system_database(n->path,false))) return -E_ACCES;
    if (!n->disk && !n->tmpfs) return -E_ROFS;
    if (attr==TRUNCATE) {
        if (n->kind==DIRECTORY) return -E_ISDIR;
        if ((n->kind!=REGULAR && n->kind!=TMPFILE) || (i64)a<0) return -E_INVAL;
        if (section_busy(n,a)) return -E_BUSY;
    }
    size_t old=n->size;
    if (n->disk && n->links) {
        int rc=volume_setattr(n,attr,a,b);
        if (rc) return rc;
    } else switch (attr) {
    case CHMOD: n->mode=(n->mode&0170000)|(a&07777); break;
    case CHOWN: n->uid=a; n->gid=b; break;
    case TIMES: n->atime=a; n->mtime=b; break;
    case TRUNCATE: {
        int rc=reserve_memory(n,a); if (rc) return rc;
        if (a>old) memset((void *)(n->data+old),0,a-old);
        n->size=a; n->mtime=boot_time+ticks/HZ;
        break;
    }
    }
    if (attr==TRUNCATE && a>old) section_update(n,old,NULL,a-old);
    inotify_event(n->path,attr==TRUNCATE?2:4,n->kind==DIRECTORY);
    return 0;
}
static bool can_modify(const char *path) {
    char parent[PATH_MAX];
    if (!strcopy(parent,sizeof(parent),path)) return false;
    size_t len=strlen(parent);
    while (len>1 && parent[--len]!='/') {}
    parent[len?len:1]=0;
    Node *dir=lookup(parent,false);
    if (!dir || !node_access(dir,3)) return false;
    if (!(dir->mode&01000) || dir->uid==current->cred.uid[1]) return true;
    Node *n=lookup(path,false);
    return !n || n->uid==current->cred.uid[1];
}
int vfs_change(enum Mutation op,const char *path,const char *dst,u64 mode) {
    if (current && current->cred.uid[1] && (!can_modify(path) || (dst && op!=SYM && !can_modify(dst)))) return -E_ACCES;
    if (system_database(path,op==RENAME || op==RMDIR) ||
        (dst && op!=SYM && system_database(dst,op==RENAME))) return -E_ACCES;
    unsigned id=tmp_mount(path);
    if (dst && op!=SYM && tmp_mount(dst)!=id) return -E_XDEV;
    Node *n=id || op==REMOVE_FILE || op==RENAME?lookup(path,false):NULL;
    if (op==REMOVE_FILE && section_delete_busy(n)) return -E_BUSY;
    if (op==RENAME) {
        if (!id && !permitted(DISK_WRITE)) return -E_ACCES;
        if (!n) return -E_NOENT;
        if (id && (n==mounts[id-1] || equal(dst,mounts[id-1]->path))) return -E_BUSY;
        Node *old=lookup(dst,false);
        if (old && same_file(n,old)) return 0;
        if (section_delete_busy(old)) return -E_BUSY;
        if (below(dst,path)) return -E_INVAL;
        bool dir=n->kind==DIRECTORY;
        int rc=dir?rename_children(path,dst,id,false):0;
        if (rc) return rc;
        rc=id?tmp_rename(n,old,dst):volume_change(op,path,dst,mode);
        if (!rc && dir) rename_children(path,dst,id,true);
        return rc;
    }
    if (!id) return permitted(DISK_WRITE)?volume_change(op,path,dst,mode):-E_ACCES;
    if (op==CREATE_FILE || op==MKDIR || op==SYM) {
        if (n) return -E_EXIST;
        int rc=tmp_parent(path); if (rc) return rc;
        enum NodeKind kind=op==MKDIR?DIRECTORY:op==SYM?SYMLINK:TMPFILE;
        size_t size=op==SYM?strlen(dst):0;
        void *data=op==SYM?kmalloc(size+1):NULL;
        if (!data && op==SYM) return -E_NOMEM;
        if (op==SYM) memcpy(data,dst,size+1);
        n=add(path,kind,data,size);
        if (!n) { kfree(data); return -E_NOMEM; }
        n->tmpfs=id;
        n->uid=current->cred.uid[1]; n->gid=current->cred.gid[1];
        n->mode=op==SYM?0120777:(op==MKDIR?0040000:0100000)|(mode&07777);
        return 0;
    }
    if (!n) return -E_NOENT;
    if (n==mounts[id-1] || (dst && equal(dst,mounts[id-1]->path))) return -E_BUSY;
    if (op==RMDIR || op==REMOVE_FILE) {
        if (n->kind==DIRECTORY && vfs_child(n,0)) return -E_NOTEMPTY;
        unlink_tmp(n); return 0;
    }
    return -E_OPNOTSUPP;
}
Node *vfs_child(const Node *dir, unsigned index) {
    size_t n = strlen(dir->path);
    for (unsigned i = 1; i < count; ++i) {
        if (nodes[i].transient || (dir->disk && nodes[i].disk)) continue;
        const char *p = nodes[i].path;
        if (!starts(p, dir->path)) continue;
        p += n;
        if (n != 1 && *p++ != '/') continue;
        if (!*p) continue;
        while (*p && *p != '/') p++;
        if (!*p && nodes[i].tmpfs==tmp_mount(nodes[i].path) && index-- == 0) return &nodes[i];
    }
    return NULL;
}
/* Append boot-disk overlays after ext's last entry, sharing the cursor
 * between Linux getdents and Windows FindNextFile. */
int vfs_item(const Node *dir,u64 *off,char *name,u64 *inode,u8 *kind) {
    if (!*dir->path) return 0;
    if (dir->transient) return proc_item(dir,off,name,inode,kind);
    const u64 overlay=1ull<<60;
    if (equal(dir->path,"/proc") && *off<overlay) {
        int rc=proc_pid_item(off,name,inode,kind);
        if (rc) return rc;
        *off=overlay;
    }
    bool merged=dir->disk && (equal(dir->path,"/run") || equal(dir->path,"/run/udev") ||
                              equal(dir->path,"/run/udev/data") || equal(dir->path,"/Windows/Apps") || equal(dir->path,"/Windows/System32") ||
                              equal(dir->path,"/Windows/SysWOW64"));
    while (dir->disk && *off<overlay) {
        unsigned ino,type;
        int rc=volume_item(dir->path,off,name,&ino,&type);
        if (rc<0) return rc;
        if (rc==0 || *off==UINT64_MAX) *off=merged?overlay:UINT64_MAX;
        if (!rc) break;
        if (merged) {
            size_t n=strlen(dir->path);
            for (unsigned i=0;i<count;i++) {
                Node *child=nodes+i;
                if (!child->disk && below(child->path,dir->path) && equal(child->path+n+1,name)) {
                    rc=0; break;
                }
            }
            if (!rc) continue;
        }
        *inode=ino; *kind=type; return rc;
    }
    if (*off==UINT64_MAX || (dir->disk && !merged)) return 0;
    Node *node;
    if (dir->tmpfs) {
        /* A scan may unlink every entry it returns. Use stable slot numbers
         * so removing earlier entries never skips the next batch. */
        size_t len=strlen(dir->path);
        for (;;) {
            if (*off>=count) return 0;
            node=nodes+(*off)++;
            if (node->tmpfs!=dir->tmpfs || !below(node->path,dir->path)) continue;
            const char *p=node->path+len+1;
            while (*p && *p!='/') p++;
            if (!*p) break;
        }
    } else {
        node=vfs_child(dir,*off&(overlay-1));
        (*off)++;
    }
    if (!node) return 0;
    const char *part=node->path+strlen(dir->path);
    if (*part=='/') ++part;
    strcopy(name,256,part);
    *inode=(u64)node/sizeof(Node); *kind=(node->mode>>12)&15;
    return strlen(name);
}
u32 node_id(const Node *node) {
    return node->disk?node->ino:0x80000000u+(u32)(node-nodes);
}
bool same_file(const Node *a,const Node *b) {
    return a==b || (a->disk && b->disk && a->links && b->links && a->ino==b->ino);
}
/* Check the entry both when accepting a disposition and when committing it.
 * A close may run in another process, e.g. after handle inheritance. The
 * caller setting the disposition must hold the disk-write permission. */
static int removable(Node *node) {
    bool dir=node->kind==DIRECTORY;
    if (!*node->path || lookup(node->path,false)!=node) return -E_NOENT;
    if ((!node->disk && !node->tmpfs) || system_database(node->path,dir) ||
        (node->tmpfs && node==mounts[node->tmpfs-1]) || equal(node->path,"/") ||
        equal(node->path,"/Windows")) return -E_ACCES;
    if (section_busy(node,0)) return -E_BUSY;
    if (dir) {
        u64 off=0,ino; u8 type; char name[256]; int rc;
        while ((rc=vfs_item(node,&off,name,&ino,&type))>0)
            if (!equal(name,".") && !equal(name,"..")) return -E_NOTEMPTY;
        if (rc<0) return rc;
    }
    return 0;
}
int vfs_can_delete(Node *node,bool ignore_readonly) {
    if (node->disk && !permitted(DISK_WRITE)) return -E_ACCES;
    if (!ignore_readonly && !(node->mode&0222) && node->kind!=DIRECTORY) return -E_ACCES;
    return removable(node);
}
static void close_file(Object *o) {
    Node *node=o->node;
    if (o->delete_on_close) node->delete_pending=true;
    Object **link=&node->opened;
    while (*link!=o) link=&(*link)->next_file;
    *link=o->next_file;
    if (node->kind==PTMX || node->kind==PTS) tty_close(o);
    if ((o->posix_delete || (node->delete_pending && !node->opened)) && !removable(node)) {
        if (node->tmpfs) unlink_tmp(node);
        else volume_change(node->kind==DIRECTORY?RMDIR:REMOVE_FILE,node->path,NULL,0);
    }
    if (!node->opened) {
        node->delete_pending=false;
        if (!*node->path) { kfree((void *)node->data); node->data=NULL; }
    }
}
/* LockFileEx identifies a byte range by the open file description. A dup
 * shares the lock, a new open of the same inode competes for it. */
static struct RangeLock { Object *file; u64 begin,end; bool exclusive; } ranges[128];
int range_lock(Object *file,u64 begin,u64 size,unsigned mode) {
    if (!size || size>UINT64_MAX-begin) return -E_INVAL;
    struct RangeLock *free=NULL;
    for (unsigned i=0;i<COUNT(ranges);i++) {
        struct RangeLock *r=&ranges[i];
        if (!r->file) { free=r; continue; }
        if (!mode) {
            if (r->file==file && r->begin==begin && r->end==begin+size) { r->file=NULL; return 0; }
            continue;
        }
        if (begin<r->end && r->begin<begin+size && (mode==2 || r->exclusive) &&
            same_file(file->node,r->file->node)) return -E_AGAIN;
    }
    if (!mode) return -E_NOENT;
    if (!free) return -E_NOLCK;
    *free=(struct RangeLock){file,begin,begin+size,mode==2}; return 0;
}
/* POSIX locks belong to the process. Closing any descriptor for this inode
 * releases that process's ranges, including the SQLite WAL lock bytes. */
void unlock_records(int pid,Node *node) {
    for (unsigned i=0;i<COUNT(records);i++) {
        struct Record *r=records+i;
        if (r->pid==pid && (!node || same_file(node,r->node))) r->pid=0;
    }
}
i64 record_lock(Object *o,int cmd,u64 ptr) {
    struct { u16 type,whence; i64 start,len; int pid; } req;
    if (o->type!=FILE_OBJ) return -E_BADF;
    if (!copyin(&req,ptr,sizeof(req))) return -E_FAULT;
    if (req.type>2 || req.whence>2 || (req.type==2 && cmd==5)) return -E_INVAL;
    if (cmd!=5 && req.type!=2 && (o->flags&3)==(req.type?0:1)) return -E_BADF;
    i64 base=req.whence==1?o->pos:req.whence==2?o->node->size:0,at;
    if (__builtin_add_overflow(base,req.start,&at) || at<0) return -E_INVAL;
    u64 start=at,end=req.len?(u64)at+req.len:UINT64_MAX;
    if (req.len && end>(1ull<<63)) return -E_INVAL;
    if (req.len<0) { start=end; end=at; }
    if (start>=end) return -E_INVAL;
    struct Record *conflict=NULL;
    for (unsigned i=0;i<COUNT(records);i++) {
        struct Record *r=records+i;
        if (!r->pid || !same_file(r->node,o->node)) continue;
        if (r->pid==current->pid) {
            if (cmd!=5 && r->type==req.type && r->end>=start && r->start<=end) {
                start=MIN(start,r->start);
                if (end<r->end) end=r->end;
            }
            continue;
        }
        if (req.type==2 || (!r->type && !req.type) || r->end<=start || r->start>=end) continue;
        if (cmd!=5) return cmd==7?io_wait(0):-E_AGAIN;
        if (!conflict || conflict->start>r->start) conflict=r;
    }
    if (cmd==5) {
        req.type=conflict?conflict->type:2;
        if (conflict) {
            req.pid=conflict->pid; req.whence=0; req.start=conflict->start;
            req.len=conflict->end==UINT64_MAX?0:conflict->end-conflict->start;
        }
        return copyout(ptr,&req,sizeof(req))?0:-E_FAULT;
    }
    /* Build the replacement first so an upgrade that needs to split an
     * existing range can fail without dropping any old locks. */
    struct Record *next=kmalloc(sizeof(records)+2*sizeof(*records));
    if (!next) return -E_NOMEM;
    unsigned n=0;
    for (unsigned i=0;i<COUNT(records);i++) {
        struct Record r=records[i];
        if (!r.pid) continue;
        if (r.pid!=current->pid || r.end<=start || r.start>=end || !same_file(r.node,o->node)) {
            next[n++]=r; continue;
        }
        if (r.start<start) { next[n]=r; next[n++].end=start; }
        if (r.end>end) { next[n]=r; next[n++].start=end; }
    }
    if (req.type!=2) next[n++]=(struct Record){o->node,current->pid,req.type,start,end};
    if (n<=COUNT(records)) {
        memcpy(records,next,n*sizeof(*records));
        memset(records+n,0,sizeof(records)-n*sizeof(*records));
    }
    kfree(next);
    return n<=COUNT(records)?0:-E_NOLCK;
}
/* BSD locks belong to an open description, shared by fork and dup. */
static Object *locks;
static void release_lock(Object *o) {
    if (!o->flock) return;
    Object **p=&locks;
    while (*p!=o) p=&(*p)->lock_next;
    *p=o->lock_next; o->lock_next=NULL; o->flock=0;
}
i64 file_lock(int fd,unsigned op) {
    Object *o=object(fd,FILE_OBJ);
    if (!o) return -E_BADF;
    unsigned mode=op&~4u;
    if (mode!=1 && mode!=2 && mode!=8) return -E_INVAL;
    if (o->flock==mode) return 0;
    release_lock(o);
    if (mode==8) return 0;
    for (Object *p=locks;p;p=p->lock_next) {
        if (same_file(p->node,o->node) && (p->flock==2 || mode==2)) return op&4?-E_AGAIN:io_wait(0);
    }
    o->flock=mode; o->lock_next=locks; locks=o; return 0;
}
void object_put(Object *o) {
    if (!o || --o->refs) return;
    if (o->watches || o->type==EPOLL_OBJ) poll_release(o);
    kfree(o->nt_name);
    if (o->type==FILE_OBJ) for (unsigned i=0;i<COUNT(ranges);i++) if (ranges[i].file==o) ranges[i].file=NULL;
    release_lock(o);
    if (o->type==SOCK_OBJ) socket_free(o->private);
    if (o->type==NOTIFY_OBJ && o->private) inotify_release(o);
    if (o->type==MEMFD_OBJ && o->private) {
        Memfd *file=o->private;
        memfd_resize(o,0); kfree(file->pages); kfree(file);
    }
    if (o->type==AFD_OBJ) { object_put(o->completion); kfree(o->private); }
    if (o->type==EPOLL_OBJ || o->type==PORT_OBJ || o->type==SNAPSHOT_OBJ) kfree(o->private);
    if (o->type==SECTION_OBJ) section_release(o->section);
#ifndef __aarch64__
    if (o->type==SERVICE_OBJ) scm_release(o->id);
#endif
    if (o->type==FILE_OBJ && o->node) close_file(o);
    if (o->type==PIPE_OBJ && o->pipe && !--o->pipe->ends) kfree(o->pipe);
#ifndef __aarch64__
    if (o->type == WINDOW_OBJ) {
        if (o->window && o->window->visible) paint_window(o->window,false);
        if (o->window) {
            kfree(o->window->pixels); kfree(o->window->children);
            for (unsigned i=0;i<SF_CONTROL_COUNT;i++) kfree(o->window->items[i]);
        }
        kfree(o->window);
    }
#endif
    kfree(o);
}
Files *files_create(Files *src) {
    Files *f = kmalloc(sizeof(*f));
    if (!f) return NULL;
    if (src) {
        *f = *src;
        for (int i = 0; i < MAX_FD; ++i) if (f->slot[i]) f->slot[i]->refs++;
    }
    f->refs = 1;
    return f;
}
void files_release(Files *f) {
    if (!f || --f->refs) return;
    for (int i = 0; i < MAX_FD; i++) object_put(f->slot[i]);
    kfree(f);
}
Object *object(int fd, enum ObjectKind kind) {
    if ((unsigned)fd >= MAX_FD) return NULL;
    Object *o = current->files->slot[fd];
    return o && o->type == kind ? o : NULL;
}
int share_object(Object *o) {
    Files *f = current->files;
    /* The PE CRT maps descriptors 0..2 directly to the startup streams.
     * Missing streams must never alias a later file or pipe. */
    for (int i = current->abi==WINDOWS?3:0; i < MAX_FD; i++) {
        if (f->slot[i]) continue;
        f->slot[i] = o;
        o->refs++;
        return i;
    }
    return -E_MFILE;
}
int install(enum ObjectKind kind, int id) {
    Object *o = kmalloc(sizeof(*o));
    if (!o) return -E_NOMEM;
    *o = (Object){.type = kind, .id = id};
    int fd=share_object(o);
    if (fd<0) kfree(o);
    return fd;
}
int open_file(const char *path, unsigned flags, bool fold) {
    Node *node = lookup(path, fold);
    if (node && (flags & 0xc0) == 0xc0) return -E_EXIST;
    if (!node && (flags & 64)) {
        int rc=vfs_change(CREATE_FILE,path,NULL,0644);
        if (rc) return rc;
        node=lookup(path,false);
    }
    if (!node) return -E_NOENT;
    if (!(flags&0x200000) && !node_access(node,((flags&3)!=1?4:0)|((flags&(3|512))?2:0))) return -E_ACCES;
    if (node->disk && (flags&(3|512)) && (!permitted(DISK_WRITE) || system_database(node->path,false))) return -E_ACCES;
    if ((flags & 65536) && node->kind != DIRECTORY) return -E_NOTDIR;
    if ((flags & 3) && node->kind==DIRECTORY) return -E_ISDIR;
    if ((flags & 3) && !(node->mode & 0222) && !node->disk) return -E_ROFS;
    if ((flags&512) && (node->disk || node->kind==TMPFILE)) {
        int rc=vfs_setattr(node,TRUNCATE,0,0);
        if (rc) return rc;
    }
    int fd = install(FILE_OBJ, 0);
    if (fd < 0) return fd;
    Object *o = object(fd, FILE_OBJ);
    o->node = node;
    o->flags = flags;
    if (is_tty(node)) {
        int rc=tty_open(o);
        if (rc) { o->node=NULL; close_fd(fd); return rc; }
        node=o->node; /* /dev/tty can refer to the session's PTY slave. */
    }
    o->next_file=node->opened; node->opened=o;
    if (flags & 0x80000) current->files->cloexec |= 1ull << fd;
    return fd;
}
int close_fd(int fd) {
    Files *f = current->files;
    if ((unsigned)fd >= MAX_FD || !f->slot[fd]) return -E_BADF;
    if (f->slot[fd]->type==FILE_OBJ && f->slot[fd]->node) unlock_records(current->pid,f->slot[fd]->node);
    object_put(f->slot[fd]);
    f->slot[fd] = NULL;
    f->handle_flags[fd] = 0;
    f->console[fd] = 0;
    f->access[fd] = 0;
    f->cloexec &= ~(1ull << fd);
    return 0;
}
int pipe_create(u64 dst,int flags) {
    if (!vm_check(current->vm,dst,8,RW)) return -E_FAULT;
    Pipe *p=kmalloc(sizeof(*p));
    if (!p) return -E_NOMEM;
    int fd[2];
    for (int i=0;i<2;i++) {
        fd[i]=install(PIPE_OBJ,0);
        if (fd[i]<0) { if (i) close_fd(fd[0]); else kfree(p); return fd[i]; }
        Object *o=object(fd[i],PIPE_OBJ);
        o->pipe=p; p->ends++; o->flags=i|(flags&2048);
        if (flags&0x80000) current->files->cloexec|=1ull<<fd[i];
    }
    copyout(dst,fd,8); return 0;
}
static i64 pipe_io(Object *o,u64 ptr,size_t n,bool write) {
    if ((o->flags&1)!=write) return -E_BADF;
    Pipe *p=o->pipe;
    if (!n) return 0;
    if (write && p->ends<2) { if (current->abi==LINUX) send_signal(current->tid,13); return -32; }
    size_t count=MIN(n,write?sizeof(p->data)-p->used:p->used);
    if (!count) return p->ends==1 ? 0 : io_wait(o->flags);
    if (!vm_check(current->vm,ptr,count,write?0:RW)) return -E_FAULT;
    for (size_t i=0;i<count;i++) {
        if (write) p->data[(p->head+p->used++)%sizeof(p->data)]=((u8 *)ptr)[i];
        else { ((u8 *)ptr)[i]=p->data[p->head++%sizeof(p->data)]; p->used--; }
    }
    return count;
}
#ifndef __aarch64__
i64 random_bytes(u64 dst,size_t n) {
    if (!n) return 0;
    if (!vm_check(current->vm,dst,n,RW)) return -E_FAULT;
    u32 features;
    u32 leaf=1;
    __asm__ volatile("cpuid":"=c"(features),"+a"(leaf)::"ebx","edx");
    if (!(features&(1u<<30))) return -E_IO;
    for (size_t i=0;i<n;i+=8) {
        u64 bits; bool ok;
        unsigned tries=10;
        do { __asm__ volatile("rdrand %0":"=r"(bits),"=@ccc"(ok)); } while (!ok && --tries);
        if (!ok) return -E_IO;
        memcpy((void *)(dst+i),&bits,MIN(n-i,8));
    }
    return n;
}
#endif
i64 file_read(int fd, u64 dst, size_t n, u64 *offset) {
    Object *notify=object(fd,NOTIFY_OBJ);
    if (notify) return offset?-E_SPIPE:inotify_read(notify,dst,n);
    Object *timer=object(fd,TIMER_OBJ);
    if (timer) {
        if (offset) return -E_SPIPE;
        if (n<8) return -E_INVAL;
        u64 count=timer_expirations(timer);
        if (!count) return io_wait(timer->flags);
        if (!copyout(dst,&count,sizeof(count))) return -E_FAULT;
        timer->timer.deadline=timer->timer.interval?timer->timer.deadline+count*timer->timer.interval:0;
        return sizeof(count);
    }
    Object *event=object(fd,COUNTER_OBJ);
    if (event) {
        if (n<8) return -E_INVAL;
        if (!event->pos) return io_wait(event->flags);
        u64 value=event->id?1:event->pos;
        if (!copyout(dst,&value,8)) return -E_FAULT;
        event->pos-=value; return 8;
    }
    Object *mem=object(fd,MEMFD_OBJ);
    if (mem) return memfd_io(mem,dst,n,offset,false);
    Object *sock=object(fd,SOCK_OBJ);
    if (sock) return socket_io(sock,dst,n,false,0,0,0);
    Object *pipe=object(fd,PIPE_OBJ);
    if (pipe) return pipe_io(pipe,dst,n,false);
    Object *o = object(fd, FILE_OBJ);
    if (!o || (o->flags & 3) == 1) return -E_BADF;
    Node *node = o->node;
    if (is_tty(node)) return offset?-E_SPIPE:tty_read(o,dst,n);
    if (node->kind==RANDOM) return random_bytes(dst,n);
    if (node->kind == DIRECTORY) return -E_ISDIR;
    if (node->kind==BLOCKDEV) return block_read(node,dst,n,offset?offset:&o->pos);
#ifndef __aarch64__
    if (node->kind==FRAMEBUFFER) return framebuffer_read(dst,n,offset?offset:&o->pos);
#endif
    if (node->kind == ZERO || node->kind==FULLDEV) {
        if (!vm_check(current->vm, dst, n, RW)) return -E_FAULT;
        memset((void *)dst, 0, n);
        return n;
    }
    if (node->disk && !node_load(node)) return -E_IO;
    const u8 *data = node->data;
    size_t size = node->size;
    /* Generated text can be as large as one entry per task; keep it off the
     * small kernel stack. */
    const size_t generated_size = MAX_TASK*(PATH_MAX+16);
    char *generated = NULL;
    if (node->kind==PROC || node->kind==SYSINFO || node->kind==MEMINFO ||
        node->kind==NETDEV || node->kind==ROUTES || node->kind==PROCS || node->kind==MOUNTS) {
        generated = kmalloc(generated_size);
        if (!generated) return -E_NOMEM;
    }
    if (node->kind==PROC || node->kind==SYSINFO) {
        int rc=node->kind==PROC?proc_read(node,generated,generated_size):sysfs_read(node,generated,generated_size);
        if (rc<0) { kfree(generated); return rc; }
        size=rc; data=(u8 *)generated;
    }
    if (node->kind==MEMINFO) {
        size=memory_info(generated,generated_size,NULL); data=(u8 *)generated;
    }
    if (node->kind==NETDEV || node->kind==ROUTES) {
        size=net_proc(generated,generated_size,node->kind==ROUTES); data=(u8 *)generated;
    }
    if (node->kind==PROCS || node->kind==MOUNTS) {
        size=node->kind==PROCS ? process_list(generated,generated_size) : mount_list(generated,false);
        data=(u8 *)generated;
    }
    u8 digits[24];
    if (node->kind == FREE_PAGES) {
        u64 free = free_pages();
        unsigned p = sizeof(digits);
        digits[--p] = '\n';
        do { digits[--p] = '0' + free % 10; free /= 10; } while (free);
        data = digits+p;
        size = sizeof(digits)-p;
    }
    u64 *pos = offset ? offset : &o->pos;
    if (*pos >= size) { kfree(generated); return 0; }
    n = MIN(n, size - *pos);
    if (node->kind==REGULAR || node->kind==TMPFILE) {
        if (!vm_check(current->vm,dst,n,RW)) { kfree(generated); return -E_FAULT; }
        read_regular(node,*pos,(void *)dst,n);
    } else if (!copyout(dst, data + *pos, n)) { kfree(generated); return -E_FAULT; }
    kfree(generated);
    *pos += n;
    return n;
}
static i64 write_memory(Node *node,u64 pos,const void *src,size_t n) {
    if (node->kind!=TMPFILE && !(node->disk && node->kind==REGULAR && !*node->path)) return -E_ROFS;
    if (n>UINT64_MAX-pos) return -E_FBIG;
    int rc=reserve_memory(node,pos+n); if (rc) return rc;
    if (pos>node->size) memset((u8 *)node->data+node->size,0,pos-node->size);
    memcpy((u8 *)node->data+pos,src,n);
    if (pos+n>node->size) node->size=pos+n;
    node->mtime=boot_time+ticks/HZ;
    return n;
}
i64 write_regular(const Task *owner,Node *node,u64 pos,const void *src,size_t n) {
    if (!n) return 0;
    if (node->disk && (!permitted_for(owner,DISK_WRITE) || system_database(node->path,false))) return -E_ACCES;
    u64 old=node->size;
    i64 done=node->disk && node->links?volume_write(node,pos,src,n):write_memory(node,pos,src,n);
    if (done>0) {
        if (pos>old) section_update(node,old,NULL,pos-old);
        section_update(node,pos,node->disk?src:node->data+pos,done);
        inotify_event(node->path,2,false);
    }
    return done;
}
/* copy_file_range uses a kernel buffer. A write can invalidate the source's
 * cached inode or reallocate tmpfs data even for non-overlapping ranges. */
i64 file_copy(int src,u64 off_in,int dst,u64 off_out,size_t len,unsigned flags) {
    if (flags) return -E_INVAL;
    Object *in=object(src,FILE_OBJ),*out=object(dst,FILE_OBJ);
    if (!in || !out || (in->flags&3)==1 || !(out->flags&3) || (out->flags&1024)) return -E_BADF;
    Node *a=in->node,*b=out->node;
    if (a->kind==DIRECTORY || b->kind==DIRECTORY) return -E_ISDIR;
    if ((a->kind!=REGULAR && a->kind!=TMPFILE) || (b->kind!=REGULAR && b->kind!=TMPFILE)) return -E_INVAL;
    u64 from=in->pos,to=out->pos;
    if ((off_in && (!vm_check(current->vm,off_in,8,RW) || !copyin(&from,off_in,8))) ||
        (off_out && (!vm_check(current->vm,off_out,8,RW) || !copyin(&to,off_out,8)))) return -E_FAULT;
    if (from>INT64_MAX || to>INT64_MAX) return -E_INVAL;
    if (!len || from>=a->size) return 0;
    len=MIN(len,a->size-from);
    if (len>INT64_MAX-to) return -E_FBIG;
    if (same_file(a,b) && from<to+len && to<from+len) return -E_INVAL;
    if (!node_load(a)) return -E_IO;
    size_t n=MIN(len,65536);
    void *buf=kmalloc(n);
    if (!buf) return -E_NOMEM;
    read_regular(a,from,buf,n);
    i64 done=write_regular(current,b,to,buf,n);
    kfree(buf);
    if (done>0) {
        from+=done; to+=done;
        if (off_in) copyout(off_in,&from,8); else in->pos=from;
        if (off_out) copyout(off_out,&to,8); else out->pos=to;
    }
    return done;
}
i64 file_write(int fd, u64 src, size_t n, u64 *offset) {
    Object *event=object(fd,COUNTER_OBJ);
    if (event) {
        u64 value;
        if (n<8) return -E_INVAL;
        if (!copyin(&value,src,8)) return -E_FAULT;
        if (value==UINT64_MAX) return -E_INVAL;
        if (value>=UINT64_MAX-event->pos) return io_wait(event->flags);
        event->pos+=value; return 8;
    }
    Object *mem=object(fd,MEMFD_OBJ);
    if (mem) return memfd_io(mem,src,n,offset,true);
    Object *sock=object(fd,SOCK_OBJ);
    if (sock) return socket_io(sock,src,n,true,0,0,0);
    Object *pipe=object(fd,PIPE_OBJ);
    if (pipe) return pipe_io(pipe,src,n,true);
    Object *o = object(fd, FILE_OBJ);
    if (!o || !(o->flags & 3)) return -E_BADF;
    Node *node = o->node;
    if (!vm_check(current->vm, src, n, 0)) return -E_FAULT;
    if (node->disk || node->kind==TMPFILE) {
        u64 *pos=offset?offset:&o->pos;
        if (o->flags&1024) *pos=node->size;
        if (!n) return 0;
        void *buf=NULL;
        if (node->disk) {
            n=MIN(n,65536);
            buf=kmalloc(n);
            if (!buf) return -E_NOMEM;
            memcpy(buf,(void *)src,n);
        }
        i64 done=write_regular(current,node,*pos,buf?buf:(void *)src,n);
        kfree(buf);
        if (done>0) *pos+=done;
        return done;
    } else if (is_tty(node)) return offset?-E_SPIPE:tty_write(o,(const char *)src,n);
    else if (node->kind==FULLDEV) return n?-28:0;
    else if (node->kind != NULLDEV && node->kind != ZERO) return -E_ROFS;
    return n;
}
