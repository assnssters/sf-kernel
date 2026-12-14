#pragma once
#include <stdint.h>
#include "nt_services.h"
#include "pe_start.h"

#define NUMBER(name, id) name = id,
enum Service { NT_SERVICES(NUMBER) };
#define API __declspec(dllexport) __stdcall
#define EXPORT __declspec(dllexport)
#define PTR(x) ((uintptr_t)(x))
#define call(n,...) service(n,(uint64_t[11]){__VA_ARGS__})
static inline unsigned service(unsigned n,const uint64_t *slots) {
    __asm__ volatile("int $0x80":"+a"(n):"d"(slots):"memory","cc");
    return n;
}
static inline char *peb(void) {
    char *base;
    __asm__("movl %%fs:0x30,%0":"=r"(base));
    return base;
}
