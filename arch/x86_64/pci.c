#include "io.h"

/* Bus 0, function 0 on QEMU pc. Enable bus mastering only once BAR0 has
 * been assigned in the address space expected by the driver. */
u32 pci_bar0(u16 vendor,u16 device,bool io) {
    for (unsigned dev=0;dev<32;dev++) {
        u32 addr=0x80000000|(dev<<11);
        outl(0xcf8,addr);
        if (inl(0xcfc)!=(((u32)device<<16)|vendor)) continue;
        outl(0xcf8,addr+16);
        u32 bar=inl(0xcfc);
        if ((bar&1)!=io || (io?bar>0xffff:(bar&6)!=0)) continue;
        bar&=io?~3u:~15u;
        if (!bar) continue;
        outl(0xcf8,addr+4);
        outw(0xcfc,inw(0xcfc)|4|(io?1:2));
        return bar;
    }
    return 0;
}
