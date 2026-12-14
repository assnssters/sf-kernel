#include "virtio.h"
#include "ethernet.h"

static Ring rx,tx;
static u8 *frames,*output;
static bool pending;

/* With no offloads negotiated the legacy header is ten zero bytes. Keep
 * the DMA buffer alive until the device returns its descriptor. */
static bool send(const void *data,unsigned len) {
    Used used;
    for (unsigned i=0;pending && !complete(&tx,&used);i++) {
        if (i==100000) return false;
        arch_pause();
    }
    memcpy(output+10,data,len);
    tx.desc[0]=(Desc){dma(output),10+len,0,0};
    submit(&tx,0);
    pending=true;
    return true;
}
static void poll(void) {
    Used u;
    for (int i=0;i<32 && complete(&rx,&u);i++) {
        CHECK(u.id<rx.size);
        if (u.len>=24 && u.len<=2048) net_receive(frames+u.id*2048+10,u.len-10);
        submit(&rx,u.id);
    }
}
bool virtio_net_init(Ethernet *dev) {
    u16 port=virtio_device(0x1000,1<<5);
    if (!port) return false;
    ring_init(&rx,port,0); ring_init(&tx,port,1);
    frames=kmalloc((rx.size+1)*2048); CHECK(frames);
    output=frames+rx.size*2048;
    for (int i=0;i<6;i++) dev->mac[i]=virtio_config(port,i);
    virtio_ready(port);
    for (unsigned i=0;i<rx.size;i++) {
        rx.desc[i]=(Desc){dma(frames+i*2048),2048,2,0}; submit(&rx,i);
    }
    dev->send=send; dev->poll=poll;
    return true;
}
