#pragma once
#include <stdint.h>

/* SF's private loader block in the PEB. Only user code invokes PE callbacks. */
#define PE_MODULES 32
#define PE_START_OFFSET 0x400
#define PE_TLS_VECTOR 0x400
#define PE_TLS_DATA 0x500
#define PE_STDIO 0x20 /* StandardInput, StandardOutput, StandardError in x64 process parameters */
#define PE_ARGV 0x100
#define PE_ENVP 0x310
#define PE_PARAMS_SIZE 0x22000
typedef struct {
    uint64_t base, entry, callbacks, initial_data;
    uint32_t initial_size, tls_offset;
} PeModule;
typedef struct {
    uint64_t executable;
    uint32_t count, reserved;
    PeModule modules[PE_MODULES];
} PeStart;
