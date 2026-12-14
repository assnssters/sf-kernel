#include "io.h"

struct PACKED Gate { u16 low, cs; u8 ist, type; u16 middle; u32 high, zero; };
struct PACKED Tss {
    u32 reserved;
    u64 rsp[3], unused, ist[7], unused2;
    u16 unused3, map;
};
static struct Gate idt[256];
static struct Tss tss;
static u8 emergency[8192] __attribute__((aligned(16)));
extern u64 gdt[], vectors[];
extern char stack_end[], syscall_entry[];
static u8 initial_fp[512] __attribute__((aligned(16)));
u64 ticks;

void arch_init(void) {
    tss.rsp[0] = (u64)stack_end;
    tss.ist[0] = (u64)(emergency + sizeof(emergency));
    tss.map = sizeof(tss);
    u64 p = (u64)&tss;
    gdt[5] = (sizeof(tss) - 1) | ((p & 0xffffff) << 16) | (0x89ull << 40) | ((p & 0xff000000) << 32);
    gdt[6] = p >> 32;
    __asm__ volatile("ltr %w0" :: "r"(40));
    for (unsigned i = 0; i < COUNT(idt); ++i) {
        u64 addr = vectors[i];
        idt[i] = (struct Gate){addr, 8, i == 8, 0x8e, addr >> 16, addr >> 32, 0};
    }
    struct PACKED { u16 size; u64 addr; } idtr = {sizeof(idt)-1, (u64)idt};
    __asm__ volatile("lidt %0" :: "m"(idtr));
    wrmsr(0xc0000081, (16ull << 48) | (8ull << 32));
    wrmsr(0xc0000082, (u64)syscall_entry);
    wrmsr(0xc0000084, 0x47700); /* mask IF, DF, TF, NT, AC and IOPL */
    outb(0x20, 0x11); outb(0xa0, 0x11);
    outb(0x21, 32);   outb(0xa1, 40);
    outb(0x21, 4);    outb(0xa1, 2);
    outb(0x21, 1);    outb(0xa1, 1);
    outb(0x21, 0xfe); outb(0xa1, 0xff);
    u16 divisor = 1193182 / HZ;
    outb(0x43, 0x36);
    outb(0x40, divisor); outb(0x40, divisor >> 8);
    __asm__ volatile("fxsave64 %0" : "=m"(initial_fp));
    logstr("[cpu] long mode GDT/TSS IDT syscall PIT=100Hz\n");
}
void arch_reset_fp(void *dest) { memcpy(dest, initial_fp, sizeof(initial_fp)); }
void arch_activate(Vm *vm, u64 fs, u64 gs) {
    vm_switch(vm);
    wrmsr(0xc0000100, fs);
    wrmsr(0xc0000101, gs);
    __asm__ volatile("fxrstor64 %0" :: "m"(current->fp));
}
Frame *trap(Frame *f) {
    bool timer = f->vector == 32;
    if (timer) { ticks++; outb(0x20, 0x20); alarm_tick(); tty_poll(); net_poll(); }
    if ((f->cs & 3) == 0 && timer) return f; /* idle */
    if (!timer && f->vector != 256) {
        u64 cr2;
        __asm__ volatile("mov %%cr2,%0" : "=r"(cr2));
        logstr("[exception] vector="); number(f->vector);
        logstr(" rip="); hex(f->rip); logstr(" cr2="); hex(cr2);
        logstr(" error="); hex(f->error); putc('\n');
        if (!(f->cs & 3)) panic("kernel exception");
    }
    __asm__ volatile("fxsave64 %0" : "=m"(current->fp));
    current->frame = *f;
    if (f->vector == 256) {
        if (current->abi == WINDOWS) nt_call(&current->frame);
        else linux_call(&current->frame);
    } else if (!timer) {
        task_fault(f->vector == 6 ? 4 : f->vector == 0 ? 8 : 11);
    }
    return schedule(timer);
}
