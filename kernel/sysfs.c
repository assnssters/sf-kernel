#include "ethernet.h"
#include "virtio.h"
#ifndef __aarch64__
#include "io.h"
#include <cpuid.h>
#endif

/* Immutable attributes are copied once. Changing values are generated on
 * read from the same devices used by the network and filesystem drivers. */
static Node *entry(const char *dir,const char *name,enum NodeKind kind,const void *data,size_t len) {
    char path[PATH_MAX];
    kformat(path,sizeof(path),"%s%s%s",dir,*name?"/":"",name);
    void *copy=NULL;
    if (len) { copy=kmalloc(len); CHECK(copy); memcpy(copy,data,len); }
    Node *n=vfs_pseudo(path,kind,copy,len); CHECK(n);
    return n;
}
static void directory(const char *path) { entry(path,"",DIRECTORY,NULL,0); }
static void text(const char *dir,const char *name,const char *s) { entry(dir,name,REGULAR,s,strlen(s)); }
static void link(const char *dir,const char *name,const char *s) { entry(dir,name,SYMLINK,s,strlen(s)); }
static void value(const char *dir,const char *name,u64 v) {
    char s[32]; kformat(s,sizeof(s),"%lu\n",v); text(dir,name,s);
}
static void live(const char *dir,const char *name) { entry(dir,name,SYSINFO,NULL,0); }

static void cpu_info(void) {
    const char *cpu="/sys/devices/system/cpu",*topology="/sys/devices/system/cpu/cpu0/topology";
    directory("/sys/devices/system"); directory(cpu);
    directory("/sys/devices/system/cpu/cpu0"); directory(topology);
    text(cpu,"possible","0\n"); text(cpu,"online","0\n"); text(cpu,"present","0\n"); text(cpu,"offline","\n");
    text(cpu,"kernel_max","0\n");
    text(topology,"physical_package_id","0\n"); text(topology,"core_id","0\n");
    const char *sets[]={"thread_siblings","core_siblings","core_cpus","package_cpus"};
    for (unsigned i=0;i<COUNT(sets);i++) {
        char name[40]; kformat(name,sizeof(name),"%s_list",sets[i]);
        text(topology,sets[i],"00000001\n"); text(topology,name,"0\n");
    }
    char buf[2048];
#ifdef __aarch64__
    u64 midr;
    __asm__ volatile("mrs %0,midr_el1":"=r"(midr));
    kformat(buf,sizeof(buf),"processor\t: 0\nCPU implementer\t: 0x%02x\nCPU architecture: 8\n"
            "CPU variant\t: 0x%x\nCPU part\t: 0x%03x\nCPU revision\t: %u\n\n",
            (u32)(midr>>24)&255,(u32)(midr>>20)&15,(u32)(midr>>4)&4095,(u32)midr&15);
#else
    u32 a,b,c,d,max=__get_cpuid_max(0x80000000,NULL);
    char vendor[13]={0},brand[49]={0};
    __cpuid(0,a,b,c,d); memcpy(vendor,&b,4); memcpy(vendor+4,&d,4); memcpy(vendor+8,&c,4);
    if (max>=0x80000004) for (unsigned i=0;i<3;i++) {
        __cpuid(0x80000002+i,a,b,c,d);
        u32 words[]={a,b,c,d}; memcpy(brand+16*i,words,16);
    }
    __cpuid(1,a,b,c,d);
    unsigned family=(a>>8)&15,model=(a>>4)&15;
    if (family==6 || family==15) model+=((a>>16)&15)*16;
    if (family==15) family+=(a>>20)&255;
    size_t pos=kformat(buf,sizeof(buf),"processor\t: 0\nvendor_id\t: %s\ncpu family\t: %u\nmodel\t\t: %u\n"
        "model name\t: %s\nstepping\t: %u\ncpu MHz\t\t: %u.000\nphysical id\t: 0\nsiblings\t: 1\n"
        "core id\t\t: 0\ncpu cores\t: 1\nflags\t\t: lm",vendor,family,model,brand,a&15,arch_reference_mhz());
    const struct { u32 bits,bit; const char *name; } flags[]={
        {d,0,"fpu"},{d,4,"tsc"},{d,5,"msr"},{d,6,"pae"},{d,8,"cx8"},{d,9,"apic"},{d,15,"cmov"},
        {d,23,"mmx"},{d,24,"fxsr"},{d,25,"sse"},{d,26,"sse2"},{c,0,"pni"},{c,1,"pclmulqdq"},
        {c,9,"ssse3"},{c,13,"cx16"},{c,19,"sse4_1"},{c,20,"sse4_2"},{c,23,"popcnt"},{c,25,"aes"},
        {c,30,"rdrand"},{c,31,"hypervisor"}};
    for (unsigned i=0;i<COUNT(flags);i++) if (flags[i].bits&(1u<<flags[i].bit))
        pos+=kformat(buf+pos,sizeof(buf)-pos," %s",flags[i].name);
    kformat(buf+pos,sizeof(buf)-pos,"\n\n");
#endif
    text("/proc","cpuinfo",buf);
}

typedef struct { const char *name; unsigned dev; u64 start,sectors; } Disk;
static Disk disks[4];
static unsigned disk_count;
/* libudev uses bMAJOR:MINOR records for persistent block identifiers. Read
 * the same superblocks as blkid. Keep the records in the boot overlay. */
static void filesystem(const Disk *disk) {
    u8 sector[512];
    char uuid[40],label[80]={0},record[512],id[24],path[48];
    const char *type,*version;
    if (disk->dev==0x300) return;
#ifndef __aarch64__
    if (disk->dev==0x302) {
        if (!read_sector(disk->start,sector) || memcmp(sector+82,"FAT32   ",8)) return;
        type="vfat"; version="FAT32";
        kformat(uuid,sizeof(uuid),"%02X%02X-%02X%02X",sector[70],sector[69],sector[68],sector[67]);
    } else
#endif
    {
#ifndef __aarch64__
        if (disk->dev==0x301) { if (!read_sector(disk->start+2,sector)) return; }
        else
#endif
        if (!volume_ready || !data_sector(false,2,sector,1)) return;
        if (sector[56]!=0x53 || sector[57]!=0xef) return;
        type=(sector[96]&0x40)?"ext4":(sector[92]&4)?"ext3":"ext2";
        version="1.0";
        size_t len=0;
        for (unsigned i=0;i<16;i++) {
            if (i==4 || i==6 || i==8 || i==10) uuid[len++]='-';
            len+=kformat(uuid+len,sizeof(uuid)-len,"%02x",sector[104+i]);
        }
        len=0;
        for (unsigned i=120;i<136 && sector[i];i++) {
            unsigned c=sector[i];
            if (c<=32 || c>=127 || c=='/' || c=='\\') len+=kformat(label+len,sizeof(label)-len,"\\x%02x",c);
            else label[len++]=c;
        }
    }
    kformat(record,sizeof(record),"E:ID_FS_USAGE=filesystem\nE:ID_FS_TYPE=%s\nE:ID_FS_VERSION=%s\n"
            "E:ID_FS_UUID=%s\nE:ID_FS_UUID_ENC=%s\nE:ID_FS_LABEL=%s\nE:ID_FS_LABEL_ENC=%s\n",
            type,version,uuid,uuid,label,label);
    kformat(id,sizeof(id),"b%u:%u",disk->dev>>8,disk->dev&255);
    text("/run/udev/data",id,record);
    kformat(path,sizeof(path),"/dev/%s",disk->name);
    link("/dev/disk/by-uuid",uuid,path);
    if (*label && !equal(label,".") && !equal(label,"..")) link("/dev/disk/by-label",label,path);
}
static void disk(const char *name,unsigned dev,u64 start,u64 sectors) {
    char path[96],file[PATH_MAX],s[128],id[20];
    unsigned part=dev&255;
    kformat(path,sizeof(path),"/sys/devices/virtual/block/%s%s",part?"hda/":"",name);
    directory(path);
    kformat(id,sizeof(id),"%u:%u",dev>>8,part);
    link("/sys/dev/block",id,path); link("/sys/class/block",name,path);
    link(path,"subsystem","/sys/class/block");
    kformat(s,sizeof(s),"%s\n",id); text(path,"dev",s);
    kformat(s,sizeof(s),"MAJOR=%u\nMINOR=%u\nDEVNAME=%s\nDEVTYPE=%s\n",dev>>8,part,name,part?"partition":"disk");
    text(path,"uevent",s);
    value(path,"size",sectors); value(path,"ro",dev!=0xfc00); value(path,"removable",0);
    kformat(file,sizeof(file),"%s/holders",path); directory(file);
    if (part) {
        value(path,"partition",part); value(path,"start",start);
    } else {
        link("/sys/block",name,path);
        kformat(file,sizeof(file),"%s/slaves",path); directory(file);
        kformat(file,sizeof(file),"%s/queue",path); directory(file);
        value(file,"logical_block_size",512); value(file,"physical_block_size",512);
        value(file,"minimum_io_size",512);
        kformat(file,sizeof(file),"%s/device",path); directory(file);
        text(file,"model",dev==0xfc00?"SF data volume\n":"IDE boot disk\n");
    }
    Node *n=entry("/dev",name,BLOCKDEV,NULL,0);
    n->rdev=dev; n->mode=0060400; n->size=sectors*512;
    n->ino=disk_count; disks[disk_count++]=(Disk){name,dev,start,sectors};
    kformat(s,sizeof(s),"/dev/%s",name); link("/dev/block",id,s);
}
static void block_info(void) {
    directory("/dev/block"); directory("/sys/block"); directory("/sys/dev/block");
    directory("/sys/class/block"); directory("/sys/devices/virtual/block");
    directory("/dev/disk"); directory("/dev/disk/by-uuid"); directory("/dev/disk/by-label");
    const char *runtime[]={"/run","/run/udev","/run/udev/data"};
    for (unsigned i=0;i<COUNT(runtime);i++) if (!lookup(runtime[i],false)) directory(runtime[i]);
#ifndef __aarch64__
    u8 mbr[512]; CHECK(read_sector(0,mbr));
    u32 first[2],second[2];
    memcpy(first,mbr+454,8); memcpy(second,mbr+470,8);
    disk("hda",0x300,0,(u64)second[0]+second[1]);
    disk("hda1",0x301,first[0],first[1]); disk("hda2",0x302,second[0],second[1]);
#endif
    if (volume_sectors) disk("vda",0xfc00,0,volume_sectors);
    char s[512];
    size_t len=kformat(s,sizeof(s),"major minor  #blocks  name\n\n");
    for (unsigned i=0;i<disk_count;i++) {
        Disk *d=disks+i;
        filesystem(d);
        len+=kformat(s+len,sizeof(s)-len,"%4u %7u %10lu %s\n",d->dev>>8,d->dev&255,d->sectors/2,d->name);
    }
    text("/proc","partitions",s);
    live("/proc","diskstats");
}
int block_ioctl(const Node *n,unsigned request,u64 ptr) {
    u64 v=n->size;
    switch (request) {
    case 0x80081272: break; /* BLKGETSIZE64 */
    case 0x1260: v/=512; break;
    case 0x125e: { u32 ro=n->rdev!=0xfc00; return copyout(ptr,&ro,4)?0:-E_FAULT; }
    case 0x1268: case 0x127b: { u32 sector=512; return copyout(ptr,&sector,4)?0:-E_FAULT; }
    default: return -E_NOTTY;
    }
    return copyout(ptr,&v,8)?0:-E_FAULT;
}
i64 block_read(const Node *node,u64 dst,size_t len,u64 *pos) {
    if (*pos>=node->size) return 0;
    len=MIN(MIN(len,65536),node->size-*pos);
    if (!vm_check(current->vm,dst,len,RW)) return -E_FAULT;
    const Disk *disk=disks+node->ino;
    u8 *sector=kmalloc(512); if (!sector) return -E_NOMEM;
    size_t done=0;
    while (done<len) {
        u64 lba=disk->start+*pos/512;
        unsigned skip=*pos%512;
        size_t bytes=MIN(len-done,512-skip);
#ifndef __aarch64__
        if (disk->dev!=0xfc00) { if (!read_sector(lba,sector)) break; }
        else
#endif
        if (!data_sector(false,lba,sector,1)) break;
        memcpy((void *)(dst+done),sector+skip,bytes); *pos+=bytes; done+=bytes;
    }
    kfree(sector);
    return done || !len?(i64)done:-E_IO;
}

static void net_info_files(bool local) {
    const SfNic *dev=net_interface(local); if (!dev) return;
    const char *name=local?"lo":"sf0";
    char path[80],stats[96],s[48];
    kformat(path,sizeof(path),"/sys/devices/virtual/net/%s",name);
    directory(path); link("/sys/class/net",name,path); link(path,"subsystem","/sys/class/net");
    value(path,"ifindex",dev->index); value(path,"iflink",dev->index); value(path,"mtu",dev->mtu);
    value(path,"type",local?772:1); value(path,"carrier",1); value(path,"tx_queue_len",0);
    text(path,"operstate",local?"unknown\n":"up\n"); text(path,"flags",local?"0x9\n":"0x3\n");
    const u8 *m=dev->mac;
    kformat(s,sizeof(s),"%02x:%02x:%02x:%02x:%02x:%02x\n",m[0],m[1],m[2],m[3],m[4],m[5]);
    text(path,"address",s); text(path,"broadcast",local?"00:00:00:00:00:00\n":"ff:ff:ff:ff:ff:ff\n");
    kformat(stats,sizeof(stats),"%s/statistics",path); directory(stats);
    const char *names[]={"rx_bytes","tx_bytes","rx_packets","tx_packets","rx_dropped","tx_dropped"};
    for (unsigned i=0;i<COUNT(names);i++) entry(stats,names[i],SYSINFO,NULL,0)->ino=i;
}

#ifndef __aarch64__
static void pci_info(void) {
    directory("/sys/bus/pci"); directory("/sys/bus/pci/devices"); directory("/sys/devices/pci0000:00");
    for (unsigned slot=0;slot<32;slot++) for (unsigned fn=0;fn<8;fn++) {
        u32 addr=0x80000000|(slot<<11)|(fn<<8);
        outl(0xcf8,addr);
        if ((inl(0xcfc)&0xffff)==0xffff) { if (!fn) break; continue; }
        u32 cfg[64];
        for (unsigned i=0;i<COUNT(cfg);i++) { outl(0xcf8,addr+i*4); cfg[i]=inl(0xcfc); }
        char path[96],name[24],s[32];
        kformat(name,sizeof(name),"0000:00:%02x.%u",slot,fn);
        kformat(path,sizeof(path),"/sys/devices/pci0000:00/%s",name);
        directory(path); link("/sys/bus/pci/devices",name,path); link(path,"subsystem","/sys/bus/pci");
        entry(path,"config",REGULAR,cfg,sizeof(cfg));
        const char *keys[]={"vendor","device","subsystem_vendor","subsystem_device","class","revision"};
        u32 values[]={cfg[0]&65535,cfg[0]>>16,cfg[11]&65535,cfg[11]>>16,cfg[2]>>8,cfg[2]&255};
        for (unsigned i=0;i<COUNT(keys);i++) {
            kformat(s,sizeof(s),"0x%0*x\n",i==4?6:i==5?2:4,values[i]); text(path,keys[i],s);
        }
        value(path,"irq",cfg[15]&255); text(path,"numa_node","-1\n");
        if (!fn && !(cfg[3]&0x800000)) break;
    }
}
#endif
void sysfs_init(void) {
    const char *dirs[]={"/sys/devices","/sys/devices/virtual","/sys/devices/virtual/net","/sys/bus",
                        "/sys/class","/sys/class/net","/sys/dev","/sys/dev/char","/dev/char","/sys/class/graphics"};
    for (unsigned i=0;i<COUNT(dirs);i++) directory(dirs[i]);
    cpu_info(); block_info(); net_info_files(true); net_info_files(false);
    link("/dev","fd","/proc/self/fd"); link("/dev","stdin","/proc/self/fd/0");
    link("/dev","stdout","/proc/self/fd/1"); link("/dev","stderr","/proc/self/fd/2");
    link("/dev/pts","ptmx","/dev/ptmx");
#ifndef __aarch64__
    pci_info();
    unsigned w,h,stride;
    if (video_geometry(&w,&h,&stride)) {
        const char *fb="/sys/class/graphics/fb0";
        directory(fb); text(fb,"name","SF VBE\n"); value(fb,"bits_per_pixel",32); text(fb,"dev","29:0\n");
        live(fb,"virtual_size"); live(fb,"stride"); live(fb,"mode"); text("/proc","fb","0 SF VBE\n");
        Node *n=entry("/dev","fb0",FRAMEBUFFER,NULL,0); n->mode=0020400; n->rdev=29<<8;
    }
#endif
    const char *names[]={"null","zero","full","random","urandom","tty","console","ptmx","ttyS0","tty1","tty2","tty3","tty4","fb0"};
    directory("/sys/class/mem"); directory("/sys/class/tty");
    for (unsigned i=0;i<COUNT(names);i++) {
        char path[64],id[16],sys[64]; kformat(path,sizeof(path),"/dev/%s",names[i]);
        Node *n=lookup(path,false); if (!n) continue;
        unsigned major=n->rdev>>8;
        kformat(id,sizeof(id),"%u:%u",major,n->rdev&255); link("/dev/char",id,path);
        kformat(sys,sizeof(sys),"/sys/class/%s/%s",major==1?"mem":major==29?"graphics":"tty",names[i]);
        if (major!=29) {
            char s[24]; kformat(s,sizeof(s),"%s\n",id); directory(sys); text(sys,"dev",s);
        }
        link("/sys/dev/char",id,sys);
    }
    text("/proc","devices","Character devices:\n  1 mem\n  4 tty\n  5 /dev/tty\n136 pts\n"
#ifndef __aarch64__
        " 29 fb\n\nBlock devices:\n  3 ide0\n"
#else
        "\nBlock devices:\n"
#endif
        "252 virtblk\n");
}
int sysfs_read(const Node *n,char *out,size_t size) {
    if (starts(n->path,"/sys/devices/virtual/net/")) {
        const SfNic *dev=net_interface(starts(n->path,"/sys/devices/virtual/net/lo/"));
        if (!dev) return -E_NODEV;
        u64 values[]={dev->rx,dev->tx,dev->rx_packets,dev->tx_packets,dev->rx_dropped,dev->tx_dropped};
        return kformat(out,size,"%lu\n",values[n->ino]);
    }
#ifndef __aarch64__
    if (equal(n->path,"/proc/diskstats")) {
        if (!volume_ready) return 0;
        DiskPerformance p; volume_performance(&p);
        return kformat(out,size,"252 0 vda %u 0 %lu %lu %u 0 %lu %lu 0 %lu %lu\n",p.reads,p.read_bytes/512,
                       p.read_time/10000,p.writes,p.write_bytes/512,p.write_time/10000,
                       (p.read_time+p.write_time)/10000,(p.read_time+p.write_time)/10000);
    }
    unsigned w,h,stride;
    if (!video_geometry(&w,&h,&stride)) return -E_NODEV;
    if (equal(n->path,"/sys/class/graphics/fb0/stride")) return kformat(out,size,"%u\n",stride*4);
    return kformat(out,size,equal(n->path,"/sys/class/graphics/fb0/mode")?"U:%ux%u\n":"%u,%u\n",w,h);
#else
    (void)out; (void)size;
    return 0;
#endif
}
