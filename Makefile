SHELL := /bin/bash
.DEFAULT_GOAL := all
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
export WINDOWS ?= wow64
DESKTOP ?= xfce
ifneq ($(filter off win64 wow64,$(WINDOWS)),$(WINDOWS))
$(error Expected WINDOWS=off, win64 or wow64)
endif
ifneq ($(filter none native plasma xfce,$(DESKTOP)),$(DESKTOP))
$(error Expected DESKTOP=none, native, plasma or xfce)
endif
ifneq ($(words $(WINDOWS))/$(words $(DESKTOP)),1/1)
$(error Choose one WINDOWS and one DESKTOP mode)
endif
WINLIBS := $(addprefix $(SYS)/,$(shell cat runtime/modules.txt))
WOW := build/root/Windows/SysWOW64
ifeq ($(WINDOWS),wow64)
WINLIBS += $(addprefix $(WOW)/,ntdll.dll kernel32.dll msvcrt.dll)
endif
ifeq ($(WINDOWS),off)
WINLIBS :=
endif
ROOT := build/root/lib/ld-musl-x86_64.so.1 build/root/lib64/ld-linux-x86-64.so.2 build/root/lib/x86_64-linux-gnu/libc.so.6 $(WINLIBS)
DISK_INPUTS := build/boot.bin build/kernel.bin tools/disk.py tools/rootfs.py tools/pack.py runtime/modules.txt third_party/wine/COPYING.LIB
MUSL_LOADER ?= /lib/ld-musl-x86_64.so.1
GLIBC_LOADER ?= /lib64/ld-linux-x86-64.so.2
GLIBC ?= /lib/x86_64-linux-gnu/libc.so.6
BASH_BIN ?= /bin/bash
TINFO ?= /lib/x86_64-linux-gnu/libtinfo.so.6
TERMINFO ?= $(firstword $(wildcard /lib/terminfo/l/linux /usr/share/terminfo/l/linux))
XTERMINFO ?= $(firstword $(wildcard /lib/terminfo/x/xterm-256color /usr/share/terminfo/x/xterm-256color))
IMAGE ?= build/sf.img
MEM ?= 128M
NIC ?= -nic none
export SF_NIC ?= virtio
NIC_virtio := virtio-net-pci,disable-modern=on
NIC_e1000 := e1000
NIC_rtl8139 := rtl8139
USER_NET = -netdev user,id=net0 -device $(or $(NIC_$(SF_NIC)),$(error Expected SF_NIC=virtio, e1000 or rtl8139)),netdev=net0
DRIVE = -drive "format=raw,file=$(IMAGE),if=ide,index=0,snapshot=on" -boot c
MACHINE = qemu-system-x86_64 -accel tcg -cpu max -machine pc -m $(MEM) -smp 1 $(DRIVE) -no-reboot -monitor none $(NIC)
CONSOLE = -chardev stdio,id=console,signal=off -serial chardev:console
QEMU = $(MACHINE) -device isa-debug-exit,iobase=0xf4,iosize=4 $(CONSOLE)

.PHONY: all run gui clean shell shell-gui winapi boot boot-image app app-image app-gui FORCE
winapi: $(WINLIBS)
ifneq ($(WINDOWS),off)
	python3 tools/winapi.py --check $(filter $(SYS)/%,$(WINLIBS))
endif
ifeq ($(WINDOWS),wow64)
	python3 tools/winapi.py $(WOW) --check $(filter $(WOW)/%,$(WINLIBS))
endif
ifeq ($(DESKTOP),plasma)
all: plasma-image
gui: plasma-gui
run: plasma-console
else ifeq ($(DESKTOP),xfce)
all: xfce-image
gui: xfce-gui
run: xfce-console
else
all: build/sf.img
run: all
	python3 tools/run.py $(QEMU) -display none
gui: all
	$(MACHINE) -serial stdio
endif
build/sf.img: build/shell.img
	cp --sparse=always --reflink=auto $< $@.tmp
	mv $@.tmp $@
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
shell shell-gui: IMAGE = build/shell.img
shell-gui: build/shell.img
	python3 tools/run.py $(QEMU)
shell: build/shell.img
	python3 tools/run.py $(QEMU) -display none
build/sfsh: user/sfsh.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
build/sfsh.img: build/sfsh $(ROOT) $(DISK_INPUTS) FORCE
	python3 tools/pack.py build/root build/sfsh.cpio --shell $<
	python3 tools/disk.py build/boot.bin build/kernel.bin build/sfsh.cpio $@
build/sfinit: user/init.c
	@mkdir -p $(@D)
	musl-gcc $(ELFFLAGS) $< -o $@
BUSYBOX ?= $(firstword $(wildcard /usr/bin/busybox /bin/busybox $(HOME)/.cache/sf-kernel/sf-busybox/bin/busybox))
build/busybox: $(BUSYBOX)
	@mkdir -p $(@D)
	@file -L "$(BUSYBOX)" | grep -Eq 'static(ally linked|-pie linked)' || { echo 'Install busybox-static or set BUSYBOX to a static binary'; exit 1; }
	cp -L "$(BUSYBOX)" $@
build/shell.img: build/sfinit build/busybox $(BASH_BIN) $(TINFO) $(TERMINFO) $(XTERMINFO) $(ROOT) $(DISK_INPUTS) FORCE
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
export CMD OPTIONS ROOTFS WIN_APPS
BOOT_DIR ?= build
boot: IMAGE = $(BOOT_DIR)/boot.img
boot: MEM = 384M
boot: NIC = $(USER_NET)
boot: boot-image
boot:
	python3 tools/run.py $(QEMU) -display none -drive "if=none,id=root,format=raw,file=$(BOOT_DIR)/rootfs.ext4" -device virtio-blk-pci,drive=root,disable-modern=on
boot-image: boot-disk
	@test -n "$$ROOTFS" || { echo 'ROOTFS required'; exit 1; }
	tools/mkrootfs.sh "$$ROOTFS" "$(BOOT_DIR)/rootfs.ext4"
boot-disk build/sfos/boot.img: $(DISK_INPUTS) $(WINLIBS) build/sfinit build/busybox FORCE
	@mkdir -p "$(BOOT_DIR)"
	python3 tools/pack.py build/root "$(BOOT_DIR)/boot.cpio" --external --cmd "$$CMD" --options "$$OPTIONS" $(GUI_WIN_ARGS)
	python3 tools/disk.py build/boot.bin build/kernel.bin "$(BOOT_DIR)/boot.cpio" "$(BOOT_DIR)/boot.img"
	@printf '%s %s\n' '$(WINDOWS)' '$(DESKTOP)' > "$(BOOT_DIR)/profile"

# The OS project supplies a pristine filesystem. Preserve the writable copy
# across boots, including when only the kernel is rebuilt.
.PHONY: boot-disk sfos sfos-image raw raw-run raw-usb
SFOS_FS ?= ../sfos/build/sfos.ext4
SFOS_DIR ?= state/sfos
build/sfos/boot.img: override BOOT_DIR = build/sfos
build/sfos/boot.img: export CMD = /.sfinit sfos
build/sfos/boot.img: export OPTIONS = sf.quiet=1
ifeq ($(DESKTOP),plasma)
sfos-image: plasma-image
sfos: plasma-console
sfos-gui: plasma-gui
else ifeq ($(DESKTOP),xfce)
sfos-image: xfce-image
sfos: xfce-console
sfos-gui: xfce-gui
else
sfos sfos-image: override BOOT_DIR = $(SFOS_DIR)
sfos-image: export CMD = /.sfinit sfos
sfos-image: export OPTIONS = sf.quiet=1
sfos-image: boot-disk
	@test -f "$(SFOS_DIR)/rootfs.ext4" || tools/mkrootfs.sh "$(SFOS_FS)" "$(SFOS_DIR)/rootfs.ext4"
sfos sfos-gui: IMAGE = $(SFOS_DIR)/boot.img
sfos sfos-gui: MEM = 896M
sfos sfos-gui: NIC = $(USER_NET)
sfos sfos-gui: sfos-image
	python3 tools/run.py $(QEMU) $(if $(filter sfos,$@),-display none) -drive "if=none,id=root,format=raw,file=$(SFOS_DIR)/rootfs.ext4" -device virtio-blk-pci,drive=root,disable-modern=on
endif

# A single writable medium, selected by the firmware's boot drive number.
RAW_IMAGE ?= state/raw/sfos-$(DESKTOP).img
RAW_ROOT ?= $(SFOS_FS)
RAW_DIR := build/raw/$(DESKTOP)-$(WINDOWS)
raw: $(DISK_INPUTS) $(WINLIBS) build/sfinit build/busybox
	@mkdir -p $(RAW_DIR)
	python3 tools/pack.py build/root $(RAW_DIR)/boot.cpio --external --cmd '/.sfinit sfos' --options sf.quiet=1 $(GUI_WIN_ARGS)
	python3 tools/disk.py build/boot.bin build/kernel.bin $(RAW_DIR)/boot.cpio "$(RAW_IMAGE)" --root "$(RAW_ROOT)" $(RAW_PLASMA) $(RAW_XFCE)
raw-run raw-usb: MEM = 2304M
raw-run raw-usb: NIC = $(USER_NET)
raw-run: DRIVE = -drive "format=raw,file=$(RAW_IMAGE),if=ide,index=0" -boot c
raw-usb: DRIVE = -device qemu-xhci -drive "format=raw,file=$(RAW_IMAGE),if=none,id=stick" -device usb-storage,drive=stick,bootindex=1
raw-run raw-usb:
	python3 tools/run.py $(QEMU) $(if $(filter 1,$(SF_GUI)),,-display none)
app-image: $(ROOT) $(DISK_INPUTS)
	python3 tools/pack.py build/root build/app.cpio --app "$(APP)" $(foreach dll,$(DLLS),--dll "$(dll)")
	python3 tools/disk.py build/boot.bin build/kernel.bin build/app.cpio build/app.img
app app-gui: IMAGE = build/app.img
app: app-image
	python3 tools/run.py $(QEMU) -display none
app-gui: app-image
	$(MACHINE) -serial stdio
build/root/lib/ld-musl-x86_64.so.1: $(MUSL_LOADER)
	@mkdir -p $(@D)
	cp -L $< $@
build/root/lib64/ld-linux-x86-64.so.2: $(GLIBC_LOADER)
	@mkdir -p $(@D)
	cp -L $< $@
build/root/lib/x86_64-linux-gnu/libc.so.6: $(GLIBC)
	@mkdir -p $(@D)
	cp -L $< $@
WINE_BUILD ?= build/wine
WINE_HOME ?= /opt/wine-stable
export WINE_ARCHIVE
.PHONY: wine-apps wine-runtime
wine-apps:
	python3 tools/wine_apps.py "$(WINE_BUILD)"
	$(MAKE) -C "$(WINE_BUILD)/out" -f Makefile -f ../programs.mk sf-programs
	python3 tools/wine_apps.py "$(WINE_BUILD)" --install
wine-runtime: wine-apps sfrun
	python3 tools/wine_runtime.py "$(WINE_HOME)" "$(WINE_BUILD)"

# Pack selected Wine applications for every desktop that can run the Windows runtime.
# Explicit targets exclude unrelated PEs left in the build directory.
ifneq ($(WINDOWS),off)
GUI_WIN_APPS := $(shell python3 tools/wine_apps.py "$(WINE_BUILD)" --list)
GUI_WIN_ARGS = $(foreach app,$(filter-out $(WIN_APPS),$(GUI_WIN_APPS)),--win-app "$(app)")
build/sfos/boot.img: wine-apps
raw: wine-apps
endif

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
MATH := third_party/musl-math
MATH_OBJS := $(patsubst $(MATH)/%.c,build/win/math/%.o,$(wildcard $(MATH)/*.c))
build/win/math/%.o: $(MATH)/%.c $(wildcard $(MATH)/*.h)
	@mkdir -p $(@D)
	$(WINCC) -O2 -ffreestanding -ffp-contract=off -I$(MATH) -c $< -o $@
$(SYS)/msvcrt.dll: runtime/msvcrt.c runtime/crt_io.c runtime/crt_wide.c runtime/crt_start.c runtime/jump.S runtime/crt.h third_party/nanoprintf.h third_party/wine/printf.inc third_party/wine/printf.h include/nt_files.h include/pe_start.h runtime/crt.def $(MATH_OBJS) build/libntdll.a
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x180000000 $(filter %.c %.S %.def %.o %.a,$^) -o $@ -lkernel32 -lgcc
WINE_USER := $(addprefix build/win/wine/,msgbox.o uitools.o wsprintf.o lstr.o resource.o)
build/win/wine/%.o: third_party/wine/%.c third_party/wine/port.h
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -Wno-sign-compare -Wno-unused-parameter -c $< -o $@
$(SYS)/ntdll.dll build/libntdll.a &: runtime/ntdll.S runtime/ntdll.def runtime/loader.c runtime/unwind.c runtime/wdm.c runtime/rtl.c runtime/systeminfo.c include/nt_services.h include/pe_start.h build/win/wine/rtlbitmap.o
	@mkdir -p $(SYS)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--export-all-symbols,--image-base,0x180000000,--out-implib,build/libntdll.a $(filter %.S %.def %.c %.o,$^) -lgcc -o $(SYS)/ntdll.dll
WIN_TIME := $(addprefix build/win/math/,__secs_to_tm.o __tm_to_secs.o __year_to_secs.o __month_to_secs.o)
$(SYS)/kernel32.dll: runtime/kernel32.c runtime/kernel32.def runtime/winbase.c runtime/winfile.c runtime/winsys.c runtime/winsync.c runtime/winheap.c runtime/winprocess.c runtime/winlocale.c runtime/winextra.c runtime/winresource.c runtime/win.h include/nt_files.h include/pe_start.h include/win_command.h build/libntdll.a $(WIN_TIME)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,SfKernelAttach,--image-base,0x190000000 $(filter %.c %.def %.o %.a,$^) -o $@
$(SYS)/user32.dll $(SYS)/gdi32.dll: runtime/display.h include/screen.h
$(SYS)/user32.dll: runtime/user32.c runtime/controls.c runtime/controls.h runtime/winmenu.c runtime/windialog.c runtime/winlist.c runtime/winicons.h include/nt_files.h $(WINE_USER) build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1a0000000 $(filter %.c %.o %.a,$^) -o $@ -lkernel32 -lmsvcrt -lgcc
$(SYS)/crypt32.dll: build/win/wine/base64.o
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--enable-auto-image-base $< -o $@ -lkernel32 -lmsvcrt
$(SYS)/comctl32.dll: build/win/wine/commctrl.o runtime/comctl32.c runtime/comctl32.def runtime/winicons.h include/screen.h
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--enable-auto-image-base $(filter %.o %.c %.def,$^) -o $@ -luser32 -lkernel32 -lmsvcrt
$(SYS)/comdlg32.dll: runtime/comdlg32.c runtime/comdlg32.def runtime/forward.S
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--enable-auto-image-base $^ -o $@ -luser32 -lkernel32
$(SYS)/advapi32.dll: runtime/advapi32.c runtime/services.c runtime/scm.c include/nt_scm.h include/nt_files.h build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1d0000000 $(filter %.c %.a,$^) -o $@ -lkernel32 -lgcc
build/win/wine/control.o: third_party/wine/cpanel.h third_party/wine/control.h third_party/wine/wine/list.h
build/win/wine/control.res.o: third_party/wine/control.rc third_party/wine/control.h third_party/wine/control.ico
	@mkdir -p $(@D)
	x86_64-w64-mingw32-windres -Ithird_party/wine -O coff $< $@
$(SYS)/shell32.dll: runtime/shell32.c third_party/wine/argv.c runtime/shell32.def build/win/wine/control.o build/win/wine/control.res.o
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1e1000000 $^ -o $@ -lkernel32 -luser32 -lntdll -lcomctl32 -ladvapi32 -lgdi32 -lshlwapi -lmsvcrt -lgcc
$(SYS)/bcryptprimitives.dll: runtime/bcryptprimitives.def runtime/forward.S
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1e2000000 $^ -o $@
$(SYS)/%.dll: runtime/%.c build/libntdll.a
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--enable-auto-image-base $(filter %.c,$^) $(filter %.a,$^) -o $@ -lkernel32 -lgcc $(LDLIBS)
$(SYS)/iphlpapi.dll $(SYS)/ws2_32.dll: include/nt_files.h
$(SYS)/iphlpapi.dll: LDLIBS += -lws2_32 -lmsvcrt
$(SYS)/ole32.dll: runtime/wbem.c
$(SYS)/ole32.dll: LDLIBS += -loleaut32 -liphlpapi -luser32 -ladvapi32 -lwbemuuid -luuid -lmsvcrt
$(SYS)/bcrypt.dll: third_party/wine/sha256.inc
$(SYS)/bcrypt.dll: LDLIBS += -lmsvcrt
$(SYS)/urlmon.dll: LDLIBS += -lmsvcrt
$(SYS)/cryptui.dll: LDLIBS += -ladvapi32 -luser32
$(SYS)/wininet.dll: LDLIBS += -ladvapi32 -lshell32
$(SYS)/secur32.dll: LDLIBS += -ladvapi32
$(SYS)/shcore.dll: build/win/wine/shcore.o runtime/shcore.def
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--enable-auto-image-base $^ -o $@ -ladvapi32 -lmsvcrt
$(SYS)/shlwapi.dll: runtime/shlwapi.c
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1b0000000 $< -o $@ -lkernel32 -ladvapi32 -lpathcch -luser32 -lmsvcrt
build/win/ucrtbase.def: $(SYS)/msvcrt.dll tools/winapi.py
	python3 tools/winapi.py --forward $< $@
build/win/kernelbase.def: $(SYS)/kernel32.dll tools/winapi.py
	@mkdir -p $(@D)
	python3 tools/winapi.py --forward $< $@
$(SYS)/ucrtbase.dll: build/win/ucrtbase.def
$(SYS)/kernelbase.dll: build/win/kernelbase.def build/win/wine/path.o runtime/forward.S
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--enable-auto-image-base $^ -o $@ -lkernel32 -lmsvcrt
$(SYS)/vcruntime140.dll: runtime/vcruntime140.def
$(SYS)/ntoskrnl.dll: runtime/ntoskrnl.def
$(SYS)/ucrtbase.dll $(SYS)/vcruntime140.dll $(SYS)/ntoskrnl.dll: runtime/forward.S
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -shared -Wl,-e,0,--image-base,0x1c0000000 $^ -o $@

include arch/aarch64/Makefile
include user/screen/Makefile
