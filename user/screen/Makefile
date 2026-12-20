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
.PHONY: sfos-gui
ifneq ($(DESKTOP),none)
build/shell.img build/sfos/boot.img sfos-image raw: $(SCREEN)
build/shell.img build/sfos/boot.img sfos-image raw: export SF_DESKTOP = 1
endif

# Desktop shells need more space than the boot archive. Install them on an
# independent copy of the selected SFOS volume and reuse that copy on boot.
PLASMA_DIR ?= state/plasma
PLASMA_BUILD ?= $(abspath build/plasma)
PLASMA_DIST ?= $(PLASMA_BUILD)/dist
PLASMA_ROOT = $(PLASMA_DIR)/rootfs.ext4
XFCE_DIR ?= state/xfce
XFCE_BUILD ?= $(abspath build/xfce)
XFCE_DIST ?= $(XFCE_BUILD)/dist
XFCE_ROOT = $(XFCE_DIR)/rootfs.ext4
XFCE_DRIVE = -drive "if=none,id=root,format=raw,file=$(XFCE_ROOT)" -device virtio-blk-pci,drive=root,disable-modern=on
PLASMA_DRIVE = -drive "if=none,id=root,format=raw,file=$(PLASMA_ROOT)" -device virtio-blk-pci,drive=root,disable-modern=on
.PHONY: plasma plasma-image plasma-gui plasma-console xfce xfce-image xfce-gui xfce-console
ifeq ($(DESKTOP),plasma)
# Always stage a fresh copy for distribution. A running machine may own PLASMA_ROOT.
raw: plasma
RAW_PLASMA = --plasma "$(PLASMA_DIST)" user/sf-desktop/plasma/stage.py
endif
ifeq ($(DESKTOP),xfce)
raw: xfce
RAW_XFCE = --xfce "$(XFCE_DIST)" user/sf-desktop/xfce/stage.py
endif
plasma: desktop
	cmp include/screen.h user/sf-desktop/screen.h
	$(MAKE) -C user/sf-desktop plasma PLASMA_BUILD="$(abspath $(PLASMA_BUILD))" PLASMA_DIST="$(abspath $(PLASMA_DIST))"
$(PLASMA_ROOT): | plasma
	python3 tools/plasma_image.py "$(SFOS_FS)" "$@" "$(PLASMA_DIST)" user/sf-desktop/plasma/stage.py
plasma-image: build/sfos/boot.img $(PLASMA_ROOT)
plasma-gui plasma-console: IMAGE = build/sfos/boot.img
plasma-gui plasma-console: MEM = 2304M
plasma-gui plasma-console: NIC = $(USER_NET)
plasma-gui plasma-console: plasma-image
	python3 tools/run.py $(QEMU) $(PLASMA_DRIVE) $(if $(filter plasma-console,$@),-display none)

xfce: desktop
	cmp include/screen.h user/sf-desktop/screen.h
	$(MAKE) -C user/sf-desktop xfce XFCE_BUILD="$(abspath $(XFCE_BUILD))" XFCE_DIST="$(abspath $(XFCE_DIST))"
$(XFCE_ROOT): | xfce
	python3 tools/xfce_image.py "$(SFOS_FS)" "$@" "$(XFCE_DIST)" user/sf-desktop/xfce/stage.py
xfce-image: build/sfos/boot.img $(XFCE_ROOT)
xfce-gui xfce-console: IMAGE = build/sfos/boot.img
xfce-gui xfce-console: MEM = 2304M
xfce-gui xfce-console: NIC = $(USER_NET)
xfce-gui xfce-console: xfce-image
	python3 tools/run.py $(QEMU) $(XFCE_DRIVE) $(if $(filter xfce-console,$@),-display none)
