#pragma once
#include <stdint.h>

/* SF's private loader block in the PEB. Only user code invokes PE callbacks. */
#define PE_MODULES 12
#define PE_START_OFFSET 0x400
#define PE_TLS_VECTOR 0x400
#define PE_TLS_DATA 0x480
typedef struct {
    uint64_t base, entry, callbacks, initial_data;
    uint32_t initial_size, tls_offset;
} PeModule;
typedef struct {
    uint64_t executable;
    uint32_t count;
    PeModule modules[PE_MODULES];
} PeStart;
