#include "io.h"
#include "virtio.h"

/* Transitional PCI devices, split queue with a physically contiguous ring. */
u16 virtio_device(unsigned id,u32 features) {
    u16 port=pci_bar0(0x1af4,id,true);
    if (!port) return 0;
    outb(port+18,0); outb(port+18,3);
    outl(port+4,inl(port)&features);
    return port;
}
void ring_init(Ring *r,u16 port,unsigned index) {
    outw(port+14,index);
    unsigned size=inw(port+12);
    CHECK(size>=4 && size<=1024);
    u64 boundary=ROUND(16*size+6+2*size,PAGE);
    void *mem=kmalloc(boundary+6+size*8+PAGE);
    CHECK(mem);
    u64 base=ROUND((u64)mem,PAGE);
    *r=(Ring){(Desc *)base,(u16 *)(base+16*size),(u16 *)(base+boundary),port,index,size,0};
    r->avail[0]=1;
    outl(port+8,dma(r->desc)/PAGE);
}
void submit(Ring *r,unsigned id) {
    u16 tail=r->avail[1];
    r->avail[2+tail%r->size]=id;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    r->avail[1]=tail+1;
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    outw(r->port+16,r->id);
}
bool complete(Ring *r,Used *done) {
    if (r->tail==r->used[1]) return false;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    *done=((volatile Used *)(r->used+2))[r->tail++%r->size];
    return true;
}
static Ring disk;
static bool flushable,ata;
static u64 capacity;
static u32 media_start;
static bool command(u32 type,u64 lba,void *buf,unsigned n) {
    struct { u32 type,res; u64 sector; } req={type,0,lba};
    volatile u8 status=255;
    disk.desc[0]=(Desc){dma(&req),16,1,n?1:2};
    disk.desc[1]=(Desc){dma(buf),n*512,type==0?3:1,2};
    disk.desc[2]=(Desc){dma((void *)&status),1,2,0};
    submit(&disk,0);
    Used u;
    while (!complete(&disk,&u)) __asm__ volatile("pause");
    return status==0;
}
static bool ata_ready(bool data) {
    for (int i=0;i<1000000;i++) {
        u8 v=inb(0x177);
        if (!v || v==255) return false;
        if (v&128) continue;
        if (v&33) return false;
        if (data ? (v&8) : !(v&8)) return true;
    }
    return false;
}
u64 block_init(void) {
    capacity=media_root(&media_start);
    if (capacity) {
        logstr("[block] BIOS boot drive, partition 3\n");
        return capacity;
    }
    u16 port=virtio_device(0x1001,1<<9);
    if (port) {
        ring_init(&disk,port,0);
        flushable=inl(port+4)&(1<<9);
        capacity=inl(port+20)|((u64)inl(port+24)<<32);
        outb(port+18,7);
        logstr("[block] virtio-blk\n");
    } else {
        outb(0x176,0xa0); outb(0x177,0xec);
        if (!ata_ready(true)) return 0;
        u16 id[256];
        for (int i=0;i<256;i++) id[i]=inw(0x170);
        capacity=id[60]|((u32)id[61]<<16); ata=true;
        logstr("[block] ATA PIO\n");
    }
    return capacity;
}
bool data_sector(bool write,u64 lba,void *buf,unsigned n) {
    if (lba>=capacity || n>capacity-lba) return false;
    if (media_start) return media_transfer(write,media_start+lba,buf,n);
    if (!ata) return command(write,lba,buf,n);
    u16 *p=buf;
    for (;n;n--,lba++) {
        if (!ata_ready(false)) return false;
        outb(0x176,0xe0|(lba>>24));
        for (int i=0;i<4;i++) inb(0x376);
        outb(0x172,1);
        outb(0x173,lba); outb(0x174,lba>>8); outb(0x175,lba>>16);
        outb(0x177,write?0x30:0x20);
        if (!ata_ready(true)) return false;
        for (int i=0;i<256;i++,p++) {
            if (write) outw(0x170,*p); else *p=inw(0x170);
        }
    }
    return true;
}
bool data_flush(void) {
    if (media_start) return true; /* EDD writes complete synchronously. */
    if (!ata) return !flushable || command(4,0,NULL,0);
    if (!ata_ready(false)) return false;
    outb(0x177,0xe7);
    for (int i=0;i<4;i++) inb(0x376);
    return ata_ready(false);
}
