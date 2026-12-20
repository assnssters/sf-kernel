# SF Kernel

[English](README.md) · **Tiếng Việt** · [SFOS](https://github.com/assnssters/sfos/blob/main/README.vi.md) · [SF Desktop](https://github.com/assnssters/sf-desktop/blob/main/README.vi.md)

SF là nhân hệ điều hành độc lập, chạy chương trình Linux ELF và một phần ứng dụng Windows PE trên x86-64. Bạn có thể khởi động Bash và BusyBox, dùng ổ SFOS ghi được dựa trên Ubuntu hoặc tạo ảnh raw chứa desktop XFCE hay KDE Plasma. [Bản ARM64](docs/arm64.md) chạy ứng dụng Linux trên QEMU `virt`.

## Biên dịch và khởi động

Trên máy chủ Debian hoặc Ubuntu x86-64, cài các công cụ dưới đây cho cấu hình mặc định. Nếu cần desktop XFCE hoặc Plasma, dùng Ubuntu 26.04 để cài thêm các gói tương ứng.

```sh
sudo apt-get update
sudo apt-get install git build-essential python3 musl-tools busybox-static file \
    e2fsprogs dosfstools fakeroot tar gzip xz-utils zstd curl ca-certificates \
    qemu-system-x86 seabios qemu-system-gui ncurses-base \
    gcc-mingw-w64-x86-64 gcc-mingw-w64-i686 \
    libwayland-dev libwayland-bin wayland-protocols libxcb1-dev libxkbcommon0 \
    xkb-data x11-utils wayland-utils x11proto-dev libvterm-dev fonts-dejavu-mono python3-pil
git clone https://github.com/assnssters/sf-kernel.git
cd sf-kernel
git submodule update --init --depth 1 -- user/sf-desktop
make -j4
make gui
```

Tại `sf#`, gõ `xstart` để mở desktop. Nhấn **Alt+Esc** để trở về Bash, rồi gõ `exit` trên tty1 để tắt máy. Dùng `make run` nếu chỉ cần cổng nối tiếp. Ảnh `build/sf.img` chạy ngoại tuyến và lưu thay đổi trong RAM.

Danh sách gói desktop nằm trong `user/sf-desktop/xfce/ubuntu-26.04.txt` và `user/sf-desktop/plasma/ubuntu-26.04.txt`:

```sh
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/xfce/ubuntu-26.04.txt
```

`build.sh` dựng ảnh XFCE mặc định, còn `run.sh [gui|console]` khởi động ảnh đó. Cả hai nhận `SFOS_FS` và `WINDOWS` từ biến môi trường.

| Tùy chọn | Thành phần trong ảnh |
| --- | --- |
| `DESKTOP=none` | Chỉ có dòng lệnh. Bỏ qua SF Desktop và các gói cần để biên dịch giao diện. |
| `DESKTOP=xfce` (mặc định) | Panel XFCE4, Xfwm4, Thunar, terminal XFCE và phiên native của SF. |
| `DESKTOP=native` | Phiên X11 và Wayland gọn nhẹ với Clock, Files, Memory và Terminal. |
| `DESKTOP=plasma` | KDE Plasma 6.6.7, KWin X11, điều khiển Qt/KDE cho Win32 và phiên native. Cần SFOS. |
| `WINDOWS=off` | Bỏ các DLL Windows và cả hai trình biên dịch MinGW. |
| `WINDOWS=win64` | 34 DLL x64 trong danh mục runtime cho các ứng dụng PE32+ được hỗ trợ. Cần MinGW x86-64. |
| `WINDOWS=wow64` (mặc định) | Thêm `ntdll`, `kernel32` và `msvcrt` 32-bit cho ứng dụng dòng lệnh i386. Cần cả hai bản MinGW. |

Kết hợp các tùy chọn trong từng lệnh `make`, chẳng hạn `make -j4 run DESKTOP=none WINDOWS=off`. Công cụ đóng gói lấy DLL theo [danh sách thư viện](runtime/modules.txt). Ảnh desktop cũng biên dịch các ứng dụng Wine được chọn từ mã nguồn khi bật hỗ trợ Windows. `make clean` xóa kết quả biên dịch của kernel và `sfrun`. Các ổ lưu dữ liệu và ảnh raw mặc định nằm trong `state/`.

## SFOS, XFCE và KDE Plasma

Biên dịch [SFOS](https://github.com/assnssters/sfos/blob/main/README.vi.md#biên-dịch-và-khởi-động) tại `../sfos` để dùng mặc định `SFOS_FS=../sfos/build/sfos.ext4`, hoặc tải hệ thống tệp 1 GiB theo hướng dẫn dưới đây. Giữ đuôi `.ext4.gz` cho tệp nén.

```sh
curl -fLO https://github.com/assnssters/sfos/releases/download/v1.1.0/sfos-v1.1.0-amd64.ext4.gz
echo '77c16363063ae079ba41ae4a74d59d0b9672510ac35e2555a3e66bd85d5e9489  sfos-v1.1.0-amd64.ext4.gz' | sha256sum -c -
export SFOS_FS="$PWD/sfos-v1.1.0-amd64.ext4.gz"
make -j4 sfos-gui
```

`make sfos` mở dòng lệnh qua cổng nối tiếp. Lần đầu khởi động, SF sao chép ảnh gốc vào `state/sfos/rootfs.ext4`. Những lần sau dùng lại ổ này, gồm cả dữ liệu và các gói đã cài. Đặt `SFOS_DIR` để tạo máy riêng. Tại `sfos#`, dùng `apt update`, `apt install -y file` và `dpkg --audit` để quản lý gói. `/tmp` nằm trong RAM.

Với XFCE, `DESKTOP=xfce` là mặc định. `make xfce-image` dựng đĩa khởi động, còn `make xfce-gui` hoặc `make xfce-console` khởi động đĩa đó. Lần dựng đầu sao chép ảnh gốc sang `state/xfce/rootfs.ext4`, thêm runtime XFCE đã stage vào `/opt/xfce` rồi dùng lại ổ này. Với desktop này, `make sfos-gui` tương đương `make xfce-gui`.

Để dùng Plasma, cài [các gói bổ sung](https://github.com/assnssters/sf-desktop/blob/main/docs/plasma.vi.md) trên máy chủ và biên dịch desktop từ mã KDE đã ghim.

```sh
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/plasma/ubuntu-26.04.txt
make -j4 plasma-image DESKTOP=plasma
make plasma-gui DESKTOP=plasma
```

Gõ `xstart` tại `sfos#`. Mở **Terminal** từ panel hoặc dùng **Kickoff** để tìm ứng dụng. Plasma mặc định ở 1280×800, 96 DPI với 2304 MiB RAM cho máy ảo. QEMU TCG có thể cần vài phút để khởi động. Dùng `xstart --resolution 1600x900` để đổi độ phân giải. Sau khi thoát Plasma, chạy `/.sfgui/xstart` để mở phiên native.

Lần đầu dựng desktop, công cụ ước lượng dung lượng cần thêm từ các tệp đã stage rồi chừa khoảng trống cho ext4. Những lần sau dùng lại `state/xfce/rootfs.ext4` hoặc `state/plasma/rootfs.ext4`. Để cài phiên bản desktop mới bên cạnh bản đang dùng, chọn `XFCE_DIR` hoặc `PLASMA_DIR` khác cho cả hai lệnh. Xem [hướng dẫn desktop](docs/desktop.md) để biết cách quản lý cửa sổ và phiên làm việc.

## Ảnh raw cho ổ đĩa và USB

Sau khi chuẩn bị SFOS và các gói desktop ở trên, tạo một ổ duy nhất và khởi động qua USB. Gõ `exit` trên tty1 để tắt máy rồi khởi động lại cùng ảnh qua IDE.

```sh
make -j4 raw DESKTOP=xfce WINDOWS=wow64
make raw-usb DESKTOP=xfce SF_GUI=1
make raw-run DESKTOP=xfce SF_GUI=1
```

- Ảnh mặc định nằm ở `state/raw/sfos-$(DESKTOP).img`. Thêm `RAW_IMAGE=/path/to/sfos.img` vào cả ba lệnh để chọn đường dẫn khác. `make raw` từ chối ghi đè ảnh hiện có. Hai lệnh khởi động dùng trực tiếp ổ đã tạo. Bỏ `SF_GUI=1` để dùng cổng nối tiếp.
- `RAW_ROOT` mặc định lấy giá trị của `SFOS_FS`. Mỗi lần dựng ảnh đều đọc lại nguồn. Bạn có thể chọn ổ ext4 của máy đã tắt để giữ các gói và tệp tùy chỉnh. [Công cụ tạo ảnh](tools/disk.py) ghi MBR, kernel, phân vùng ext2 chứa gói khởi động, phân vùng FAT32 và phân vùng thứ ba có thể ghi cho `/`.
- Để chỉ dùng dòng lệnh, chạy `make -j4 raw DESKTOP=none WINDOWS=off` rồi `make raw-usb DESKTOP=none`. Ảnh desktop với SFOS 1 GiB có kích thước khoảng 1,81 GiB.
- Với thiết bị vật lý, dùng công cụ ghi ảnh raw ở chế độ ghi toàn ổ. Thao tác này thay thế bảng phân vùng và dữ liệu trên ổ đích. Máy cần BIOS x86-64 kiểu cũ có EDD và sector 512 byte. [Mã đọc ghi qua firmware](arch/x86_64/media.c) dùng số ổ được chọn khi khởi động. USB và IDE đã chạy trong QEMU. Phần cứng thật chưa được xác minh, máy chỉ có UEFI chưa được hỗ trợ và giao diện đồ họa cần bộ hiển thị tương thích Bochs VBE.

## Chạy ứng dụng Windows

Chuẩn bị chương trình của bạn cùng các DLL riêng nếu có. Để chạy ứng dụng dòng lệnh, trước tiên hãy dựng runtime Windows.

```sh
make -j4 winapi
python3 tools/winapi.py --check /path/to/program.exe
python3 tools/winapi.py --delay --check /path/to/program.exe
./sfrun -r /path/to/rootfs.tar.gz --wine build/wine/bundle -- program.exe --version
```

`sfrun` chuyển tham số vào máy ảo, tách stdout khỏi stderr và trả về mã thoát của chương trình. Runtime Windows nằm trong gói khởi động và được nạp từ `/Windows/System32`. Với i386, dùng `python3 tools/winapi.py build/root/Windows/SysWOW64 --check /path/to/program.exe`.

Với ứng dụng đồ họa x64, dùng `make xfce-gui WIN_APPS='/path/to/program.exe /path/to/plugin.dll'`, `make plasma-gui WIN_APPS=...` hoặc truyền cùng `WIN_APPS` cho `make raw DESKTOP=plasma`. Mở desktop rồi chạy `/Windows/Apps/program.exe` trong Terminal. `C:\Apps` tương ứng với `/Windows/Apps`, `C:\Windows\System32` với `/Windows/System32`, `C:\Users\root` với `/root` và `Z:\` với `/`.

SF biên dịch [các phần cần dùng của Wine 11.0](third_party/wine/README.md) vào DLL để tách tham số, xử lý đường dẫn, chuyển đổi văn bản, định dạng chuỗi, thao tác bitmap, hình chữ nhật và hộp thoại. SF đảm nhiệm nạp PE, xử lý lời gọi NT và quản lý tiến trình. Trên Plasma, `BUTTON`, `EDIT` một dòng, `STATIC` và các dạng `MessageBox` đã hỗ trợ dùng điều khiển Qt và KDE thật. `inetcpl.cpl` của Wine mở được bốn trang General, Security, Content và Connections; thay đổi WPAD vẫn còn khi mở lại, còn Cancel hủy thay đổi chưa Apply. `systeminfo.exe` của Wine chạy với WMI `ROOT\CIMV2` cục bộ, chỉ đọc; ứng dụng báo phiên bản ABI hệ điều hành guest, mẫu và xung CPU, bộ nhớ, thời điểm khởi động, DHCP và IP adapter lấy từ SF Kernel. Danh sách hotfix và page file rỗng; các trường phần cứng chưa có dữ liệu được bỏ qua. `tools/winapi.py --delay --check` kiểm tra cả import tĩnh lẫn các ký hiệu nạp trễ của Wine. Khớp import chỉ xác nhận có tên hàm tương ứng, không khẳng định hành vi; ứng dụng vẫn có thể cần API chưa triển khai.

`cmd.exe` của Wine trong guest đã được chạy thử với chuyển hướng output, pipeline, `for /f` nhận dữ liệu ANSI và UTF-16 từ lệnh con `/u`, cùng `mklink`. MSVCRT `_wpopen` hỗ trợ đọc, ghi, giải mã UTF-16, nhận biết EOF và lấy mã thoát của tiến trình con. Để biên dịch các chương trình Wine từ mã nguồn đã ghim và tạo runtime Wine 11.0 riêng cho Linux host:

```sh
make -j4 wine-runtime WINE_HOME=/opt/wine-stable
./sfrun -r /path/to/rootfs.tar.gz --wine build/wine/bundle -- program.exe --help
./sfrun -r /path/to/rootfs.tar.gz --wine build/wine/bundle --plasma
```

`WINE_HOME` phải trỏ tới bản cài Wine 11.0. `make wine-apps` biên dịch các chương trình Windows được chọn từ mã nguồn đã ghim trong `third_party/wine`; `WINE_BUILD` chọn thư mục build và bundle runtime đầu ra. Bundle giữ thư viện Linux của Wine tách biệt với các DLL WinAPI của guest.

Với ảnh `DESKTOP=plasma` có hỗ trợ Windows, bản build từ mã nguồn cung cấp 31 chương trình Windows trong Kickoff và bốn mô-đun Control Panel. EXE nằm trong `/Windows/Apps`, CPL nằm trong `/Windows/System32`; tiện ích dòng lệnh chạy trong Terminal của SF. Xem [bảng tương thích](docs/windows.vi.md) để biết số import, hành vi đã thử và phần còn thiếu. Repo không lưu binary đã biên dịch.

[Trình quản lý dịch vụ](kernel/scm.c) hỗ trợ dịch vụ Windows cục bộ chạy trong tiến trình riêng qua ADVAPI32. Cấu hình dịch vụ được lưu trên ổ ghi được. SF hỗ trợ tự khởi động, nhận lệnh điều khiển và xử lý khi tắt máy. Thay đổi Registry được lưu trên phân vùng guest ghi được; nếu không có phân vùng này, trạng thái Registry chỉ tồn tại trong RAM.

## Môi trường Linux khác

`make boot` nhận thư mục gốc, tệp tar, hệ thống tệp ext2/3/4 hoặc `.ext4.gz`. Thư mục gốc cần có trình nạp và thư viện của hệ điều hành khách. Đặt `ROOTFS` trùng đường dẫn `BOOT_DIR/rootfs.ext4` để giữ dữ liệu giữa các lần khởi động. Các nguồn khác được nhập lại sau mỗi lần chạy.

```sh
make boot ROOTFS=/path/to/rootfs.tar.gz CMD="/bin/sh -c 'uname -a && id'"
tools/mkrootfs.sh /path/to/rootfs.tar.gz state/linux/rootfs.ext4
make boot BOOT_DIR=state/linux ROOTFS=state/linux/rootfs.ext4
make app APP=/path/to/static-elf
```

`make sfrun` tạo trình chạy riêng trên Linux. `./sfrun -r /path/to/rootfs.tar.gz -0 -- /bin/sh` dùng nhân, CPU, mạng và quyền truy cập của máy chủ. Trình chạy hỗ trợ đường dẫn và lời gọi hệ thống, không cách ly ứng dụng. Với AArch64, xem [hướng dẫn ARM64](docs/arm64.md) rồi chạy `make arm64`.

## Mạng và chính sách tiến trình

SFOS dùng [DHCP và IPv4](docs/network.md) với `SF_NIC=virtio`, `e1000` hoặc `rtl8139`. `SF_DNS` chọn máy chủ DNS. `SF_CA_BUNDLE` cung cấp tệp PEM nếu máy khách thiếu chứng chỉ gốc công cộng. `SF_POLICY=policy.json` nhúng [quy tắc ghi nhận hoặc chặn thao tác](docs/policy.md) cho tiến trình Linux và Windows. Các quyền bao gồm lưu trữ, mạng, bộ nhớ thực thi, gắn hệ thống tệp, ghi registry, điều khiển dịch vụ và chụp màn hình.

## Cấu hình và tài liệu

Tùy chọn khởi động và dòng lệnh init của kernel nằm trong `/.sfroot` và `/.sfargs`, gồm `sf.strace=1`, `sf.quiet=1`, `sf.exe` và `sf.exe.stdin`. Xem [sfos.conf(5)](docs/man/sfos.conf.5).

Các trang man nằm trong [docs/man](docs/man):

```sh
man -l docs/man/sfos.1
man -l docs/man/xstart.1
man -l docs/man/sfrun.1
man -l docs/man/sfos.conf.5
```

Các hướng dẫn trong `docs/` gồm [kiến trúc](docs/architecture.md), [desktop](docs/desktop.md), [mạng](docs/network.md), [chính sách tiến trình](docs/policy.md), [runtime Windows](docs/windows.vi.md) và [bản ARM64](docs/arm64.md).

## Triển khai và giới hạn

[Trình khởi động BIOS](arch/x86_64/boot.S) nạp nhân viết bằng C và hợp ngữ. [VFS](kernel/vfs.c) đọc gói khởi động và gắn ổ lưu dữ liệu qua lwext4. [Trình nạp ELF](kernel/exec.c) hỗ trợ chương trình tĩnh, PIE và `PT_INTERP`. [Trình nạp PE](kernel/pe.c) ánh xạ các section, định vị lại địa chỉ, giải quyết import và khởi tạo PEB, TEB, TLS. Các DLL gọi [phân hệ NT](kernel/nt.c).

Hai cấu hình QEMU dùng một CPU. Nhân có 64 vị trí cho tác vụ, 64 mô tả tệp mỗi bảng, stack người dùng 512 KiB và đường dẫn dài tối đa 191 byte. Bộ cấp phát x86-64 quản lý tối đa 3 GiB. ext4 tắt journaling. API Linux và Windows mới được hỗ trợ một phần. Các điều khiển đồ họa Windows cần x64 và Plasma. Plasma dùng X11 và kết xuất bằng CPU. Phiên native hỗ trợ [một phần X11 và Wayland](docs/desktop.md#implementation-and-limits).

Mã nguồn bao gồm [lwIP](third_party/lwip/), [lwext4](third_party/lwext4/LICENSE), [musl math](third_party/musl-math/COPYRIGHT), [nanoprintf](third_party/nanoprintf.h) và [Wine theo LGPL-2.1-or-later](third_party/wine/COPYING.LIB). Thông tin bản quyền desktop nằm tại `/.sfgui/NOTICES`.
