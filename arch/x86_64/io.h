#pragma once
#include "kernel.h"
u32 pci_bar0(u16,u16,bool);
bool media_transfer(bool,u32,void *,unsigned);
u32 media_root(u32 *);
static inline u64 dma(const void *p) { return (u64)p>=DIRECT?(u64)p-DIRECT:(u64)p; }
static inline u32 arch_counter(void) {
    u32 value;
    __asm__ volatile("rdtsc":"=a"(value)::"rdx"); return value;
}
static inline void arch_pause(void) { __asm__ volatile("pause"); }
static inline void outw(u16 p,u16 v) { __asm__ volatile("outw %0,%1"::"a"(v),"Nd"(p)); }
static inline void outl(u16 p,u32 v) { __asm__ volatile("outl %0,%1"::"a"(v),"Nd"(p)); }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0":"=a"(v):"Nd"(p)); return v; }
static inline void outb(u16 port, u8 val) {
    __asm__ volatile("outb %0,%1" :: "a"(val), "Nd"(port));
}
static inline u8 inb(u16 port) {
    u8 v;
    __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline u16 inw(u16 port) {
    u16 v;
    __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(port));
    return v;
}
static inline void wrmsr(u32 n, u64 value) {
    __asm__ volatile("wrmsr" :: "c"(n), "a"((u32)value), "d"((u32)(value >> 32)));
}
