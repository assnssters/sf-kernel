# SF trên máy điện thoại

[English](phone.md) · **Tiếng Việt**

Hiện chưa có kho mã nào nhắm tới điện thoại. SF Kernel là kernel PC tự chạy
(freestanding) cho x86-64, kèm bản port AArch64 chạy trên QEMU `virt`, còn
SFOS là root filesystem Ubuntu Base dành cho amd64. Trang này đối chiếu năm
thành phần mà một hệ điều hành điện thoại cần với những gì cây mã thực sự
có. Mọi nhận định dưới đây đều dựa vào mã nguồn hoặc tài liệu sẵn có; không
có phần cứng điện thoại nào được hỗ trợ.

## Tóm tắt

| Thành phần | Hiện nay | Trạng thái |
| --- | --- | --- |
| Kernel | `sf-kernel`, tự có ELF loader và syscall, AArch64 ở EL1 | Đã có, thiếu driver điện thoại |
| Userland | `sfos`, rootfs Ubuntu Base 24.04 amd64 | Có trên amd64, chưa có rootfs arm64 |
| Desktop / giao diện điện thoại | XFCE, KDE Plasma 6.6.7, tập con X11/Wayland tự viết | Chỉ cho desktop, chưa có UI cảm ứng |
| Runtime ứng dụng | Linux ELF, một phần Win32/PE, Bash/BusyBox | Một phần, không có Android/APK |
| Hiển thị / cảm ứng | Framebuffer VBE, bàn phím và chuột PS/2 | Chỉ chuột, chưa có cảm ứng |

## Luồng khởi động

Những gì chạy thật trên QEMU hiện nay (không có tầng bootloader, không có
device tree):

```
QEMU -kernel / -drive
        |
        v
+-----------------------------+
| arch/aarch64/entry.S        |  EL1, stack, vectors, VBAR_EL1
|   bl kernel_main            |
+--------------+--------------+
               v
+-----------------------------+
| kernel/main.c kernel_main   |
|  serial_init, arch_init,    |
|  memory_init, vfs_init,     |
|  policy_init, net_init,     |
|  sysfs_init, run_init       |
+--------------+--------------+
               v
+-----------------------------+
| kernel/task.c run_init      |
|  mở /dev/console            |
|  exec /init                 |
+--------------+--------------+
               v
+-----------------------------+      +--------------------------+
| /init                       |      | Ứng dụng mặc định ARM64: |
| x86-64: user/init.c sfinit  |      | user/sfsh.c shell tĩnh   |
| fork 4 phiên tty            |      | (make arm64 ARM_APP=...) |
+--------------+--------------+      +--------------------------+
               v
+-----------------------------+
| bash trên /dev/tty1..4      |
| `xstart` mở desktop         |
+-----------------------------+
```

Trên điện thoại thật, chuỗi này sẽ như sau. Các bước ghi **chưa có** không
có mã trong cả hai kho:

```
U-Boot / ABL          <- chưa có (QEMU nạp trực tiếp ELF)
   |  nạp kernel + DTB
   v
Kernel họ Linux       <- SF Kernel mới có cho QEMU virt
   |  ARM64, EL1        chưa đọc DTB, chưa có driver SoC
   v
init                  <- có trên ảnh amd64 (/.sfinit)
   |                     ARM64 chỉ khởi động shell
   v
services              <- chưa có (không telephony, ARM không có service manager)
   |  modem, âm thanh, nguồn
   v
UI                    <- chỉ có phiên desktop, chưa có UI cảm ứng
```

## 1. Kernel

**Chức năng.** SF Kernel là lõi của toàn hệ thống: ELF loader, bộ điều phối
syscall Linux, tiến trình và luồng, bộ nhớ ảo, VFS, mạng và tầng terminal.

**File chính.**

- Lõi: `kernel/main.c`, `kernel/task.c`, `kernel/memory.c`, `kernel/vfs.c`,
  `kernel/exec.c`, `kernel/linux.c`, `kernel/net.c`, `kernel/tty.c`,
  `kernel/proc.c`, `kernel/poll.c`, `kernel/sysfs.c`, `kernel/volume.c`.
- Bo mạch x86-64: `arch/x86_64/boot.S`, `entry.S`, `cpu.c`, `video.c`,
  `media.c`, `ide.c`, `virtio.c`, `e1000.c`, `rtl8139.c`.
- Bo mạch AArch64: `arch/aarch64/entry.S`, `cpu.c`, `linux.c`, `virtio.c`,
  `io.h`, `mmu.h`, `link.ld`, `Makefile`.
- Header: `include/kernel.h`, `include/screen.h`, `include/arch/cc.h`.

**Hỗ trợ ARM64.** Có, trong `arch/aarch64/` (tài liệu ở
[arm64.md](arm64.md)). Bản port khởi động ở EL1, chạy chương trình ELF
AArch64 ở EL0, nhắm bố cục QEMU `virt` cố định: một CPU, 256 MiB RAM, GICv2,
timer kiến trúc, serial PL011, RTC PL031, block và network VirtIO MMIO
truyền thống. `include/kernel.h` đặt `ARCH_NAME` là `aarch64`,
`ELF_MACHINE` 183, `SYSCALL_SIZE` 4; `arch/aarch64/linux.c` dịch số
syscall asm-generic của Linux sang bộ điều phối chung của SF.
`arch/aarch64/Makefile` bỏ `kernel/nt.c`, `kernel/pe.c`, `kernel/scm.c`,
`kernel/ext2.c`, `kernel/fat32.c`, nên bản ARM không có hỗ trợ PE của
Windows, không có service manager Windows, không có driver FAT/ext2. Nhiều
file chặn mã chỉ dành cho PC bằng `#ifdef __aarch64__` /
`#ifndef __aarch64__` (`kernel/memory.c`, `kernel/vfs.c`, `kernel/tty.c`,
`kernel/sysfs.c`, `kernel/exec.c`, `kernel/task.c`, `kernel/net.c`,
`kernel/poll.c`, `kernel/lib.c`). `kernel/main.c` bỏ `video_init()` trên
ARM64.

**Khoảng trống so với điện thoại.**

- Không đọc device tree, không nhận kernel từ U-Boot/ABL: bo mạch bị gắn
  cứng vào QEMU `virt` trong `arch/aarch64/cpu.c` và `mmu.h`.
- Không có driver cho SoC điện thoại (Qualcomm, MediaTek, Samsung…): không
  có display controller, touch controller, modem, camera, âm thanh,
  Wi-Fi/Bluetooth, SDIO, bộ sạc hay đo pin, điều khiển nhiệt độ hay xung
  nhịp CPU. Grep `wifi`, `bluetooth`, `modem`, `battery`, `touch` trong
  `arch/` và `kernel/` không ra kết quả.
- Không có suspend/resume. `arch_pause()` là `yield` trên ARM và vòng rảnh
  chỉ chờ ngắt; không có quản lý nguồn.
- Mỗi mục tiêu QEMU một CPU, 64 slot tác vụ, stack người dùng 512 KiB,
  đường dẫn tối đa 191 byte (`include/kernel.h`). Bo mạch ARM thật được ghi
  rõ là chưa hỗ trợ trong [arm64.md](arm64.md).
- Bản ARM không có console đồ họa (chỉ serial), không có PE loader,
  không có service manager.

## 2. Userland / Hệ điều hành

**Chức năng.** `sfos` tạo root filesystem để kernel khởi động vào.

**File chính.** `sfos/filesystem.sh`, `sfos/Makefile`, và overlay:
`overlay/etc/apt/sources.list.d/ubuntu.sources`,
`overlay/etc/apt/apt.conf.d/99sfos`, `overlay/etc/hosts`,
`overlay/usr/lib/os-release`, `overlay/usr/sbin/sfos-init`.

**Hiện có.** Bản gốc là Ubuntu Base 24.04.4 LTS cho amd64, kiểm tra
SHA-256, giải nén giữ nguyên chủ sở hữu, phủ overlay, ghi vào ảnh ext4 1 GiB
(nhãn `sfos-root`, block 4 KiB) bằng `mke2fs -d` và kiểm tra bằng
`e2fsck -fn`. Init trong ảnh đầy đủ là `/.sfinit`, biên dịch từ
`user/init.c`: mở `/dev/console`, fork bốn phiên tty, tùy chọn chạy
`sf-login` trên tty1. Script `sfos-init` trong overlay rất tối giản: in
dòng chào rồi `exec /bin/sh -i`.

**Khoảng trống so với điện thoại.**

- Chưa có rootfs arm64 trong kho này. Mục tiêu ARM64 dùng `app.cpio` đóng
  gói kèm thư viện glibc, hoặc rootfs Alpine truyền qua `ROOTFS`
  ([arm64.md](arm64.md)).
- Không có ngăn xếp telephony (oFono, ModemManager), không NetworkManager,
  không Bluetooth hay âm thanh, không daemon quản lý nguồn.
- Không có phiên systemd: README ghi rõ các gói cần phiên systemd đầy đủ
  nằm ngoài cấu hình đã kiểm chứng.
- Một người dùng (`root`), không có hệ thống tài khoản ngoài `sf-login` tùy
  chọn, không OTA/cập nhật, không layout phân vùng recovery hay fastboot.
- Không có Android container (Waydroid), không hỗ trợ APK.

## 3. Desktop / Giao diện điện thoại

**Chức năng.** Shell đồ họa và phiên chạy trên terminal.

**File chính.** `user/sf-desktop/` (submodule): `native/` (`desktop.c`,
`display.c`, `panel.c`, `frame.c`, `terminal.c`, `x11.c`, `wayland.c`,
`files.c`, `clock.c`, `memory.c`), `plasma/` (`xstart`, `display.c`,
`windows.cpp`, `stage.py`), `xfce/` (`xstart`, `display.c`, `session`,
`stage.py`). Tài liệu người dùng ở [desktop.md](desktop.md).

**Hiện có.** Ba lựa chọn desktop theo lúc biên dịch: `DESKTOP=xfce` (mặc
định), `DESKTOP=native`, `DESKTOP=plasma` (KDE Plasma 6.6.7 trên Xvfb,
D-Bus và KWin X11). Phiên native cài một phần X11 và Wayland. Cả ba đều là
bố cục desktop cho 800×600 đến 1920×1080, dùng bàn phím và chuột.

**Khoảng trống so với điện thoại.**

- Không có UI điện thoại: không thanh trạng thái hiển thị sóng, pin hay
  đồng hồ, không trình quay số, SMS, danh bạ, camera hay ứng dụng cài đặt
  cho vô tuyến, không khay thông báo.
- Không có cảm ứng, không điều hướng bằng cử chỉ. `native/wayland.c` đăng
  ký `get_touch` là `unsupported`, seat chỉ có pointer và keyboard.
- Không có bàn phím ảo, không bố cục dọc, không xoay màn hình, không xử lý
  DPI hay vùng an toàn cho màn hình nhỏ.

## 4. Runtime ứng dụng

**Chức năng.** Hệ thống chạy được những chương trình nào.

**File chính.** `kernel/exec.c`, `kernel/pe.c`, `kernel/nt.c`, `runtime/`
(`modules.txt`, `user32.c`, `kernel32.c`, `ntdll.S`, `controls.c`, `i386/`),
`third_party/wine/`.

**Hiện có.**

- Chương trình Linux ELF trên cả hai kiến trúc: binary tĩnh, PIE và
  `PT_INTERP` (`kernel/exec.c`).
- Một phần chương trình Windows PE32/PE32+ chỉ trên x86-64, kèm DLL Win32/NT
  được cài từ mã nguồn Wine 11.0 chọn lọc (`kernel/pe.c`, `kernel/nt.c`,
  `runtime/modules.txt`). WOW64 thêm `ntdll`, `kernel32`, `msvcrt` i386 cho
  chương trình dòng lệnh.
- Bash và BusyBox làm môi trường shell cơ bản.

**Khoảng trống so với điện thoại.**

- Không có runtime Android: không dalvik/ART, không trình cài APK, không
  Bionic, không Java framework. Cây mã không có gì cung cấp phần này.
- Không có runtime Windows trên ARM64 (PE và NT bị loại khỏi bản ARM), không
  có Wine arm64.
- Tương thích mới một phần: README liệt kê giới hạn độ phủ API Linux và
  Windows.

## 5. Hiển thị và cảm ứng

**Chức năng.** Đưa điểm ảnh ra màn hình và nhận thao tác vào.

**File chính.** `include/screen.h`, `arch/x86_64/video.c`, `kernel/tty.c`,
`user/sf-desktop/native/display.c`, `user/sf-desktop/plasma/display.c`.

**Hiện có.**

- Hiển thị: framebuffer Bochs/QEMU VBE, 32-bit XRGB. Chế độ mặc định
  1024×768 (`SF_WIDTH`, `SF_HEIGHT`); phiên đồ họa có thể xin từ 800×600 đến
  1920×1080 với chiều rộng chia hết cho tám (`SF_MAX_WIDTH`,
  `SF_MAX_HEIGHT`). Console văn bản 80×30 (`COLS`×`ROWS`). Không gian người
  dùng giao tiếp với kernel qua các ioctl hiển thị trong `screen.h`
  (`SF_DISPLAY_OPEN`, `_FLIP`, `_INPUT`, `_LIST`, `_SEND`, `_CLOSE`, `_INFO`,
  `_CAPTURE`, `_SURFACE`, `_MODE`, `_WIDGETS`, `_CHILDREN`, `_NOTIFY`,
  `_ITEMS`), kèm `SF_WM_LIST`.
- Nhập: sự kiện `SfInput` loại `SF_KEY`, `SF_MOUSE`, `SF_REPAINT`,
  `SF_WINDOWS`, hàng đợi 128 cho mỗi màn hình. Trên x86-64, `kernel/tty.c`
  đọc bộ điều khiển i8042: scancode chuyển thành ASCII, cổng phụ gửi gói chuột
  PS/2 ba byte **tương đối** chuẩn (`SF_MOUSE` với dx/dy). Trên ARM64,
  `tty_poll()` chỉ đọc cổng serial PL011.

**Khoảng trống so với điện thoại.**

- Không có màn hình cảm ứng. Không có tầng evdev hay `/dev/input`, không
  `input_event`, không giao thức đa cảm ứng (`ABS_MT_*`), không `BTN_TOUCH`,
  không con trỏ tuyệt đối. `get_touch` của seat Wayland là `unsupported`.
- Không có bàn phím ảo, không xoay hướng, không điều khiển đèn nền hay độ
  sáng, không tăng tốc GPU (chỉ vẽ bằng phần mềm, theo
  [desktop.md](desktop.md)).
- Không có framebuffer hay console đồ họa trên ARM64 (chỉ serial), không có
  driver màn hình ARM.
- Không có thiết bị xuất âm thanh, không có phản hồi rung.

## Thực tế còn thiếu gì cho điện thoại

Tóm lại: kernel ARM64 và userland amd64 đã có, nhưng gần như mọi phần riêng
của điện thoại đều chưa có. Còn thiếu bootloader và bước trao device tree,
driver SoC (hiển thị, cảm ứng, modem, âm thanh, Wi-Fi, camera, nguồn), dịch
vụ telephony, rootfs điện thoại arm64, UI ưu tiên cảm ứng và runtime ứng
dụng Android. Đây sẽ là công việc mới; không có "chế độ điện thoại" ẩn nào
trong mã.
