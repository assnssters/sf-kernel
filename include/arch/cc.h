#pragma once
#include <stdint.h>
typedef long ssize_t;
void panic(const char *) __attribute__((noreturn));
uint32_t net_random(void);
#define LWIP_PLATFORM_DIAG(x) ((void)0)
#define LWIP_PLATFORM_ASSERT(x) panic(x)
#define LWIP_RAND() net_random()
#define LWIP_NO_CTYPE_H 1
#define LWIP_NO_UNISTD_H 1
