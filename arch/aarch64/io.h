#pragma once
#include "kernel.h"
#define MMIO(addr) (*(volatile u32 *)(u64)(addr))
#define SYSREG(reg) ({ u64 value; __asm__ volatile("mrs %0," #reg : "=r"(value)); value; })
#define WRITE_REG(reg,v) __asm__ volatile("msr " #reg ",%0" :: "r"((u64)(v)) : "memory")
static inline void arch_pause(void) { __asm__ volatile("yield"); }
static inline u64 arch_counter(void) { return SYSREG(cntvct_el0); }
static inline void serial_byte(u8 c) {
    while (MMIO(0x09000018)&32) arch_pause();
    MMIO(0x09000000)=c;
}
