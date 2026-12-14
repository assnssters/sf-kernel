DESKTOP_SRC ?= user/sf-desktop/native
ifneq ($(wildcard $(DESKTOP_SRC)/desktop.mk),)
include $(DESKTOP_SRC)/desktop.mk
else
# Only fetch SF Desktop when a graphical image is requested. The upstream
# reference trees inside sf-desktop are optional and can stay uninitialized.
SCREEN := desktop-bootstrap
.PHONY: desktop-bootstrap
desktop-bootstrap:
	git submodule update --init --depth 1 -- user/sf-desktop
	@test -f $(DESKTOP_SRC)/desktop.mk || { echo 'Missing $(DESKTOP_SRC)/desktop.mk' >&2; exit 1; }
	$(MAKE) desktop
endif
.PHONY: desktop
desktop: $(SCREEN)
build/shell.img build/sfos/boot.img: $(SCREEN)
ifneq ($(filter sfos sfos-image sfos-gui,$(MAKECMDGOALS)),)
boot-disk: $(SCREEN)
endif
sfos-image build/sfos/boot.img: export SF_DESKTOP = 1
.PHONY: test-screen test-screen-sfos sfos-gui
test-screen: IMAGE = build/shell.img
test-screen: build/shell.img
	python3 tools/screen_test.py $(MACHINE)
test-screen-sfos sfos-gui: MEM = 896M
test-screen-sfos sfos-gui: NIC = $(USER_NET)
test-screen-sfos: IMAGE = build/sfos/boot.img
test-screen-sfos: build/sfos/boot.img
	@set -eu; work=$$(mktemp -d build/screen-XXXXXXXX); trap 'rm -rf -- "$$work"' EXIT; \
	tools/mkrootfs.sh "$(SFOS_FS)" "$$work/rootfs.ext4"; \
	python3 tools/screen_test.py $(MACHINE) -drive "if=none,id=root,format=raw,file=$$work/rootfs.ext4" -device virtio-blk-pci,drive=root,disable-modern=on; \
	debugfs -R "dump /root/Documents/Notes.txt $$work/note" "$$work/rootfs.ext4"; \
	printf '%s' 'hello from sf' | cmp - "$$work/note"; \
	debugfs -R "dump /root/Documents/scaled.txt $$work/scaled" "$$work/rootfs.ext4"; \
	printf '%s' 'scale' | cmp - "$$work/scaled"; \
	debugfs -R "dump /root/.sf-display $$work/display" "$$work/rootfs.ext4"; \
	printf '%s\n' '1280x800 125 0 0' | cmp - "$$work/display"; \
	e2fsck -fn "$$work/rootfs.ext4"
sfos-gui: IMAGE = $(SFOS_DIR)/boot.img
sfos-gui: sfos-image
	python3 tools/run.py $(QEMU) -drive "if=none,id=root,format=raw,file=$(SFOS_DIR)/rootfs.ext4" -device virtio-blk-pci,drive=root,disable-modern=on

# Plasma needs more space than the boot archive. Install it on an independent
# copy of the selected SFOS volume and reuse that copy on subsequent boots.
PLASMA_DIR ?= state/plasma
PLASMA_BUILD ?= $(abspath build/plasma)
PLASMA_DIST ?= $(PLASMA_BUILD)/dist
PLASMA_ROOT = $(PLASMA_DIR)/rootfs.ext4
PLASMA_DRIVE = -drive "if=none,id=root,format=raw,file=$(PLASMA_ROOT)" -device virtio-blk-pci,drive=root,disable-modern=on
.PHONY: plasma plasma-image plasma-gui test-plasma
plasma: desktop
	cmp include/screen.h user/sf-desktop/screen.h
	$(MAKE) -C user/sf-desktop plasma PLASMA_BUILD="$(abspath $(PLASMA_BUILD))" PLASMA_DIST="$(abspath $(PLASMA_DIST))"
$(PLASMA_ROOT): | plasma
	python3 tools/plasma_image.py "$(SFOS_FS)" "$@" "$(PLASMA_DIST)" user/sf-desktop/plasma/stage.py
plasma-image: build/sfos/boot.img $(PLASMA_ROOT)
plasma-gui test-plasma: IMAGE = build/sfos/boot.img
plasma-gui test-plasma: MEM = 2304M
plasma-gui test-plasma: NIC = $(USER_NET)
plasma-gui: plasma-image
	python3 tools/run.py $(QEMU) $(PLASMA_DRIVE)
test-plasma: plasma-image
	python3 tools/plasma_test.py $(MACHINE) $(PLASMA_DRIVE)
