#pragma once
#include "io.h"
typedef struct { u64 addr; u32 len; u16 flags,next; } Desc;
typedef struct { u32 id,len; } Used;
typedef struct {
    Desc *desc;
    volatile u16 *avail,*used;
    u16 port,id,size,tail;
} Ring;
/* QEMU virt has 32 transports, 512 bytes apart. Slot zero means absent. */
#define VREG(slot,off) MMIO(0x0a000000+((slot)-1)*512+(off))
static inline u64 dma(const void *p) { return (u64)p; }
static inline u8 virtio_config(u16 slot,unsigned i) {
    return VREG(slot,0x100+(i&~3u))>>(8*(i%4));
}
static inline void virtio_ready(u16 slot) { VREG(slot,0x70)=7; }
u16 virtio_device(unsigned,u32);
void ring_init(Ring *,u16,unsigned);
void submit(Ring *,unsigned);
bool complete(Ring *,Used *);
bool data_sector(bool,u64,void *,unsigned);
bool data_flush(void);
u64 block_init(void);
