#include "io.h"

/* Primary IDE master, LBA28. */
static bool ready(bool request) {
    for (unsigned i = 0; i < 1000000; i++) {
        u8 status = inb(0x1f7);
        if (status & 0x80) continue;
        if (status & 0x20 || (request && (status & 1))) return false;
        if (!request || (status & 8)) return true;
    }
    return false;
}
/* Transfer one filesystem block per DRQ when the drive accepts SET MULTIPLE
 * MODE. Fall back to the standard sector-at-a-time PIO protocol otherwise. */
bool read_sectors(u32 lba, unsigned count, void *out) {
    static bool probed, multiple;
    if (media_root(NULL)) return media_transfer(false,lba,out,count);
    if (!count || count>8 || lba>(1u<<28)-count || !ready(false)) return false;
    outb(0x1f6, 0xe0 | (lba >> 24));
    for (int i = 0; i < 4; ++i) inb(0x3f6);
    if (!probed && count>1) {
        outb(0x1f2,8); outb(0x1f7,0xc6);
        for (int i=0;i<4;i++) inb(0x3f6);
        if (!ready(false)) return false;
        multiple=!(inb(0x1f7)&1); probed=true;
    }
    outb(0x1f2, count);
    outb(0x1f3, lba); outb(0x1f4, lba >> 8); outb(0x1f5, lba >> 16);
    outb(0x1f7, multiple?0xc4:0x20);
    unsigned batch=multiple?count:1;
    for (unsigned i=0;i<count;i+=batch) {
        if (!ready(true)) return false;
        size_t words=256*batch;
        __asm__ volatile("rep insw":"+D"(out),"+c"(words):"d"(0x1f0):"memory");
    }
    return true;
}
bool read_sector(u32 lba, void *out) { return read_sectors(lba,1,out); }
