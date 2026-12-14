#include "kernel.h"

static void check_memory(void) {
    size_t before = free_pages();
    void *a = kmalloc(77), *b = kmalloc(4097), *c = kmalloc(10);
    CHECK(a && b && c && a != c);
    kfree(a); kfree(b); kfree(c);
    Vm *vm = vm_create();
    u64 va = 0x400000;
    CHECK(vm && vm_map(vm, va, PAGE * 2, RW | NX));
    CHECK(!vm_check(vm, 0x100000, 1, 0));
    CHECK(vm_put(vm, va + PAGE - 1, "AB", 2));
    Vm *child = vm_copy(vm);
    char bytes[2];
    CHECK(child && vm_put(child, va + PAGE, "C", 1));
    CHECK(vm_get(vm, bytes, va + PAGE - 1, 2) && bytes[1] == 'B');
    CHECK(vm_protect(vm, va, PAGE, 0) && !vm_check(vm, va, 1, RW));
    vm_release(vm); vm_release(child);
    CHECK(free_pages() == before);
    logstr("[pass] PMM heap page isolation fork copy reclaim\n");
}
void kernel_main(void) {
    serial_init();
    logstr("SF kernel " ARCH_NAME "\n");
    arch_init();
    memory_init();
    check_memory();
#ifndef __aarch64__
    video_init();
#endif
    vfs_init();
    policy_init();
    net_init();
    sysfs_init();
    run_init();
}
