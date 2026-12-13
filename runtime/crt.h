#pragma once
#define _CRTBLD
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stddef.h>
#include "pe_start.h"
#define EXPORT __declspec(dllexport)
int *_errno(void);
void _lock(unsigned);
void _unlock(unsigned);
void *malloc(size_t);
void free(void *);
size_t strlen(const char *);
char *strerror(int);
void *memcpy(void *,const void *,size_t);
int _strnicmp(const char *,const char *,size_t);
static inline char *teb(void) {
    char *t;
    __asm__("movq %%gs:0x30,%0":"=r"(t));
    return t;
}
static inline long long unix_time(FILETIME ft) {
    return (((uint64_t)ft.dwHighDateTime<<32)|ft.dwLowDateTime)/10000000-11644473600ll;
}
