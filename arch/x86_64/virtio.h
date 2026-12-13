#pragma once
#include "io.h"
static inline u8 virtio_config(u16 port,unsigned i) { return inb(port+20+i); }
static inline void virtio_ready(u16 port) { outb(port+18,7); }
typedef struct { u64 addr; u32 len; u16 flags,next; } Desc;
typedef struct { u32 id,len; } Used;
typedef struct {
    Desc *desc;
    volatile u16 *avail,*used;
    u16 port,id,size,tail;
} Ring;
static inline u64 dma(const void *p) { return (u64)p>=DIRECT?(u64)p-DIRECT:(u64)p; }
u16 virtio_device(unsigned id,u32 features);
void ring_init(Ring *,u16,unsigned);
void submit(Ring *,unsigned);
bool complete(Ring *,Used *);
bool data_sector(bool write,u64 lba,void *buf,unsigned n);
bool data_flush(void);
u64 block_init(void);
