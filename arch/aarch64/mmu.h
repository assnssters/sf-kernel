#pragma once
#include "kernel.h"
#define ARM_RO (1ull<<7)
#define ARM_UXN (1ull<<54)
#define ARM_PXN (1ull<<53)
/* 4 KiB stage 1 descriptors, inner shareable normal memory, EL0 access. */
#define ARM_PAGE (ARM_PXN|0x742ull)
static inline void arm_kernel_blocks(u64 *l1,u64 *l2) {
    l1[1]=0x40000701ull|ARM_UXN;
    /* GIC, PL011, PL031 and virtio MMIO. Device-nGnRnE at MAIR index 1. */
    for (u64 i=64;i<=80;i++) l2[i]=(i<<21)|0x405|ARM_PXN|ARM_UXN;
}
