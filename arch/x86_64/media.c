#include "io.h"

/* The boot sector remains at 0000:7c00. Use its drive number even when
 * other disks have identical partition tables. The stub in entry.S uses
 * a 64 KiB bounce buffer so no transfer crosses a real-mode segment. */
extern bool bios_disk(void);
typedef struct PACKED {
    u8 size,zero;
    u16 count,offset,segment;
    u64 sector;
    u16 function;
} Packet;

static void interrupts(u8 master,u8 slave,u8 mask1,u8 mask2) {
    outb(0x20,0x11); outb(0xa0,0x11);
    outb(0x21,master); outb(0xa1,slave);
    outb(0x21,4); outb(0xa1,2);
    outb(0x21,1); outb(0xa1,1);
    outb(0x21,mask1); outb(0xa1,mask2);
}

bool media_transfer(bool write,u32 sector,void *buf,unsigned count) {
    Packet *packet=phys(0x9000);
    void *bounce=phys(0x10000);
    u8 *p=buf;
    while (count) {
        unsigned n=MIN(count,127u);
        *packet=(Packet){16,0,n,0,0x1000,sector,write?0x4300:0x4200};
        if (write) memcpy(bounce,p,n*512);
        /* Restore the BIOS IRQ vectors while INT 13h runs. IRQ1 and IRQ12
         * stay masked so firmware cannot consume pending keyboard/mouse input. */
        interrupts(8,0x70,0xfa,0x3e);
        bool ok=bios_disk();
        interrupts(32,40,0xfe,0xff);
        if (!ok || packet->count!=n) return false;
        if (!write) memcpy(p,bounce,n*512);
        p+=n*512; count-=n; sector+=n;
    }
    return true;
}

u32 media_root(u32 *first) {
    const u8 *mbr=phys(0x7c00);
    if (memcmp(mbr+440,"SFR1",4)) return 0;
    u32 start,length,fat,blocks;
    memcpy(&start,mbr+486,4); memcpy(&length,mbr+490,4);
    memcpy(&fat,mbr+470,4); memcpy(&blocks,mbr+474,4);
    CHECK(mbr[482]==0x83 && length>=4 && start>=(u64)fat+blocks && (u64)start+length<=UINT32_MAX);
    if (first) *first=start;
    return length;
}
