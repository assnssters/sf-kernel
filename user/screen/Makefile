DESKTOP_SRC ?= user/sf-desktop/xfce

# The XFCE shell needs more space than the boot archive. Install it on an
# independent copy of the selected SFOS volume and reuse that copy on boot.
XFCE_DIR ?= state/xfce
XFCE_BUILD ?= $(abspath build/xfce)
XFCE_DIST ?= $(XFCE_BUILD)/dist
XFCE_ROOT = $(XFCE_DIR)/rootfs.ext4
XFCE_DRIVE = -drive "if=none,id=root,format=raw,file=$(XFCE_ROOT)" -device virtio-blk-pci,drive=root,disable-modern=on
.PHONY: xfce xfce-image xfce-gui xfce-console
ifeq ($(DESKTOP),xfce)
raw: xfce
RAW_XFCE = --xfce "$(XFCE_DIST)" user/sf-desktop/xfce/stage.py
endif
xfce:
	@test -f $(DESKTOP_SRC)/stage.py || { echo 'Missing $(DESKTOP_SRC)/stage.py; run git submodule update --init -- user/sf-desktop' >&2; exit 1; }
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
