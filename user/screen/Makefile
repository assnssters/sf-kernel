GUI := build/screen
SCREEN := $(addprefix $(GUI)/,sfscreen clock memory notes.exe sky.rgb keymap)
GUI_CFLAGS := -std=gnu11 -O2 -Wall -Wextra -Werror -Wno-unused-parameter -Iinclude -I$(GUI) -s \
              -Wl,--dynamic-linker=/.sfgui/ld-linux-x86-64.so.2,--disable-new-dtags,-rpath,/.sfgui
XDG_XML ?= /usr/share/wayland-protocols/stable/xdg-shell/xdg-shell.xml
$(GUI)/xdg-%.h: $(XDG_XML)
	@mkdir -p $(@D)
	wayland-scanner $*-header $< $@
$(GUI)/xdg.c: $(XDG_XML)
	@mkdir -p $(@D)
	wayland-scanner private-code $< $@
$(GUI)/glyphs.h $(GUI)/keymap $(GUI)/sky.rgb &: tools/desktop_art.py
	@mkdir -p $(GUI)
	python3 $< $(GUI)
$(GUI)/sfscreen: user/screen/desktop.c user/screen/x11.c user/screen/wayland.c $(GUI)/xdg.c $(GUI)/xdg-server.h user/screen/desktop.h include/screen.h
	$(KCC) $(GUI_CFLAGS) $(filter %.c,$^) -lwayland-server -o $@
$(GUI)/clock: user/screen/clock.c
	$(KCC) $(GUI_CFLAGS) $< -lxcb -lm -o $@
$(GUI)/memory: user/screen/memory.c $(GUI)/xdg.c $(GUI)/xdg-client.h
	$(KCC) $(GUI_CFLAGS) $(filter %.c,$^) -lwayland-client -o $@
$(GUI)/notes.exe: user/screen/notes.c
	@mkdir -p $(@D)
	$(WINCC) $(WINFLAGS) -Wl,-e,start,--subsystem,windows $< -o $@ -lkernel32 -luser32
$(GUI)/sfscreen $(GUI)/clock $(GUI)/memory: user/screen/draw.h $(GUI)/glyphs.h
build/shell.img build/sfos/boot.img: $(SCREEN) third_party/winui/LICENSE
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
	e2fsck -fn "$$work/rootfs.ext4"
sfos-gui: IMAGE = $(SFOS_DIR)/boot.img
sfos-gui: sfos-image
	python3 tools/run.py $(QEMU) -drive "if=none,id=root,format=raw,file=$(SFOS_DIR)/rootfs.ext4" -device virtio-blk-pci,drive=root,disable-modern=on
