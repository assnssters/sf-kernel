#include "io.h"
#include "ethernet.h"

/* Intel 82540EM, legacy RX and TX descriptors, no checksum offload. */
enum { CTRL=0, IMC=0xd8, RCTL=0x100, TCTL=0x400, TIPG=0x410, RAL=0x5400, RAH=0x5404,
       RX_BASE=0x2800, TX_BASE=0x3800, LEN=8, HEAD=0x10, TAIL=0x18,
       RX_COUNT=64, TX_COUNT=16, BUFFER=2048 };
typedef struct { u64 addr; u16 len; u8 reserved,cmd; volatile u8 status; u8 errors; u16 vlan; } Descriptor;
_Static_assert(sizeof(Descriptor)==16,"e1000 descriptor");
static volatile u32 *regs;
static Descriptor *rx,*tx;
static u8 *buffers;
static unsigned head,tail;

static void write_reg(unsigned offset,u32 value) { regs[offset/4]=value; }
static void ring(unsigned base,Descriptor *table,unsigned count,unsigned last) {
    write_reg(base,dma(table));
    write_reg(base+4,dma(table)>>32);
    write_reg(base+LEN,count*sizeof(*table));
    write_reg(base+HEAD,0);
    write_reg(base+TAIL,last);
}
static bool send(const void *data,unsigned len) {
    Descriptor *d=&tx[tail];
    if (!(d->status&1)) return false;
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    memcpy(buffers+(RX_COUNT+tail)*BUFFER,data,len);
    d->len=len;
    d->cmd=1|2|8; /* end of packet, insert FCS, report status */
    d->status=0;
    __atomic_thread_fence(__ATOMIC_RELEASE);
    tail=(tail+1)%TX_COUNT;
    write_reg(TX_BASE+TAIL,tail);
    return true;
}
static void poll(void) {
    for (unsigned i=0;i<32;i++) {
        Descriptor *d=&rx[head];
        u8 status=d->status;
        if (!(status&1)) break;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if ((status&2) && !d->errors) net_receive(buffers+head*BUFFER,d->len);
        d->status=0;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        write_reg(RX_BASE+TAIL,head);
        head=(head+1)%RX_COUNT;
    }
}
bool e1000_init(Ethernet *dev) {
    u32 base=pci_bar0(0x8086,0x100e,false);
    if (!base) return false;
    regs=phys(base);
    write_reg(IMC,~0u);
    write_reg(RCTL,0);
    write_reg(TCTL,0);
    u32 low=regs[RAL/4],high=regs[RAH/4];
    memcpy(dev->mac,&low,4); memcpy(dev->mac+4,&high,2);
    write_reg(RAH,high|(1u<<31));
    write_reg(CTRL,regs[CTRL/4]|(1<<6)); /* set link up */
    rx=kmalloc((RX_COUNT+TX_COUNT)*sizeof(*rx));
    buffers=kmalloc((RX_COUNT+TX_COUNT)*BUFFER);
    CHECK(rx && buffers);
    tx=rx+RX_COUNT;
    for (unsigned i=0;i<RX_COUNT;i++) rx[i].addr=dma(buffers+i*BUFFER);
    for (unsigned i=0;i<TX_COUNT;i++) {
        tx[i].addr=dma(buffers+(RX_COUNT+i)*BUFFER);
        tx[i].status=1;
    }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    ring(RX_BASE,rx,RX_COUNT,RX_COUNT-1);
    ring(TX_BASE,tx,TX_COUNT,0);
    write_reg(TIPG,10|(8<<10)|(6<<20));
    write_reg(TCTL,2|8|(15<<4)|(64<<12)); /* enable, pad short frames, collision limits */
    write_reg(RCTL,2|(1<<15)|(1<<26)); /* enable, accept broadcast, strip FCS */
    dev->send=send; dev->poll=poll;
    return true;
}
