#pragma once
#include "kernel.h"
#include "nt_files.h"

/* Single active interface. The driver owns the DMA buffers. Both callbacks
 * finish consuming their frame before returning to the caller. */
typedef struct {
    u8 mac[6];
    bool (*send)(const void *,unsigned);
    void (*poll)(void);
} Ethernet;
void net_receive(const void *,unsigned);
const SfNic *net_interface(bool loopback);
int interface_ioctl(unsigned,u64);
int route_request(const void *,size_t,u32,void *,size_t);
bool virtio_net_init(Ethernet *);
#ifndef __aarch64__
bool e1000_init(Ethernet *);
bool rtl8139_init(Ethernet *);
#endif
