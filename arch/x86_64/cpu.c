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
u64 ticks,boot_time;
u64 user_time,idle_time;
static u64 tsc_start,tsc_mhz,last_user,idle_start;

static u64 timestamp(void) {
    u32 lo,hi;
    __asm__ volatile("rdtsc":"=a"(lo),"=d"(hi)::"memory");
    return ((u64)hi<<32)|lo;
}
/* The periodic PIT interrupt is masked throughout a syscall. Calibrate the
 * TSC once with channel 2 to measure time spent inside synchronous I/O. */
static void calibrate_clock(void) {
    u8 saved=inb(0x61);
    outb(0x61,saved&~3);
    outb(0x43,0xb0);
    u16 count=1193182/HZ;
    outb(0x42,count); outb(0x42,count>>8);
    tsc_start=timestamp();
    outb(0x61,(saved&~2)|1);
    for (unsigned i=0;i<1000000;i++) if (inb(0x61)&32) {
        tsc_mhz=((timestamp()-tsc_start)*HZ+500000)/1000000;
        break;
    }
    outb(0x61,saved);
}
u32 arch_reference_mhz(void) { return tsc_mhz; }
u64 arch_time(void) {
    if (!tsc_mhz) return ticks*(10000000/HZ);
    u64 elapsed=timestamp()-tsc_start;
    return elapsed/tsc_mhz*10+(elapsed%tsc_mhz)*10/tsc_mhz;
}

static u8 cmos(u8 reg) {
    outb(0x70,reg);
    return inb(0x71);
}
static bool leap(unsigned year) { return !(year%4) && (year%100 || !(year%400)); }
/* PC RTC in UTC. Read a consistent snapshot even across a second rollover. */
static u64 rtc_time(void) {
    static const u8 regs[]={0,2,4,7,8,9,0x32};
    static const u8 days[]={31,28,31,30,31,30,31,31,30,31,30,31};
    u8 mode=cmos(11),v[COUNT(regs)];
    for (int retry=0;retry<10000;retry++) {
        if (cmos(10)&128) continue;
        for (unsigned i=0;i<COUNT(regs);i++) v[i]=cmos(regs[i]);
        if ((cmos(10)&128) || v[0]!=cmos(0)) continue;
        bool pm=v[2]&128; v[2]&=127;
        if (!(mode&4)) for (unsigned i=0;i<COUNT(v);i++) v[i]=(v[i]>>4)*10+(v[i]&15);
        if (!(mode&2)) v[2]=v[2]%12+(pm?12:0);
        unsigned year=(v[6]>=19 && v[6]<=21?v[6]:20)*100+v[5];
        if (year<1970 || !v[4] || v[4]>12 || !v[3] || v[3]>31) return 0;
        u64 d=v[3]-1;
        for (unsigned y=1970;y<year;y++) d+=365+leap(y);
        for (unsigned m=1;m<v[4];m++) d+=days[m-1]+(m==2 && leap(year));
        return ((d*24+v[2])*60+v[1])*60+v[0];
    }
    return 0;
}

void arch_init(void) {
    boot_time=rtc_time();
    calibrate_clock();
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
    idt[0x80].type=0xee; /* PE32 user-mode service gate */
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
void arch_idle(void) {
    idle_start=arch_time();
    __asm__ volatile("sti; hlt; cli" ::: "memory");
}
void arch_reset_fp(void *dest) { memcpy(dest, initial_fp, sizeof(initial_fp)); }
void arch_activate(Vm *vm, u64 fs, u64 gs) {
    vm_switch(vm);
    if (vm->pe32) {
        gdt[8]=0x0040f20000000fffull | ((fs&0xffffff)<<16) | ((fs&0xff000000)<<32);
        __asm__ volatile("mov %w0,%%ds; mov %w0,%%es; mov %w1,%%fs"::"r"(0x1b),"r"(0x43):"memory");
    }
    wrmsr(0xc0000100, fs);
    wrmsr(0xc0000101, gs);
    __asm__ volatile("fxrstor64 %0" :: "m"(current->fp));
    last_user=arch_time();
}
Frame *trap(Frame *f) {
    u64 entered=arch_time();
    Vm *caller=NULL;
    if (f->cs&3) {
        caller=current->vm;
        user_time+=entered-last_user;
        caller->user_time+=entered-last_user;
    } else if (f->vector==32) idle_time+=entered-idle_start;
    bool timer = f->vector == 32;
    if (timer) {
        ticks++; outb(0x20, 0x20);
        if (current) tty_poll();
        net_poll();
    }
    if ((f->cs & 3) == 0 && timer) return f; /* idle */
    bool compat=f->vector==0x80 && f->cs==0x3b && caller && caller->pe32;
    if (!timer && f->vector != 256 && !compat) {
        u64 cr2;
        __asm__ volatile("mov %%cr2,%0" : "=r"(cr2));
        /* Present, write, user. Retry the store on the new private page. */
        if (f->vector==14 && f->error==7 && caller && vm_write_copy(caller,cr2)) {
            last_user=arch_time();
            caller->kernel_time+=last_user-entered;
            return f;
        }
        /* Hardware probes (e.g. lscpu) can handle SIGSEGV themselves. */
        unsigned sig=f->vector==6?4:f->vector==0?8:11;
        if (!caller || current->abi!=LINUX || current->actions[sig-1].handler<=1 ||
            (current->sigmask&(1ull<<(sig-1))) || strace_enabled) {
            logstr("[exception] vector="); number(f->vector);
            logstr(" rip="); hex(f->rip); logstr(" cr2="); hex(cr2);
            logstr(" error="); hex(f->error); putc('\n');
        }
        if (!(f->cs & 3)) panic("kernel exception");
    }
    __asm__ volatile("fxsave64 %0" : "=m"(current->fp));
    current->frame = *f;
    if (compat) nt_call32(&current->frame);
    else if (f->vector == 256) {
        if (current->abi == WINDOWS) nt_call(&current->frame);
        else linux_call(&current->frame);
    } else if (!timer) {
        task_fault(f->vector == 6 ? 4 : f->vector == 0 ? 8 : 11);
    }
    if (caller && caller==current->vm) caller->kernel_time+=arch_time()-entered;
    return schedule(timer);
}
