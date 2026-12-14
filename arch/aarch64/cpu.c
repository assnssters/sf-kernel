#include "io.h"
#include "mmu.h"

_Static_assert(sizeof(Frame)==288 && offsetof(Frame,rsp)==248,"entry.S frame");
_Alignas(4096) u64 boot_pml4[512];
static _Alignas(4096) u64 l1[512],l2[512];
static u64 period,deadline;
u64 boot_time,ticks;
extern void arm_save_fp(void *),arm_load_fp(void *);

void serial_init(void) {
    MMIO(0x09000030)=0x301;
    MMIO(0x0900002c)=0x70;
}
_Noreturn void halt(int status) {
    (void)status;
    /* PSCI SYSTEM_OFF, QEMU virt with virtualization disabled. */
    __asm__ volatile("mov x0,#0x84000000; add x0,x0,#8; hvc #0" ::: "x0","memory");
    for (;;) __asm__ volatile("wfi");
}
static void fault_info(void) {
    logstr("[exception] esr="); hex(SYSREG(esr_el1));
    logstr(" pc="); hex(SYSREG(elr_el1)); logstr(" far="); hex(SYSREG(far_el1)); putc('\n');
}
_Noreturn void kernel_fault(void) { fault_info(); panic("EL1 exception"); }

void arch_init(void) {
    CHECK(SYSREG(CurrentEL)==4);
    boot_pml4[0]=(u64)l1|3;
    l1[0]=(u64)l2|3;
    arm_kernel_blocks(l1,l2);
    WRITE_REG(mair_el1,0xff);
    /* 48-bit userspace, 4 KiB granule, TTBR1 disabled. */
    WRITE_REG(tcr_el1,(2ull<<32)|(1<<23)|(16<<16)|0x3510);
    vm_switch(NULL);
    WRITE_REG(sctlr_el1,(SYSREG(sctlr_el1)|1|(1<<26)|(1<<15))&~0x1006ull);
    __asm__ volatile("isb" ::: "memory");
    boot_time=MMIO(0x09010000);
    /* GICv2 virtual counter PPI 27. Only user execution unmasks IRQs. */
    MMIO(0x08000000)=1;
    MMIO(0x08000100)=1u<<27;
    MMIO(0x08010004)=0xff;
    MMIO(0x08010000)=1;
    period=SYSREG(cntfrq_el0)/HZ;
    deadline=arch_counter()+period;
    WRITE_REG(cntv_cval_el0,deadline);
    WRITE_REG(cntv_ctl_el0,1);
    WRITE_REG(cntkctl_el1,2);
    logstr("[cpu] EL1 MMU GICv2 PL011 timer=100Hz\n");
}
static void tick(void) {
    u32 irq=MMIO(0x0801000c);
    u64 now=arch_counter();
    if (now>=deadline) {
        u64 elapsed=(now-deadline)/period+1;
        ticks+=elapsed; deadline+=elapsed*period;
        WRITE_REG(cntv_cval_el0,deadline);
        __asm__ volatile("isb");
        if (current) tty_poll();
        net_poll();
    }
    if ((irq&1023)<1020) MMIO(0x08010010)=irq;
}
void arch_idle(void) { __asm__ volatile("dsb sy; wfi"); tick(); }
void arch_reset_fp(void *fp) { memset(fp,0,512); }
void arch_activate(Vm *vm,u64 tls,u64 gs) {
    (void)gs;
    vm_switch(vm);
    WRITE_REG(tpidr_el0,tls);
    arm_load_fp(current->fp);
}
Frame *arm_trap(Frame *frame,bool irq) {
    current->frame=*frame;
    current->fs=SYSREG(tpidr_el0);
    arm_save_fp(current->fp);
    if (irq) tick();
    else if ((SYSREG(esr_el1)>>26)==0x15) arm_call(&current->frame);
    else { fault_info(); task_fault((SYSREG(esr_el1)>>26)==0?4:11); }
    return schedule(irq);
}
i64 random_bytes(u64 dst,size_t n) {
    if (!vm_check(current->vm,dst,n,RW)) return -E_FAULT;
    if (!(SYSREG(id_aa64isar0_el1)>>60)) return -E_IO;
    for (size_t i=0;i<n;i+=8) {
        u64 bits; unsigned ok,tries=10;
        do {
            __asm__ volatile("mrs %0,S3_3_C2_C4_0; cset %w1,ne":"=r"(bits),"=r"(ok)::"cc");
        } while (!ok && --tries);
        if (!ok) return -E_IO;
        memcpy((void *)(dst+i),&bits,MIN(n-i,8));
    }
    return n;
}
