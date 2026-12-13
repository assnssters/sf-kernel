#include "virtio.h"

/* Legacy virtio-mmio uses the same split ring format as transitional PCI. */
u16 virtio_device(unsigned id,u32 features) {
    for (unsigned slot=1;slot<=32;slot++) {
        if (VREG(slot,0)!=0x74726976 || VREG(slot,4)!=1 || VREG(slot,8)!=id-0x1000+1) continue;
        VREG(slot,0x70)=0;
        VREG(slot,0x70)=3;
        VREG(slot,0x14)=0;
        VREG(slot,0x24)=0;
        VREG(slot,0x20)=VREG(slot,0x10)&features;
        VREG(slot,0x28)=PAGE;
        return slot;
    }
    return 0;
}
void ring_init(Ring *r,u16 slot,unsigned index) {
    VREG(slot,0x30)=index;
    unsigned size=VREG(slot,0x34);
    size=MIN(size,128u);
    CHECK(size>=4);
    void *mem=kmalloc(3*PAGE);
    CHECK(mem);
    u64 base=ROUND((u64)mem,PAGE);
    *r=(Ring){(Desc *)base,(u16 *)(base+16*size),(u16 *)(base+PAGE),slot,index,size,0};
    r->avail[0]=1;
    VREG(slot,0x38)=size;
    VREG(slot,0x3c)=PAGE;
    VREG(slot,0x40)=base/PAGE;
}
void submit(Ring *r,unsigned id) {
    u16 tail=r->avail[1];
    r->avail[2+tail%r->size]=id;
    __asm__ volatile("dmb oshst" ::: "memory");
    r->avail[1]=tail+1;
    __asm__ volatile("dmb oshst" ::: "memory");
    VREG(r->port,0x50)=r->id;
}
bool complete(Ring *r,Used *done) {
    if (r->tail==r->used[1]) return false;
    __asm__ volatile("dmb oshld" ::: "memory");
    *done=((volatile Used *)(r->used+2))[r->tail++%r->size];
    return true;
}
static Ring disk;
static bool flushable;
static u64 capacity;
u64 block_init(void) {
    u16 slot=virtio_device(0x1001,1<<9);
    if (!slot) return 0;
    ring_init(&disk,slot,0);
    flushable=VREG(slot,0x10)&(1<<9);
    capacity=VREG(slot,0x100)|((u64)VREG(slot,0x104)<<32);
    virtio_ready(slot);
    logstr("[block] virtio-mmio blk\n");
    return capacity;
}
static bool command(u32 type,u64 lba,void *buf,unsigned n) {
    struct { u32 type,res; u64 sector; } req={type,0,lba};
    volatile u8 status=255;
    disk.desc[0]=(Desc){dma(&req),16,1,n?1:2};
    disk.desc[1]=(Desc){dma(buf),n*512,type==0?3:1,2};
    disk.desc[2]=(Desc){dma((void *)&status),1,2,0};
    submit(&disk,0);
    Used u;
    while (!complete(&disk,&u)) arch_pause();
    return status==0;
}
bool data_sector(bool write,u64 lba,void *buf,unsigned n) {
    return lba<capacity && n<=capacity-lba && command(write,lba,buf,n);
}
bool data_flush(void) { return !flushable || command(4,0,NULL,0); }
