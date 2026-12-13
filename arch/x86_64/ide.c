#include "io.h"

/* Primary IDE master, LBA28. */
static bool ready(bool request) {
    for (unsigned i = 0; i < 1000000; i++) {
        u8 status = inb(0x1f7);
        if (status & 0x80) continue;
        if (status & 0x21) return false;
        if (!request || (status & 8)) return true;
    }
    return false;
}
bool read_sector(u32 lba, void *out) {
    if (lba >= 1u << 28 || !ready(false)) return false;
    outb(0x1f6, 0xe0 | (lba >> 24));
    for (int i = 0; i < 4; ++i) inb(0x3f6);
    outb(0x1f2, 1);
    outb(0x1f3, lba); outb(0x1f4, lba >> 8); outb(0x1f5, lba >> 16);
    outb(0x1f7, 0x20);
    if (!ready(true)) return false;
    for (int i = 0; i < 256; i++) ((u16 *)out)[i] = inw(0x1f0);
    return true;
}
