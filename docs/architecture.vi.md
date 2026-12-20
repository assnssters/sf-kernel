# Kiến trúc SF

[English](architecture.md) · **Tiếng Việt**

SF là nhân hệ điều hành x86-64 độc lập (có thêm nhánh AArch64), chạy được các
chương trình Linux ELF và một phần chương trình Windows PE. Xung quanh nhân là
bốn lớp đồng hành: hệ thống tệp gốc SFOS, phiên SF Desktop, runtime Windows ở
chế độ người dùng và cầu nối sf-display. Tài liệu này tóm tắt từng lớp và cách
chúng gặp nhau.

## Luồng khởi động

```
 firmware BIOS (legacy, EDD)
        │  nạp sector khởi động (MBR) vào 0000:7c00
        ▼
 boot sector  ── arch/x86_64/boot.S ── chế độ thực 16-bit
        │  INT 13h (EDD) đọc nhân nằm sau MBR vào 0x10000
        │  bảng E820, chế độ VBE 0x142 (1024x768x32), chép font vào 0x6100
        ▼
 entry.S  ── thiết lập 32-bit, rồi long mode, ánh xạ đồng nhất 4 GiB thấp
        │  xóa BSS, dựng bảng trang, gọi kernel_main
        ▼
 kernel_main (kernel/main.c)
        │  serial, arch, memory, video, policy, net, sysfs
        ▼
 vfs_init (kernel/vfs.c)  +  volume_init (kernel/volume.c)
        │  gắn ổ gốc (ext4) đọc-ghi tại /
        │  đọc /boot/initramfs.cpio trên phân vùng ext2; nếu bắt đầu
        │  bằng /.sfroot → external_root, archive chồng lên ổ
        ▼
 sfos root volume (ext4 tại /)
        │  run_init (kernel/task.c) exec dòng lệnh trong /.sfroot
        │  (mặc định: /.sfinit sfos), hoặc /init với archive nhúng
        ▼
 /.sfinit sfos  (user/init.c)
        │  mở tty1..tty4, mỗi tty một phiên
        ▼
 tty1:  /usr/local/bin/sf-login  (ảnh XFCE)
        │  script: exec /usr/local/bin/xstart --login
        ▼
 xstart  (user/sf-desktop/xfce/xstart hoặc plasma/xstart)
        │  mở D-Bus và Xvfb, rồi đăng nhập GTK (sf-login) hoặc phiên
        │  (/opt/xfce/bin/sf-xfce-session), window manager / KWin
        ▼
 Xvfb  ── tệp XWD dùng chung  ($XDG_RUNTIME_DIR/Xvfb_screen0)
        │  sf-display mmap tệp này
        ▼
 sf-display (xfce/display.c, plasma/display.c)
        │  SF_DISPLAY_MODE / SF_DISPLAY_FLIP / SF_DISPLAY_INPUT trên /dev/tty
        ▼
 framebuffer (arch/x86_64/video.c) ── Bochs VBE ── cửa sổ QEMU
```

Trên desktop native, các bước cuối khác đi: `/.sfgui/xstart` là symlink tới
`/.sfgui/sfscreen`, một compositor chạy ở chế độ người dùng, bản thân nó là
máy chủ X11 và Wayland và nói chuyện với framebuffer qua cùng các ioctl.
Plasma và XFCE thì dùng Xvfb và `sf-display`.

Ảnh raw một ổ dùng cùng sector khởi động. `tools/disk.py` ghi MBR với archive
khởi động ở phân vùng 1 (ext2), phân vùng 2 FAT32 và ổ gốc SFOS ghi được ở phân
vùng 3, kèm chữ ký `SFR1` ở offset 440. Trên QEMU, ổ gốc cũng có thể là một đĩa
`virtio-blk` riêng; `block_init` (trong `arch/x86_64/virtio.c`, dùng `media_root`
của `media.c`) ưu tiên ổ BIOS khi MBR có `SFR1`, rồi tới virtio-blk, rồi ATA PIO.

## 1. sf-kernel

Phần nhân: `arch/x86_64` (khởi động, entry, CPU, video, đĩa, mạng),
`arch/aarch64`, `include/kernel.h` và `kernel/*.c`.

- **Dịch vụ lõi**: `memory.c` (phân trang và cấp phát vật lý), `task.c` (task,
  thread, lập lịch, `run_init`), `proc.c` (`/proc`), `vfs.c` (node, mount, giải
  nén cpio, cầu nối ext4/fat/ext2), `volume.c` (lwext4 trên ổ gốc),
  `section.c` (section chia sẻ theo tệp), `policy.c` (quy tắc quyền),
  `net.c` cùng lwIP, `tty.c` (console, PTY, bàn phím, chuột) và `video.c`
  (VBE, console văn bản, các ioctl hiển thị).
- **ABI Linux**: `kernel/linux.c` cài bảng syscall x86-64 (lệnh `syscall`,
  thứ tự thanh ghi rdi, rsi, rdx, r10, r8, r9) trên cùng các đối tượng VFS,
  bộ nhớ và task.
- **ABI Windows**: `kernel/nt.c` điều phối các dịch vụ NT
  (`include/nt_services.h`), `kernel/pe.c` là loader PE32/PE32+,
  `kernel/winpath.c` ánh xạ đường dẫn DOS vào VFS, `kernel/scm.c` là trình
  quản lý dịch vụ.
- **Điểm vào**: `arch/x86_64/cpu.c:trap` chuyển vector 256 (`syscall`) tới
  `linux_call` hoặc `nt_call` tùy ABI của task, `int 0x80` từ PE 32-bit tới
  `nt_call32`, còn các trap khác tới bộ lập lịch hoặc đường xử lý lỗi.
- **Biên dịch**: `Makefile` chọn `DESKTOP=none|native|plasma|xfce` và
  `WINDOWS=off|win64|wow64`; `tools/pack.py` và `tools/disk.py` dựng archive
  khởi động và ảnh đĩa.

Bên trong nhân, các thành phần nói chuyện bằng lời gọi hàm C và các đối tượng
dùng chung (`Object`, `Node`, `Vm`, `Task`, `SharedSection`). Chương trình
người dùng thấy nhân qua hai ABI syscall và qua các tệp thiết bị (`/dev/ttyN`,
`/dev/fb0`, `/proc`, `/sys`).

## 2. sfos (userland / hệ điều hành)

Hệ thống tệp gốc SFOS nằm trong repo `sfos` riêng: `filesystem.sh` giải nén
archive Ubuntu Base 24.04.4, chép `overlay/` rồi tạo ổ ext4 1 GiB nhãn
`sfos-root` (`make` → `build/sfos.ext4`).

- **Overlay**: `/usr/lib/os-release` (`PRETTY_NAME="SFOS 1.1 (Ubuntu 24.04 LTS)"`),
  `/usr/sbin/sfos-init`, nguồn APT cho `noble` và cấu hình APT một người dùng.
- **Vai trò**: cung cấp userland (`/bin`, `/usr`, `/etc`, trình quản lý gói)
  mà nhân chạy. `/tmp` là tmpfs trong RAM; phần còn lại là ổ ghi được.
- **Giao tiếp với nhân**: nhân gắn ảnh ext4 làm `/` (`kernel/volume.c`), và
  archive khởi động chồng thêm `/.sfinit`, `/.sfroot`, `/Windows/*`, `/.sfgui`
  và `/.sfbin`. `.sfroot` là cấu hình phân tách bằng NUL do `tools/pack.py`
  ghi và `run_init` đọc (`sf.quiet=1`, `sf.exe`, `sf.strace=1` và dòng lệnh).

Bản sao ổ gốc mà nhân dùng là `state/sfos/rootfs.ext4` (`SFOS_DIR`, tạo từ
`SFOS_FS=../sfos/build/sfos.ext4`): `tools/rootfs.py` ghi nó ở lần build đầu
(ảnh ext4 thô hoặc `.ext4.gz` được chép, tar hay thư mục được giải nén), các lần
sau dùng lại, giữ nguyên gói đã cài và tệp. Đặt `SFOS_DIR` khác cho máy mới.

## 3. sf-desktop

Repo desktop (submodule `user/sf-desktop`, cũng có thể checkout ở
`../sf-desktop`) chứa ba phiên:

- **native**: `native/*.c` dựng `sfscreen`, compositor ở chế độ người dùng,
  cùng các client `clock`, `memory`, `files` và `terminal`. `sfscreen` cài một
  phần máy chủ X11 (`x11.c`, socket `/tmp/.X11-unix/X0`) và một máy chủ Wayland
  (`wayland.c`, socket `/tmp/wayland-0`), vẽ các surface Win32 thành cửa sổ (nó
  đọc danh sách cửa sổ và điểm ảnh bằng `SF_DISPLAY_LIST`/`SF_DISPLAY_SURFACE`)
  và xuất khung hình bằng các ioctl hiển thị của SF. Nó được đóng gói vào
  `/.sfgui` cùng loader và thư viện riêng, và `/.sfgui/xstart` trỏ tới nó.
- **xfce**: `xfce/stage.py` cài XFCE4 (`xfwm4`, panel, Thunar, terminal) dưới
  `/opt/xfce`, cùng `xstart`, `sf-login` và `sf-display`.
- **plasma**: `plasma/CMakeLists.txt` dựng một số thành phần Plasma 6.6.7 từ
  mã nguồn KDE ghim trong `upstream/`; `plasma/stage.py` cài chúng dưới
  `/opt/plasma`; `plasma/windows.cpp` là cầu nối Qt cho cửa sổ Win32.

ABI hiển thị dùng chung là `screen.h` (giữ giống hệt
`sf-kernel/include/screen.h`; lúc build kiểm tra bằng `cmp`).

## 4. Runtime Windows

Hai nửa:

- **Hệ thống con NT trong nhân** (`kernel/nt.c`, `kernel/pe.c`,
  `kernel/winpath.c`, `kernel/scm.c`, `kernel/section.c`): nạp PE, relocation,
  import, PEB, TEB và TLS, đối tượng và handle NT, section và view ánh xạ,
  registry, chuyển đổi đường dẫn DOS và trình quản lý dịch vụ.
- **DLL chế độ người dùng** (`runtime/*.c`, biên dịch bằng MinGW vào
  `/Windows/System32`): `ntdll`, `kernel32`, `user32`, `gdi32`, `msvcrt`,
  `advapi32`, `ws2_32`, `shell32`, `comctl32` và các DLL khác trong
  `runtime/modules.txt`; `runtime/i386` thêm `ntdll`, `kernel32`, `msvcrt`
  32-bit cho chương trình console WOW64. Một số mã nguồn được biên dịch từ cây
  Wine 11.0 ghim trong `third_party/wine`.

Các DLL vào nhân qua ABI dịch vụ NT (`SfModule` 0x2001, `SfDisplay` 0x1007,
`NtCreateFile`, `NtUser*`, ...). Ổ DOS ánh xạ vào VFS (`kernel/winpath.c`):
`C:` là `/Windows`, `Z:` là `/`, nên `C:\Apps` là `/Windows/Apps` và
`C:\Windows\System32` là `/Windows/System32`. `C:\Users\root` và
`C:\Windows\Windows\System32` là symlink tới `/root` và `/Windows/System32`,
do `tools/pack.py` tạo.

## 5. sf-display

Cầu nối giữa desktop X11 và framebuffer SF:

- **Phía nhân** (`arch/x86_64/video.c`, ABI trong `include/screen.h`): tiến
  trình foreground sở hữu mở tty điều khiển bằng `SF_DISPLAY_OPEN`, đặt chế độ
  VBE bằng `SF_DISPLAY_MODE`, đẩy cả khung hình XRGB8888 bằng
  `SF_DISPLAY_FLIP` và hỏi `SF_DISPLAY_INPUT` để lấy sự kiện bàn phím, chuột.
  Các ioctl khác phơi danh sách cửa sổ Win32, control và surface
  (`SF_DISPLAY_WIDGETS`, `SF_DISPLAY_CHILDREN`, `SF_DISPLAY_NOTIFY`,
  `SF_DISPLAY_ITEMS`, `SF_DISPLAY_SURFACE`, `SF_DISPLAY_SEND`).
  `SF_DISPLAY_INFO` và `SF_DISPLAY_CAPTURE` truy vấn và chụp màn hình, còn
  `/dev/fb0` cho phép đọc framebuffer và `FBIOGET_VSCREENINFO`/
  `FBIOGET_FSCREENINFO`.
- **Phía người dùng** (`user/sf-desktop/xfce/display.c` và
  `plasma/display.c`): `sf-display` mmap tệp framebuffer XWD của Xvfb, kiểm
  tra header, mở `/dev/tty`, đặt chế độ, rồi lặp: lấy hết sự kiện SF và phát
  lại qua XTest, theo dõi XDamage để biết khi cần vẽ lại và flip điểm ảnh khi
  có thay đổi.

Chỉ một tty được sở hữu màn hình tại một thời điểm (`display_ioctl` kiểm tra
pid trong `arch/x86_64/video.c`). Khi tiến trình sở hữu thoát, đóng hoặc exec
chương trình mới, nhân gỡ nó ra (`display_detach`, gọi từ `kernel/task.c` và
`kernel/exec.c`) và tty chuyển về console văn bản, mà `video_switch` đặt lại
640×480 khi không có màn hình đồ họa đang hoạt động.

## Bản đồ thành phần

| Thành phần | Vị trí chính | Giao tiếp với |
| --- | --- | --- |
| sf-kernel | `arch/`, `kernel/`, `include/` | mọi thứ, qua syscall và thiết bị |
| sfos | `../sfos/overlay`, `filesystem.sh` | nhân gắn nó làm `/` |
| sf-desktop | `user/sf-desktop/` (`native`, `xfce`, `plasma`) | ioctl hiển thị, socket X11/Wayland |
| Runtime Windows | `runtime/`, `kernel/nt.c` v.v. | ABI dịch vụ NT, VFS |
| sf-display | `arch/x86_64/video.c`, `xfce/display.c`, `plasma/display.c`, `screen.h` | tệp XWD của Xvfb ↔ framebuffer VBE |
