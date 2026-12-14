SHELL := /bin/bash
.DELETE_ON_ERROR:
KCC := gcc
WINCC := x86_64-w64-mingw32-gcc
WIN32CC := i686-w64-mingw32-gcc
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
WINLIBS := $(addprefix $(SYS)/,ntdll.dll kernel32.dll kernelbase.dll user32.dll msvcrt.dll ucrtbase.dll vcruntime140.dll shlwapi.dll advapi32.dll ntoskrnl.exe)
WINLIBS += $(addprefix $(SYS)/,shell32.dll bcrypt.dll bcryptprimitives.dll ws2_32.dll userenv.dll wtsapi32.dll gdi32.dll iphlpapi.dll psapi.dll pdh.dll powrprof.dll winmm.dll oleaut32.dll)
WINLIBS += $(SYS)/sc.exe
WIN_TOOLS := taskmgr tasklist regedit reg explorer systeminfo hostname whoami ipconfig getmac tree more find findstr fc attrib xcopy where timeout calc notepad
WINLIBS += $(SYS)/winrun $(SYS)/cmd.exe $(addprefix $(SYS)/,$(addsuffix .exe,$(WIN_TOOLS)))
WOW := build/root/Windows/SysWOW64
WINLIBS += $(addprefix $(WOW)/,ntdll.dll kernel32.dll msvcrt.dll)
MUSL_LOADER ?= /lib/ld-musl-x86_64.so.1
GLIBC_LOADER ?= /lib64/ld-linux-x86-64.so.2
GLIBC ?= /lib/x86_64-linux-gnu/libc.so.6
BASH_BIN ?= /bin/bash
TINFO ?= /lib/x86_64-linux-gnu/libtinfo.so.6
TERMINFO ?= $(firstword $(wildcard /lib/terminfo/l/linux /usr/share/terminfo/l/linux))
XTERMINFO ?= $(firstword $(wildcard /lib/terminfo/x/xterm-256color /usr/share/terminfo/x/xterm-256color))
ROOT := build/root/init build/root/bin/check build/root/bin/native.exe build/root/bin/dynamic \
        build/root/lib/ld-musl-x86_64.so.1 \
        build/root/lib64/ld-linux-x86-64.so.2 build/root/lib/x86_64-linux-gnu/libc.so.6 \
        build/root/bin/glibc build/root/bin/storage \
        $(WINLIBS) \
        build/root/bin/hello.exe build/root/bin/window.exe build/root/bin/client.exe build/root/bin/plugin.dll
IMAGE ?= build/sf.img
MEM ?= 128M
NIC ?= -nic none
export SF_NIC ?= virtio
NIC_virtio := virtio-net-pci,disable-modern=on
NIC_e1000 := e1000
NIC_rtl8139 := rtl8139
USER_NET = -netdev user,id=net0 -device $(or $(NIC_$(SF_NIC)),$(error Expected SF_NIC=virtio, e1000 or rtl8139)),netdev=net0
MACHINE = qemu-system-x86_64 -accel tcg -cpu max -machine pc -m $(MEM) -smp 1 \
        -drive "format=raw,file=$(IMAGE),if=ide,index=0,snapshot=on" -boot c \
        -no-reboot -monitor none $(NIC)
CONSOLE = -chardev stdio,id=console,signal=off -serial chardev:console
QEMU = $(MACHINE) -device isa-debug-exit,iobase=0xf4,iosize=4 $(CONSOLE)

.PHONY: all test run gui screenshot clean app app-image app-gui app-screenshot winapi
all: build/sf.img
winapi: $(WINLIBS)
	python3 tools/winapi.py
test: all build/shell.img
	python3 tools/test.py $(QEMU) -display none
	$(MAKE) -s test-shell
	$(MAKE) -s test-bash
	$(MAKE) -s test-wincli
	$(MAKE) -s shell-screenshot
	$(MAKE) -s test-storage
	$(MAKE) -s test-formats
ifneq ($(strip $(DOCKER_EXPORT)),)
	$(MAKE) -s test-docker-export
endif
	$(MAKE) -s test-distros
	$(MAKE) -s test-nics
	$(MAKE) -s test-policy
	$(MAKE) -s test-services
	$(MAKE) -s test-ptrace
	$(MAKE) -s test-sigsys
	$(MAKE) -s test-native
	$(MAKE) -s test-interop
run: all
	python3 tools/run.py $(QEMU) -display none
gui: all
	$(MACHINE) -serial stdio
screenshot: all
	python3 tools/screenshot.py $(MACHINE)
clean:
	rm -rf build sfrun

HOSTFLAGS := -D_GNU_SOURCE -Os -Wall -Wextra -Werror -fno-stack-protector -fno-pie \
             -idirafter /usr/include -idirafter /usr/include/x86_64-linux-gnu
HOST := $(patsubst %.c,build/%.o,$(wildcard host/*.c)) build/host/x86_64.o
HOST += $(patsubst $(EXT)/src/%.c,build/host/ext/%.o,$(wildcard $(EXT)/src/*.c))
build/host/ext/%.o: $(EXT)/src/%.c Makefile
	@mkdir -p $(@D)
	musl-gcc -Os -fno-strict-aliasing $(EXTFLAGS) -c $< -o $@
build/host/image.o: HOSTFLAGS += $(EXTFLAGS)
build/host/%.o: host/%.c host/sf.h Makefile
	@mkdir -p $(@D)
	musl-gcc $(HOSTFLAGS) -c $< -o $@
build/host/x86_64.o: host/x86_64.S
	@mkdir -p $(@D)
	musl-gcc -c $< -o $@
sfrun: $(HOST)
	musl-gcc -static -no-pie -Wl,-Ttext-segment=0x30000000 -o $@ $^
.PHONY: test-ptrace test-sigsys test-native
test-ptrace: sfrun
	python3 tools/distros.py ptrace
test-sigsys: sfrun
	python3 tools/distros.py sigsys
test-native: sfrun
	python3 tools/native.py

.PHONY: shell shell-gui shell-screenshot test-shell test-bash test-storage
shell shell-gui shell-screenshot test-bash: IMAGE = build/shell.img
test-shell test-storage: IMAGE = build/sfsh.img
shell-screenshot: build/shell.img
	python3 tools/screenshot.py --shell $(MACHINE)
test-storage: build/sfsh.img
	python3 tools/storage.py $(QEMU) -display none
shell-gui: build/shell.img
	python3 tools/run.py $(QEMU)
shell: build/shell.img
	python3 tools/run.py $(QEMU) -display none
test-shell: build/sfsh.img
	python3 tools/serial.py $(QEMU) -display none
test-bash: build/shell.img
	python3 tools/bash_test.py $(QEMU) -display none
.PHONY: test-wincli
test-wincli: IMAGE = build/wincli.img
test-wincli: MEM = 224M
test-wincli: NIC = $(USER_NET)
test-wincli: build/wincli.img
	python3 tools/wincli_test.py $(QEMU) -display none
build/win/wow.exe: tests/wow.c
	@mkdir -p $(@D)
	$(WIN32CC) $(WIN_TARGET) -Wl,--image-base,0x77000000 $< -o $@
build/wincli.img: build/shell.img build/win/wow.exe
	python3 tools/pack.py build/root build/wincli.cpio --shell build/sfinit --bash $(BASH_BIN) $(TINFO) $(TERMINFO) $(XTERMINFO) build/busybox --win-app build/win/wow.exe
	python3 tools/disk.py build/boot.bin build/kernel.bin build/wincli.cpio $@
build/sfsh: user/sfsh.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
build/sfsh.img: build/sfsh $(ROOT) tools/pack.py
	python3 tools/pack.py build/root build/sfsh.cpio --shell $<
	python3 tools/disk.py build/boot.bin build/kernel.bin build/sfsh.cpio $@
build/sfinit: user/init.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
build/busybox: tools/distros.py
	@mkdir -p $(@D)
	PYTHONPATH=tools python3 -c 'from distros import source; import shutil; shutil.copyfile(source("busybox")/"bin/busybox", "$@")'
build/shell.img: build/sfinit build/busybox $(BASH_BIN) $(TINFO) $(TERMINFO) $(XTERMINFO) $(ROOT) tools/pack.py
	python3 tools/pack.py build/root build/shell.cpio --shell $< --bash $(BASH_BIN) $(TINFO) $(TERMINFO) $(XTERMINFO) build/busybox
	python3 tools/disk.py build/boot.bin build/kernel.bin build/shell.cpio $@

build/$(IP)/%.o: $(IP)/%.c include/lwipopts.h include/arch/cc.h
	@mkdir -p $(@D)
	$(KCC) $(KFLAGS) $(IPFLAGS) -Os -w -c $< -o $@
build/kernel/net.o: KFLAGS += $(IPFLAGS)
build/kernel/net.o: include/lwipopts.h include/arch/cc.h
build/kernel/net.o build/kernel/ifconfig.o build/kernel/rtnetlink.o build/kernel/sysfs.o build/kernel/virtio_net.o build/arch/x86_64/e1000.o build/arch/x86_64/rtl8139.o: include/ethernet.h include/nt_files.h
build/$(EXT)/src/%.o: $(EXT)/src/%.c Makefile
	@mkdir -p $(@D)
	$(KCC) $(KFLAGS) $(EXTFLAGS) -Os -w -c $< -o $@
build/kernel/volume.o: KFLAGS += $(EXTFLAGS)
build/%.o: %.c include/kernel.h include/screen.h arch/x86_64/io.h include/nt_services.h arch/x86_64/virtio.h
	@mkdir -p $(@D)
	$(KCC) $(KFLAGS) -c $< -o $@
build/kernel/pe.o: include/pe_start.h
build/kernel/nt.o build/kernel/winpath.o: include/nt_files.h
build/kernel/scm.o: include/nt_scm.h include/win_command.h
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
build/shell.img build/sfsh.img: $(DISK_INPUTS)
.PHONY: boot boot-image test-formats test-docker-export test-distros test-net test-interop
test-formats: $(DISK_INPUTS)
	python3 tools/formats.py
test-docker-export: sfrun $(DISK_INPUTS)
	@test -f "$$DOCKER_EXPORT" || { echo 'DOCKER_EXPORT must name an Alpine docker export tar'; exit 1; }
	python3 tools/docker_export.py "$$DOCKER_EXPORT"
test-interop: sfrun $(DISK_INPUTS)
	python3 tools/interop.py
test-net: build/nettest $(DISK_INPUTS)
	python3 tools/nettest.py
.PHONY: test-tls test-winsock test-policy test-services test-nics
test-nics: build/nettest build/win/winsock.exe $(DISK_INPUTS) $(WINLIBS) build/sfinit build/root/bin/hello.exe
	@set -e; for nic in virtio e1000 rtl8139; do \
		SF_NIC=$$nic python3 tools/nettest.py; \
		SF_NIC=$$nic python3 tools/nettest.py --winsock; \
	done
test-services: build/win/services.exe build/busybox $(DISK_INPUTS) $(WINLIBS) build/sfinit
	python3 tools/services_test.py
test-policy: build/policy build/win/policy.exe $(DISK_INPUTS) $(WINLIBS) build/sfinit
	python3 tools/policy_test.py
build/policy: tests/policy.c include/screen.h
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) -Iinclude $< -o $@
test-winsock: build/win/winsock.exe $(DISK_INPUTS) $(WINLIBS) build/sfinit
	python3 tools/nettest.py --winsock
test-tls: build/busybox $(DISK_INPUTS) $(WINLIBS) build/sfinit
	python3 tools/tls_test.py
build/nettest: tests/network.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
test-distros: $(DISK_INPUTS)
	python3 tools/distros.py qemu
export CMD OPTIONS ROOTFS WIN_APPS
BOOT_DIR ?= build
boot sfos: IMAGE = $(BOOT_DIR)/boot.img
boot: MEM = 384M
boot sfos: NIC = $(USER_NET)
boot: boot-image
boot sfos:
	python3 tools/run.py $(QEMU) -display none -drive "if=none,id=root,format=raw,file=$(BOOT_DIR)/rootfs.ext4" -device virtio-blk-pci,drive=root,disable-modern=on
boot-image: boot-disk
	@test -n "$$ROOTFS" || { echo 'ROOTFS required'; exit 1; }
	tools/mkrootfs.sh "$$ROOTFS" "$(BOOT_DIR)/rootfs.ext4"
boot-disk build/sfos/boot.img: $(DISK_INPUTS) tools/pack.py $(WINLIBS) build/root/bin/hello.exe build/sfinit build/busybox
	@mkdir -p "$(BOOT_DIR)"
	python3 tools/pack.py build/root "$(BOOT_DIR)/boot.cpio" --external --cmd "$$CMD" --options "$$OPTIONS"
	python3 tools/disk.py build/boot.bin build/kernel.bin "$(BOOT_DIR)/boot.cpio" "$(BOOT_DIR)/boot.img"

# The OS project supplies a pristine filesystem. Preserve the writable copy
# across boots, including when only the kernel is rebuilt.
.PHONY: boot-disk sfos sfos-image test-apt test-windows test-winmng
SFOS_FS ?= ../sfos/build/sfos.ext4
SFOS_DIR ?= state/sfos
sfos sfos-image: override BOOT_DIR = $(SFOS_DIR)
build/sfos/boot.img: override BOOT_DIR = build/sfos
build/sfos/boot.img: override WIN_APPS =
sfos-image build/sfos/boot.img: export CMD = /.sfinit sfos
sfos-image build/sfos/boot.img: export OPTIONS = sf.quiet=1
sfos-image build/sfos/boot.img: export SF_TOOLS = 1
sfos-image: boot-disk
	@test -f "$(SFOS_DIR)/rootfs.ext4" || tools/mkrootfs.sh "$(SFOS_FS)" "$(SFOS_DIR)/rootfs.ext4"
sfos: MEM = 896M
sfos: sfos-image
test-apt test-windows: $(DISK_INPUTS) tools/pack.py $(WINLIBS) build/root/bin/hello.exe
test-apt:
	python3 tools/apt_test.py "$(SFOS_FS)"
WIN_TEST := build/win/win10.exe build/win/win11.exe build/root/bin/plugin.dll build/win/sfdevice.sys
test-windows: $(WIN_TEST)
	python3 tools/windows_test.py "$(SFOS_FS)" $(WIN_TEST)
WINMNG ?= ./winmng.exe
test-winmng: build/sfos/boot.img
	python3 tools/winmng_test.py "$(SFOS_FS)" "$(WINMNG)"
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

build/root/init: tests/init.c tests/pty.h tests/child_signal.h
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
WOWFLAGS := $(WINFLAGS) -shared -Wl,-e,0,--kill-at
WOWHDR := runtime/i386/nt.h include/nt_services.h include/pe_start.h
$(WOW)/ntdll.dll build/libnt32.a &: runtime/i386/loader.c $(WOWHDR)
	@mkdir -p $(WOW)
	$(WIN32CC) $(WOWFLAGS) -Wl,--image-base,0x77000000,--out-implib,build/libnt32.a $< -o $(WOW)/ntdll.dll
$(WOW)/kernel32.dll: runtime/i386/kernel32.c runtime/winbase.c runtime/win.h $(WOWHDR) include/nt_files.h include/win_command.h build/libnt32.a
	$(WIN32CC) $(WOWFLAGS) -Wl,--image-base,0x76000000 $(filter %.c,$^) build/libnt32.a -lgcc -o $@
$(WOW)/msvcrt.dll: runtime/msvcrt.c runtime/i386/stdio.c include/pe_start.h third_party/nanoprintf.h
	@mkdir -p $(WOW)
	$(WIN32CC) $(WOWFLAGS) -Wl,--image-base,0x75000000 $(filter %.c,$^) -lkernel32 -lgcc -o $@
WIN_TARGET := -Os -s -Wall -Wextra -Werror -D_WIN32_WINNT=0x0a00 -Wl,--no-insert-timestamp,--subsystem,console:10.0
$(SYS)/sc.exe: user/sc.c
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) $< -o $@ -ladvapi32
$(SYS)/cmd.exe: user/cmd.c user/wincli.h include/win_command.h
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) -Iinclude $< -o $@
$(SYS)/winrun: $(SYS)/cmd.exe
	cp $< $@
build/win/tools.exe: user/wintools.c user/wincli.h
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) $< -o $@ -luser32 -ladvapi32 -liphlpapi
$(addprefix $(SYS)/,$(addsuffix .exe,$(WIN_TOOLS))): build/win/tools.exe
	@mkdir -p $(@D)
	cp $< $@
build/win/winsock.exe: tests/winsock.c
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) $< -o $@ -lws2_32 -liphlpapi
build/win/policy.exe: tests/policy.c
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) $< -o $@ -lws2_32 -ladvapi32 -luser32 -lgdi32
build/win/services.exe: tests/services.c
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) $< -o $@ -ladvapi32 -lws2_32
build/win/win10.exe: tests/win10.c
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) -DNTDDI_VERSION=0x0A000008 $< -o $@ -lsynchronization
build/win/win11.exe: tests/win11.c tests/winfiles.c tests/wingdi.c
	@mkdir -p $(@D)
	$(WINCC) $(WIN_TARGET) -DNTDDI_VERSION=0x0A000010 -D_UCRT $^ -o $@ -lucrt -lntdll -ladvapi32 -lpsapi -lpdh -luser32 -lgdi32
build/win/sfdevice.sys: tests/sfdevice.c
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -Wl,-e,DriverEntry,--subsystem,native,--image-base,0x1e0000000 $< -o $@ -lntoskrnl
MATH := third_party/musl-math
MATH_OBJS := $(patsubst $(MATH)/%.c,build/win/math/%.o,$(wildcard $(MATH)/*.c))
build/win/math/%.o: $(MATH)/%.c $(wildcard $(MATH)/*.h)
	@mkdir -p $(@D)
	$(WINCC) -O2 -ffreestanding -ffp-contract=off -I$(MATH) -c $< -o $@
$(SYS)/msvcrt.dll: runtime/msvcrt.c runtime/crt_io.c runtime/crt_start.c runtime/jump.S runtime/crt.h third_party/nanoprintf.h include/nt_files.h include/pe_start.h runtime/crt.def $(MATH_OBJS) build/libntdll.a
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x180000000 $(filter %.c %.S %.def %.o %.a,$^) -o $@ -lkernel32 -lgcc
$(SYS)/ntdll.dll build/libntdll.a &: runtime/ntdll.S runtime/loader.c runtime/unwind.c runtime/wdm.c runtime/rtl.c include/nt_services.h include/pe_start.h
	@mkdir -p $(SYS)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--export-all-symbols,--image-base,0x180000000,--out-implib,build/libntdll.a $(filter %.S %.c,$^) -o $(SYS)/ntdll.dll
WIN_TIME := $(addprefix build/win/math/,__secs_to_tm.o __tm_to_secs.o __year_to_secs.o __month_to_secs.o)
$(SYS)/kernel32.dll: runtime/kernel32.c runtime/kernel32.def runtime/winbase.c runtime/winfile.c runtime/winsys.c runtime/winsync.c runtime/winheap.c runtime/winprocess.c runtime/winlocale.c runtime/winextra.c runtime/win.h include/nt_files.h include/pe_start.h include/win_command.h build/libntdll.a $(WIN_TIME)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x190000000 $(filter %.c %.def %.o %.a,$^) -o $@
$(SYS)/user32.dll $(SYS)/gdi32.dll: runtime/display.h include/screen.h
$(SYS)/user32.dll: runtime/user32.c build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1a0000000 $(filter %.c %.a,$^) -o $@ -lkernel32
$(SYS)/advapi32.dll: runtime/advapi32.c runtime/services.c runtime/scm.c include/nt_scm.h build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1d0000000 $(filter %.c %.a,$^) -o $@ -lkernel32 -lgcc
$(SYS)/shell32.dll: runtime/shell32.c third_party/wine/argv.c runtime/shell32.def
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1e1000000 $^ -o $@ -lkernel32
$(SYS)/bcryptprimitives.dll: runtime/bcryptprimitives.def runtime/forward.S
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1e2000000 $^ -o $@
$(SYS)/%.dll: runtime/%.c build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--enable-auto-image-base $(filter %.c %.a,$^) -o $@ -lkernel32 -lgcc
$(SYS)/iphlpapi.dll $(SYS)/ws2_32.dll: include/nt_files.h
$(SYS)/shlwapi.dll: runtime/shlwapi.c
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1b0000000 $< -o $@ -lkernel32
build/win/ucrtbase.def: $(SYS)/msvcrt.dll tools/winapi.py
	python3 tools/winapi.py --forward $< $@
build/win/kernelbase.def: $(SYS)/kernel32.dll tools/winapi.py
	@mkdir -p $(@D)
	python3 tools/winapi.py --forward $< $@
$(SYS)/ucrtbase.dll: build/win/ucrtbase.def
$(SYS)/kernelbase.dll: build/win/kernelbase.def
$(SYS)/vcruntime140.dll: runtime/vcruntime140.def
$(SYS)/ntoskrnl.exe: runtime/ntoskrnl.def
$(SYS)/ucrtbase.dll $(SYS)/kernelbase.dll $(SYS)/vcruntime140.dll $(SYS)/ntoskrnl.exe: runtime/forward.S
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1c0000000 $^ -o $@
build/initramfs: $(ROOT) tools/pack.py
	python3 tools/pack.py build/root $@

include arch/aarch64/Makefile
include user/screen/Makefile
