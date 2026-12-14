#include "kernel.h"

void kernel_main(void) {
    serial_init();
    logstr("SF kernel " ARCH_NAME "\n");
    arch_init();
    memory_init();
#ifndef __aarch64__
    video_init();
#endif
    vfs_init();
    policy_init();
    net_init();
    sysfs_init();
    run_init();
}
