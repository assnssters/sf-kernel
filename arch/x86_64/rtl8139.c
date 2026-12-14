#include "io.h"
#include "ethernet.h"

/* RTL8139 in legacy mode. CAPR trails the first unread byte by 16. With
 * WRAP set, the last packet can extend past the 32 KiB receive ring. */
enum { TX_STATUS=0x10, TX_BASE=0x20, RX_BASE=0x30, CMD=0x37, CAPR=0x38, CBR=0x3a, IMR=0x3c,
       ISR=0x3e, TCR=0x40, RCR=0x44, RING=32768, BUFFER=2048, TX_COUNT=4 };
static u16 port;
static u8 *rx,*tx;
static unsigned head,tail;

static bool send(const void *data,unsigned len) {
    u16 status=port+TX_STATUS+4*tail;
    if (!(inl(status)&(1<<13))) return false;
    u8 *p=tx+tail*BUFFER;
    memcpy(p,data,len);
    if (len<60) { memset(p+len,0,60-len); len=60; }
    __atomic_thread_fence(__ATOMIC_RELEASE);
    outl(status,len|(8<<16));
    tail=(tail+1)%TX_COUNT;
    return true;
}
static void poll(void) {
    for (unsigned i=0;i<32 && !(inb(port+CMD)&1);i++) {
        u32 header=*(volatile u32 *)(rx+head);
        unsigned size=header>>16; /* includes four bytes of FCS */
        if (size==0xfff0) break; /* DMA in progress */
        if (size<4 || size>BUFFER) {
            /* Resynchronize with the hardware write pointer. */
            head=inw(port+CBR)&(RING-4);
            outw(port+CAPR,head-16);
            break;
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (header&1) net_receive(rx+head+4,size-4);
        head=ROUND(head+4+size,4u)%RING;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        outw(port+CAPR,head-16);
    }
    outw(port+ISR,0xffff);
}
bool rtl8139_init(Ethernet *dev) {
    port=pci_bar0(0x10ec,0x8139,true);
    if (!port) return false;
    outb(port+CMD,0x10);
    for (unsigned i=0;inb(port+CMD)&0x10;i++) if (i==10000) return false;
    outw(port+IMR,0);
    for (unsigned i=0;i<6;i++) dev->mac[i]=inb(port+i);
    rx=kmalloc(RING+BUFFER+TX_COUNT*BUFFER); CHECK(rx);
    tx=rx+RING+BUFFER;
    outl(port+RX_BASE,dma(rx));
    for (unsigned i=0;i<TX_COUNT;i++) outl(port+TX_BASE+4*i,dma(tx+BUFFER*i));
    outb(port+CMD,0x0c); /* enable RX and TX */
    outl(port+TCR,(3<<24)|(6<<8));
    outl(port+RCR,(7<<13)|(2<<11)|(7<<8)|(1<<7)|0x0a); /* broadcast and own MAC */
    dev->send=send; dev->poll=poll;
    return true;
}
