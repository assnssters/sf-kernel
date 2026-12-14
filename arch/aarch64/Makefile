ARM_PREFIX ?= aarch64-linux-gnu-
ARMCC = $(ARM_PREFIX)gcc
ARMDIR := build/aarch64
ARMFLAGS = $(filter-out -m64 -mno-red-zone -Iarch/x86_64,$(KFLAGS)) -Iarch/aarch64 -mno-outline-atomics
ARMSRC := $(filter-out kernel/nt.c kernel/pe.c kernel/scm.c kernel/ext2.c kernel/fat32.c,$(wildcard kernel/*.c))
ARMSRC += $(wildcard arch/aarch64/*.c $(EXT)/src/*.c $(IP)/core/*.c $(IP)/core/ipv4/*.c $(IP)/netif/*.c)
ARMOBJ := $(patsubst %.c,$(ARMDIR)/%.o,$(ARMSRC)) $(ARMDIR)/entry.o
ARMQEMU = qemu-system-aarch64 -accel tcg -machine virt,gic-version=2 -cpu max -smp 1 -m 256M \
          -global virtio-mmio.force-legacy=true -display none -monitor none -serial stdio -no-reboot \
          -netdev user,id=n0 -device virtio-net-device,netdev=n0 -kernel
ARM_APP ?= $(ARMDIR)/hello
ARM_LIB ?= /usr/aarch64-linux-gnu/lib
.PHONY: arm64 arm64-image test-arm64 arm64-boot
$(ARMDIR)/kernel/volume.o: ARMFLAGS += $(EXTFLAGS)
$(ARMDIR)/$(EXT)/src/%.o: ARMFLAGS += $(EXTFLAGS)
$(ARMDIR)/kernel/net.o: ARMFLAGS += $(IPFLAGS)
$(ARMDIR)/kernel/net.o $(ARMDIR)/kernel/ifconfig.o $(ARMDIR)/kernel/virtio_net.o $(ARMDIR)/kernel/rtnetlink.o $(ARMDIR)/kernel/sysfs.o: include/ethernet.h include/nt_files.h
$(ARMDIR)/$(IP)/%.o: ARMFLAGS += $(IPFLAGS)
$(ARMDIR)/third_party/%.o: ARMFLAGS += -w -Os
$(ARMDIR)/%.o: %.c include/kernel.h include/screen.h $(wildcard arch/aarch64/*.h) include/lwipopts.h include/nt_files.h arch/aarch64/Makefile
	@mkdir -p $(@D)
	$(ARMCC) $(ARMFLAGS) -c $< -o $@
$(ARMDIR)/entry.o: arch/aarch64/entry.S
	@mkdir -p $(@D)
	$(ARMCC) -c $< -o $@
$(ARMDIR)/hello: examples/hello.c
	@mkdir -p $(@D)
	$(ARMCC) $(ELFFLAGS) $< -o $@
$(ARMDIR)/check: tests/arm64.c tests/pty.h tests/child_signal.h
	@mkdir -p $(@D)
	$(ARMCC) $(filter-out -static,$(ELFFLAGS)) -pthread $< -o $@
$(ARMDIR)/%.elf: $(ARMDIR)/%.cpio $(ARMOBJ) arch/aarch64/link.ld
	$(ARM_PREFIX)objcopy -I binary -O elf64-littleaarch64 -B aarch64 --rename-section .data=.archive,alloc,load,readonly,data,contents $< $@.o
	$(ARM_PREFIX)ld --gc-sections -nostdlib -z noexecstack -T arch/aarch64/link.ld -o $@ $(ARMOBJ) $@.o
$(ARMDIR)/hello.cpio: $(ARMDIR)/hello tools/pack.py
	python3 tools/pack.py $(ARMDIR) $@ --arm64 $< $(ARM_LIB)
$(ARMDIR)/check.cpio: $(ARMDIR)/check tools/pack.py
	python3 tools/pack.py $(ARMDIR) $@ --arm64 $< $(ARM_LIB) --cmd probe
test-arm64: $(ARMDIR)/hello.elf $(ARMDIR)/check.elf
	python3 tools/arm64_test.py $(ARMQEMU)
arm64-image: $(ARMOBJ) $(ARMDIR)/hello
	python3 tools/pack.py $(ARMDIR) $(ARMDIR)/app.cpio --arm64 "$(ARM_APP)" $(ARM_LIB) --cmd "$$CMD"
	$(MAKE) --no-print-directory $(ARMDIR)/app.elf
arm64: arm64-image
	python3 tools/run.py --psci $(ARMQEMU) $(ARMDIR)/app.elf
arm64-boot: $(ARMOBJ)
	@test -n "$$ROOTFS" || { echo 'ROOTFS required'; exit 1; }
	python3 tools/pack.py $(ARMDIR) $(ARMDIR)/boot.cpio --external --arm-root --cmd "$$CMD" --options "$$OPTIONS"
	$(MAKE) --no-print-directory $(ARMDIR)/boot.elf
	tools/mkrootfs.sh "$$ROOTFS" "$(ARMDIR)/rootfs.ext4"
	python3 tools/run.py --psci $(ARMQEMU) $(ARMDIR)/boot.elf -drive if=none,id=root,format=raw,file=$(ARMDIR)/rootfs.ext4 -device virtio-blk-device,drive=root
