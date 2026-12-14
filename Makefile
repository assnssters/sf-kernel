SHELL := /bin/bash
# Ordinary users may have e2fsprogs and dosfstools outside their login PATH.
export PATH := $(PATH):/usr/sbin:/sbin
.DELETE_ON_ERROR:
KCC := gcc
WINCC := x86_64-w64-mingw32-gcc
KFLAGS := -std=gnu11 -O2 -g -m64 -mno-red-zone -mgeneral-regs-only -ffreestanding \
          -fno-pie -fno-stack-protector -fno-asynchronous-unwind-tables -fno-strict-aliasing \
          -Wall -Wextra -Werror -Iinclude -Iarch/x86_64
WINFLAGS := -Os -ffreestanding -fno-stack-protector -nostdlib -s -Wall -Wextra -Werror \
            -Wl,--no-insert-timestamp -Iinclude
ELFFLAGS := -static -Os -s -Wall -Wextra -Werror -Wl,--build-id=none
EXT := third_party/lwext4
EXTFLAGS := -I$(EXT)/include -U_FORTIFY_SOURCE -DCONFIG_USE_DEFAULT_CFG=1 -DCONFIG_DEBUG_PRINTF=0 -DCONFIG_DEBUG_ASSERT=0 \
            -DCONFIG_BLOCK_DEV_CACHE_SIZE=64 -DCONFIG_JOURNALING_ENABLE=0 -DCONFIG_XATTR_ENABLE=0
KERNEL := $(patsubst %.c,build/%.o,$(wildcard kernel/*.c arch/x86_64/*.c $(EXT)/src/*.c)) build/entry.o
KFLAGS += -ffunction-sections -fdata-sections
IP := third_party/lwip
IPFLAGS := -I$(IP)/include -U_FORTIFY_SOURCE
KERNEL += $(patsubst %.c,build/%.o,$(wildcard $(IP)/core/*.c $(IP)/core/ipv4/*.c $(IP)/netif/*.c))
SYS := build/root/Windows/System32
MUSL_LOADER ?= /lib/ld-musl-x86_64.so.1
GLIBC_LOADER ?= /lib64/ld-linux-x86-64.so.2
GLIBC ?= /lib/x86_64-linux-gnu/libc.so.6
ROOT := build/root/init build/root/bin/check build/root/bin/native.exe build/root/bin/dynamic \
        build/root/lib/ld-musl-x86_64.so.1 \
        build/root/lib64/ld-linux-x86-64.so.2 build/root/lib/x86_64-linux-gnu/libc.so.6 \
        build/root/bin/glibc build/root/bin/storage \
        $(SYS)/ntdll.dll $(SYS)/kernel32.dll $(SYS)/user32.dll $(SYS)/msvcrt.dll \
        build/root/bin/hello.exe build/root/bin/window.exe build/root/bin/client.exe build/root/bin/plugin.dll
IMAGE ?= build/sf.img
MEM ?= 128M
NIC ?= -nic none
MACHINE = qemu-system-x86_64 -accel tcg -cpu max -machine pc -m $(MEM) -smp 1 \
        -drive format=raw,file=$(IMAGE),if=ide,index=0,snapshot=on -boot c \
        -no-reboot -monitor none $(NIC)
QEMU = $(MACHINE) -device isa-debug-exit,iobase=0xf4,iosize=4 -chardev stdio,id=console,signal=off -serial chardev:console

.PHONY: all test run gui screenshot clean app app-image app-gui app-screenshot
all: build/sf.img
test: all build/shell.img
	+python3 tools/suite.py
.PHONY: test-base test-rootfs
test-base: all
	python3 tools/test.py $(QEMU) -display none
test-rootfs: build/abi
	python3 tools/imports.py
build/abi: tests/abi.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) -pthread $< -o $@
run: all
	python3 tools/run.py $(QEMU) -display none
gui: all
	$(MACHINE) -serial stdio
screenshot: all
	python3 tools/screenshot.py $(MACHINE)
clean:
	rm -rf build sfrun

HOSTEXT := $(patsubst %.c,build/host/%.o,$(wildcard $(EXT)/src/*.c))
.PHONY: test-sfrun
test-sfrun: sfrun
	python3 tools/distros.py ptrace
	python3 tools/distros.py trap
	python3 tools/native.py
build/host/$(EXT)/src/%.o: $(EXT)/src/%.c $(wildcard $(EXT)/include/*.h) Makefile
	@mkdir -p $(@D)
	gcc -Os -ffunction-sections -fdata-sections $(EXTFLAGS) -c $< -o $@
sfrun: $(wildcard host/*.c host/*.h) $(HOSTEXT) Makefile
	gcc -static -no-pie -Wl,-Ttext-segment=0x50000000,--gc-sections -O2 -g -fno-stack-protector \
	    -Wall -Wextra -Werror $(EXTFLAGS) host/*.c $(HOSTEXT) -o $@

.PHONY: shell shell-gui shell-screenshot test-shell test-storage
shell shell-gui shell-screenshot test-shell test-storage: IMAGE = build/shell.img
test-storage: build/shell.img
	python3 tools/storage.py $(QEMU) -display none
shell-gui: build/shell.img
	$(MACHINE) -serial stdio
shell-screenshot: build/shell.img
	python3 tools/screenshot.py --shell $(MACHINE)
shell: build/shell.img
	python3 tools/run.py $(QEMU) -display none
test-shell: build/shell.img
	python3 tools/serial.py $(QEMU) -display none
build/sfsh: user/sfsh.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
build/shell.img: build/sfsh $(ROOT) tools/pack.py
	python3 tools/pack.py build/root build/shell.cpio --shell $<
	python3 tools/disk.py build/boot.bin build/kernel.bin build/shell.cpio $@

build/$(IP)/%.o: $(IP)/%.c include/lwipopts.h include/arch/cc.h
	@mkdir -p $(@D)
	$(KCC) $(KFLAGS) $(IPFLAGS) -Os -w -c $< -o $@
build/kernel/net.o: KFLAGS += $(IPFLAGS)
build/kernel/net.o: include/lwipopts.h include/arch/cc.h
build/$(EXT)/src/%.o: $(EXT)/src/%.c $(wildcard $(EXT)/include/*.h) Makefile
	@mkdir -p $(@D)
	$(KCC) $(KFLAGS) $(EXTFLAGS) -Os -w -c $< -o $@
build/kernel/volume.o: KFLAGS += $(EXTFLAGS)
build/%.o: %.c include/kernel.h arch/x86_64/io.h include/nt_services.h arch/x86_64/virtio.h
	@mkdir -p $(@D)
	$(KCC) $(KFLAGS) -c $< -o $@
build/kernel/pe.o: include/pe_start.h
build/entry.o: arch/x86_64/entry.S
	@mkdir -p $(@D)
	$(KCC) -m64 -c $< -o $@
build/kernel.elf: $(KERNEL) arch/x86_64/link.ld
	ld -m elf_x86_64 --gc-sections -nostdlib -z noexecstack -T arch/x86_64/link.ld -o $@ $(KERNEL)
build/kernel.bin: build/kernel.elf
	objcopy -O binary $< $@
build/boot.o: arch/x86_64/boot.S build/kernel.bin
	$(KCC) -m64 -DKERNEL_SECTORS=$$((($$(stat -c%s build/kernel.bin)+511)/512)) -c $< -o $@
build/boot.bin: build/boot.o
	ld -m elf_x86_64 -Ttext=0x7c00 --oformat=binary -o $@ $<
DISK_INPUTS := build/boot.bin build/kernel.bin tools/disk.py tools/fat.py $(wildcard tests/disk/*) tests/disk
test-rootfs: $(DISK_INPUTS)
build/shell.img: $(DISK_INPUTS)
.PHONY: boot boot-image boot-screenshot test-distros test-net test-interop
build/sockets: tests/sockets.c
	@mkdir -p build
	musl-gcc $(ELFFLAGS) $< -o $@
test-net: build/sockets $(DISK_INPUTS)
	timeout 20 $(MAKE) -s app APP=build/sockets >build/sockets.log
	cat build/sockets.log
	python3 tools/network.py
test-distros: $(DISK_INPUTS)
	python3 tools/distros.py qemu
test-interop: sfrun $(DISK_INPUTS)
	python3 tools/interop.py
ROOT_DISK ?= build/rootfs.ext4
export CMD OPTIONS ROOTFS ROOT_DISK
boot boot-image boot-screenshot: IMAGE = build/boot.img
boot boot-screenshot: MEM = 384M
boot boot-screenshot: NIC = -netdev user,id=n -device virtio-net-pci,netdev=n,disable-modern=on
ROOT_DRIVE = -drive "if=none,id=root,format=raw,file=$$ROOT_DISK" -device virtio-blk-pci,drive=root,disable-modern=on
boot: boot-image
	python3 tools/run.py $(QEMU) -display none $(ROOT_DRIVE)
boot-screenshot: boot-image
	python3 tools/screenshot.py --rootfs $(MACHINE) $(ROOT_DRIVE)
boot-image: $(DISK_INPUTS) tools/pack.py
	@test -n "$$ROOTFS" || { echo 'ROOTFS required'; exit 1; }
	tools/mkrootfs.sh "$$ROOTFS" "$$ROOT_DISK"
	python3 tools/pack.py build/root build/boot.cpio --external --cmd "$$CMD" --options "$$OPTIONS"
	python3 tools/disk.py build/boot.bin build/kernel.bin build/boot.cpio build/boot.img
build/sf.img: build/initramfs $(DISK_INPUTS)
	python3 tools/disk.py build/boot.bin build/kernel.bin $< $@
app-image: $(ROOT) $(DISK_INPUTS)
	python3 tools/pack.py build/root build/app.cpio --app "$(APP)" $(foreach dll,$(DLLS),--dll "$(dll)")
	python3 tools/disk.py build/boot.bin build/kernel.bin build/app.cpio build/app.img
app app-gui app-screenshot: IMAGE = build/app.img
app: app-image
	python3 tools/run.py $(QEMU) -display none
app-gui: app-image
	$(MACHINE) -serial stdio
app-screenshot: app-image
	python3 tools/screenshot.py --app $(MACHINE)

build/root/init: tests/init.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
build/root/bin/check: tests/check.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
build/root/bin/storage: tests/storage.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
build/root/lib/ld-musl-x86_64.so.1: $(MUSL_LOADER)
	@mkdir -p $(@D)
	cp -L $< $@
build/root/lib64/ld-linux-x86-64.so.2: $(GLIBC_LOADER)
	@mkdir -p $(@D)
	cp -L $< $@
build/root/lib/x86_64-linux-gnu/libc.so.6: $(GLIBC)
	@mkdir -p $(@D)
	cp -L $< $@
build/root/bin/glibc: examples/hello.c
	@mkdir -p $(@D)
	gcc -Os -s $< -o $@
build/root/bin/dynamic: tests/dynamic.c
	@mkdir -p $(@D)
	musl-gcc -pthread -fPIE -pie $(filter-out -static,$(ELFFLAGS)) $< -o $@
build/root/bin/native.exe: tests/windows.c
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -Wl,-e,start,--subsystem,windows $< -o $@ -lkernel32 -lntdll -luser32
build/root/bin/hello.exe: examples/hello.c
	@mkdir -p $(@D)
	$(WINCC) -Os -s -Wl,--no-insert-timestamp $< -o $@
build/root/bin/window.exe: examples/window.c
	@mkdir -p $(@D)
	$(WINCC) -Os -s -mwindows -Wl,--no-insert-timestamp $< -o $@
build/root/bin/plugin.dll build/libplugin.a &: tests/plugin.c tests/plugin.def
	@mkdir -p build/root/bin
	$(WINCC) -Os -s -shared -Wl,--no-insert-timestamp,--out-implib,build/libplugin.a $^ -o build/root/bin/plugin.dll
build/root/bin/client.exe: tests/client.c build/libplugin.a
	@mkdir -p $(@D)
	$(WINCC) -Os -s -Wl,--no-insert-timestamp $^ -o $@
$(SYS)/msvcrt.dll: runtime/msvcrt.c
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x180000000 $< -o $@ -lkernel32
$(SYS)/ntdll.dll build/libntdll.a &: runtime/ntdll.S runtime/loader.c include/nt_services.h include/pe_start.h
	@mkdir -p $(SYS)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--export-all-symbols,--image-base,0x180000000,--out-implib,build/libntdll.a $(filter %.S %.c,$^) -o $(SYS)/ntdll.dll
$(SYS)/kernel32.dll: runtime/kernel32.c runtime/winbase.c build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x190000000 $^ -o $@
$(SYS)/user32.dll: runtime/user32.c build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x180000000 $^ -o $@
build/initramfs: $(ROOT) tools/pack.py
	python3 tools/pack.py build/root $@
