# SF Kernel

[English](README.md) · **Tiếng Việt** · [Kết quả QEMU trên GitHub](https://github.com/assnssters/sf-kernel/actions/workflows/qemu.yml)

SF chạy rootfs Linux **amd64** dùng musl hoặc glibc theo hai cách. `make boot ROOTFS=…` khởi động kernel SF trong QEMU. `./sfrun -r … -- /bin/sh` chạy trực tiếp trên Linux x86-64 với quyền người dùng thường, dùng CPU và mạng của máy chủ.

Trên PC x86-64, SF khởi động qua BIOS và chạy **ELF64 Linux**, **PE32+ Windows (AMD64)** và **PE32 Windows (i386)** ở Ring 3. Các tiến trình dùng chung bộ lập lịch, bộ nhớ, VFS và mạng IPv4. Trên [ARM64](docs/arm64.md), SF khởi động trên bo mạch `virt` của QEMU và chạy chương trình Linux AArch64 ở EL0.

[Biên dịch](#biên-dịch-và-chạy-thử) · [Chạy EXE](#chạy-pe-từ-terminal-linux) · [SFOS và APT](#sfos-và-apt) · [WinMNG](docs/winmng.md) · [Mạng](docs/network.md) · [Chính sách](docs/policy.md) · [Kiểm thử](#chạy-lại-bộ-kiểm-thử)

## KDE Plasma trên SFOS

SF Kernel chạy **KDE Plasma 6.6.7** trong máy ảo SFOS. Shell, panel, Kickoff, thanh tác vụ và đồng hồ số được biên dịch từ mã nguồn KDE. KWin quản lý cả cửa sổ X11 và Win32. Ảnh chụp bên dưới có Bash, `xclock` từ gói Ubuntu `x11-apps` và Notes chạy qua Win32.

![KDE Plasma trong SFOS với Bash, xclock và Notes](docs/plasma-apps.png)

Sau khi cài [công cụ biên dịch](#biên-dịch-và-chạy-thử) và tải [ảnh SFOS 1.1](#sfos-và-apt), chạy trong thư mục kernel trên Ubuntu 26.04 x86-64.

```sh
git submodule update --init --depth 1 -- user/sf-desktop
xargs sudo apt-get install -y --no-install-recommends < user/sf-desktop/plasma/ubuntu-26.04.txt
make -j4 plasma-image SFOS_FS=/path/to/sfos-v1.1.0-amd64.ext4.gz
make plasma-gui
```

Gõ `xstart` tại `sfos#`. Lần đầu mở trên QEMU TCG có thể mất vài phút. Bấm Kickoff rồi gõ `calc` để mở Calculator hoặc bấm biểu tượng Terminal và Notes trên panel. **Alt+Esc** trở về Bash. Phiên Plasma dùng X11, Breeze và Noto ở 1280×800, 96 DPI. Máy ảo dùng 2304 MiB RAM và lưu dữ liệu vào bản sao riêng `state/plasma/rootfs.ext4`. Xem [hướng dẫn biên dịch và sử dụng Plasma](https://github.com/assnssters/sf-desktop/blob/main/docs/plasma.vi.md).

![Kickoff và các ứng dụng yêu thích trên SFOS, chụp qua VNC của QEMU](docs/plasma-kickoff.png)

## Mở desktop từ Bash

Ảnh Bash và SFOS tiêu chuẩn dùng desktop native `sfscreen`. Để mở phiên này trên ổ Plasma, thoát Plasma rồi gõ `/.sfgui/xstart` ở console. Các phím tắt dưới đây dành cho desktop native.

Sau khi cài các gói [bên dưới](#biên-dịch-và-chạy-thử), chạy `make -j8 shell-gui`. Tại dấu nhắc `sf#` trong cửa sổ QEMU, gõ `xstart`. [SF Desktop](https://github.com/assnssters/sf-desktop) mở Clock qua X11, Memory qua Wayland và Notes qua Win32. Có thể mở riêng trình duyệt tệp bằng `xstart files` hoặc chỉ mở thanh tác vụ bằng `xstart --empty`.

![Ba ứng dụng trong ảnh chụp SFOS từ QEMU](docs/desktop.png)

Nhấn **Alt+Space** để tìm ứng dụng hoặc chọn nhóm **Windows**. Mở **Settings** để chỉnh độ phân giải, tỷ lệ, hiệu ứng và hình nền KDE. Bấm **Apply** để lưu vào `/root/.sf-display` trên SFOS hoặc `/tmp/.sf-display` trên ảnh Bash. Thử `xstart --resolution 1280x800 --scale 125` để mở một phiên có vùng làm việc 1024×640. Xem [hướng dẫn desktop](https://github.com/assnssters/sf-desktop/blob/main/README.vi.md) để biết thêm phím tắt.

Trong Notes, nhấn **Ctrl+S** để lưu vào `~/Documents/Notes.txt` trên SFOS hoặc `/tmp/Notes.txt` trên ảnh Bash. Trên ảnh Bash, tệp mất khi tắt máy.

Gõ `xstart terminal` để mở một cửa sổ Bash. Nhấn **Ctrl+Alt+T** để mở thêm cửa sổ. Mỗi cửa sổ có thư mục làm việc, lịch sử lệnh và nhóm tiến trình riêng. Gõ `tty` để xem tên thiết bị và `stty size` để xem số dòng, số cột. Ctrl+C chỉ ngắt lệnh ở cửa sổ đang dùng. `exit` đóng riêng cửa sổ đó.

![Hai cửa sổ Bash độc lập trong QEMU, cửa sổ đầu chạy hello.exe](docs/terminals.png)

Kéo thanh tiêu đề để di chuyển cửa sổ. Alt+1 và Alt+2 chuyển giữa hai desktop, giữ thêm Shift để mang theo cửa sổ đang dùng. Alt+D ẩn và khôi phục cửa sổ. Alt+Tab chuyển cửa sổ, Alt+Enter phóng to hoặc khôi phục, Alt+M thu nhỏ và Alt+F4 đóng. Ctrl+Alt+F1 đến F4 chuyển giữa bốn console. Esc đóng menu hoặc trả về console. Trong Terminal, Esc gửi vào chương trình đang chạy và Alt+Esc thoát desktop. `exit` ở tty1 đồng bộ đĩa và tắt máy. Xem thêm [hướng dẫn SF Desktop](https://github.com/assnssters/sf-desktop/blob/main/README.vi.md).

## Chạy WinMNG và quản lý dịch vụ Windows

Để chạy `./winmng.exe` với SFOS đã có sẵn, dùng `make -j8 build/sfos/boot.img`, sau đó chạy `SF_FORWARD=8765:8765 WIN_APPS=./winmng.exe ./run.sh sfos`. Nếu tệp đã nằm sẵn trong `/Windows/Apps` trên volume, bỏ `WIN_APPS`. Trong máy ảo, gõ `cd /Windows/Apps` rồi `./winmng.exe`. Làm theo hướng dẫn khởi tạo và mở `http://127.0.0.1:8765/` trên máy chủ. Nhấn Ctrl+C để dừng chương trình và giải phóng cổng 8765 trước khi chạy dịch vụ.

Để chạy trong **SF Desktop**, thêm `SF_GUI=1` vào lệnh khởi động trên máy chủ. Tại dấu nhắc `sfos#`, gõ `cd /Windows/Apps` rồi `xstart terminal`. Gõ `./winmng.exe` trong cửa sổ vừa mở. Nhấn **Ctrl+Alt+T** để mở cửa sổ thứ hai, chạy `cat` rồi nhấn Ctrl+C. WinMNG ở cửa sổ đầu vẫn phục vụ yêu cầu đăng nhập và chụp màn hình. Nhấn **Alt+Tab** để quay lại cửa sổ đầu và Ctrl+C để trở về Bash trên cùng PTY.

![WinMNG trên /dev/pts/0 vẫn lắng nghe cổng 8765 sau khi ngắt cat trên /dev/pts/1 trong QEMU](docs/winmng-terminal.png)

Đăng ký WinMNG một lần trong Bash của máy ảo. Giữ nguyên dấu nháy đơn và khoảng trắng sau `binPath=`.

```sh
sc.exe create WinMNG binPath= 'C:\Apps\winmng.exe --windows-service --root C:\Users\root\.winmng'
sc.exe qc WinMNG
sc.exe start WinMNG
sc.exe query WinMNG
```

Khi WinMNG báo `4 RUNNING` và PID khác 0, mở lại địa chỉ trên máy chủ. Dịch vụ chạy trong phiên riêng, nối ba luồng chuẩn với `/dev/null` và không nhận Ctrl+C từ Terminal. `sc.exe stop WinMNG` chờ dịch vụ dừng hẳn. Khi thấy `1 STOPPED` và PID 0, bạn có thể chạy ngay `sc.exe start WinMNG`.

Sau khi đăng nhập, [bảng tài nguyên](docs/winmng.md#dashboard) hiển thị tiến trình Linux và Windows, tải CPU, RAM, ổ `C:\` dùng ext4 và lưu lượng trên `sf0`. Chờ một lần cập nhật để xem tốc độ đọc ghi và truyền nhận. Xung nhịp hiển thị là tần số tham chiếu của CPU ảo do SF đo khi khởi động.

Mở [File Manager](docs/winmng.md#file-manager) để duyệt ổ `C:\`, tìm và sửa văn bản UTF-8, tải tệp lên hoặc xuống, sao chép, di chuyển và xoá cả cây thư mục. Mục **Properties** hiển thị dung lượng thư mục và số byte còn trống trên ổ. WinMNG có thể nén và giải nén ZIP, TAR và TAR.GZ.

Trang [Monitor](docs/winmng.md#monitor) hỗ trợ chụp ảnh JPEG của console 640×480 và xem trực tiếp desktop `xstart`. Khi desktop ở 1280×800 với tỷ lệ 125%, WinMNG chụp toàn bộ màn hình và trả ảnh 896×560 ở mức thu nhỏ mặc định 70%. Chuyển từ tty1 sang tty2 sẽ chặn cả yêu cầu chụp mới lẫn luồng đang mở của dịch vụ trên tty1. Quyền `screen-capture` áp dụng cho cả Linux và Windows. Cài `python3-websockets` phiên bản 15 trở lên để chạy bài thử. Bài thử ghép từng vùng ảnh JPEG từ WebSocket rồi đối chiếu [hình lúc mở menu](docs/winmng-launcher.png) và khi đóng menu với VGA của QEMU.

Chạy `make test-winmng WINMNG=./winmng.exe` để kiểm tra trên volume tạm. Bài thử tạo mật khẩu cho lần chạy đầu, đăng nhập khi chạy từ Bash rồi đăng nhập lại sau khi dịch vụ tự khởi động. Cả hai lần đều đối chiếu tệp 262.148 byte, phần tải xuống qua HTTP 206 và nội dung của ba định dạng nén. Sau lần khởi động thứ hai, bài thử kiểm tra việc xoá `C:\SfFiles`, dừng dịch vụ rồi dùng bàn phím QEMU để chạy WinMNG trong Terminal và đối chiếu ảnh JPEG với VGA.

Để WinMNG tự chạy từ lần khởi động SFOS tiếp theo, dùng `sc.exe config WinMNG start= auto`. Kiểm tra `sc.exe qc WinMNG` để thấy `START_TYPE: 2`. SFOS lưu cấu hình tại `/Windows/System32/config/SFServices`. Nếu dùng `WIN_APPS` để đưa tệp EXE vào máy ảo, truyền lại biến này mỗi lần khởi động. Sau khi khởi động lại, dùng `sc.exe query WinMNG` để kiểm tra trạng thái trước khi mở trang web. Chạy trực tiếp bằng `./run.sh exe` hoặc đặt `CMD` sang chương trình khác sẽ bỏ qua bước tự khởi động dịch vụ.

Khi gõ `exit` trên tty1, SFOS gửi `SERVICE_CONTROL_SHUTDOWN` cho các dịch vụ nhận lệnh này và dùng `STOP` cho các dịch vụ chỉ nhận lệnh dừng. Tất cả dịch vụ có chung 5 giây để thoát. Sau đó SFOS kết thúc tiến trình dịch vụ còn lại rồi đồng bộ ổ đĩa.

`sc.exe query` liệt kê các dịch vụ. Dùng `sc.exe config WinMNG start= disabled` để chặn khởi động hoặc `start= demand` để trở về chế độ thủ công mặc định. `sc.exe delete WinMNG` xoá đăng ký và giữ lại dữ liệu trong `/root/.winmng`. [Trình quản lý dịch vụ](docs/winmng.md#run-winmng-as-a-windows-service) hỗ trợ tối đa 16 dịch vụ cục bộ, mỗi dịch vụ chạy trong một tiến trình riêng. Hiện chưa hỗ trợ quan hệ phụ thuộc hoặc tài khoản riêng cho dịch vụ.

[Chính sách](docs/policy.md) `service-control` giới hạn quyền tạo, sửa, xoá, khởi động và gửi lệnh đến dịch vụ. Thay đổi cấu hình cần thêm quyền `registry-write` và `disk-write` trên volume ngoài. Dịch vụ kế thừa các giới hạn của tiến trình đăng ký, sửa cấu hình và khởi động, cùng quy tắc dành cho tệp EXE. Khi tự khởi động, tiến trình khởi chạy là `/.sfinit` (PID 1).

## Bản phát hành

| Phiên bản | Tính năng | Điểm kiểm tra |
| --- | --- | ---: |
| [v0.5.0](https://github.com/assnssters/sf-kernel/releases/tag/v0.5.0) | `./run.sh exe`, runtime Windows x64, tiến trình con và ánh xạ tệp chia sẻ | 175 mặc định + 3 Docker, [Windows](docs/windows.log) và [APT](https://github.com/assnssters/sf-kernel/blob/v0.5.0/docs/apt.log) chạy riêng |
| [v0.4.0](https://github.com/assnssters/sf-kernel/releases/tag/v0.4.0) | Khởi động [SFOS v1.1.0](https://github.com/assnssters/sfos/releases/tag/v1.1.0) bằng `make sfos` hoặc `./run.sh sfos` | 175 mặc định + 3 Docker và [bài thử APT riêng](https://github.com/assnssters/sfos/blob/v1.1.0/docs/apt.log) |
| [v0.3.0](https://github.com/assnssters/sf-kernel/releases/tag/v0.3.0) | Khởi động ảnh ext4 độc lập, cập nhật chỉ mục và cài gói Ubuntu bằng APT | 175 mặc định + 3 Docker và [bài thử APT riêng](https://github.com/assnssters/sf-kernel/blob/v0.3.0/docs/apt.log) |
| [v0.2.0](https://github.com/assnssters/sf-kernel/releases/tag/v0.2.0) | Toàn bộ bản QEMU, thêm `sfrun` với ptrace và SIGSYS, dùng chung ảnh ext4 và kiểm thử Docker export | 175 mặc định + 3 Docker |
| [v0.1.0](https://github.com/assnssters/sf-kernel/releases/tag/v0.1.0) | Kernel x86-64, ELF64, PE32+, `sfsh`, lưu trữ, mạng và sáu rootfs trong QEMU | 108 |

Mỗi bản có mã nguồn theo tag, gói `.tar.gz` chứa ảnh đĩa đã dựng và `SHA256SUMS`. Giải nén gói `sf-kernel-…-x86_64.tar.gz`, vào thư mục vừa tạo và chạy `./run.sh` để mở `sfsh` hoặc `./run.sh test` để chạy 37 kiểm tra gốc. Hai lệnh cần QEMU x86-64 và Python 3 trên máy chủ. Từ v0.5.0, có thể [chạy ngay `hello.exe`](#chạy-pe-từ-terminal-linux) mà không cần tải SFOS.

![sfsh nhận lệnh từ bàn phím PS/2 trong QEMU](docs/sfsh.png)

## SFOS và APT

[SFOS](https://github.com/assnssters/sfos) là dự án filesystem riêng, dựa trên Ubuntu Base 24.04.4 LTS amd64. SF Kernel khởi động từ đĩa BIOS và gắn ảnh SFOS làm `/` qua virtio-blk. Cả `apt` và `dpkg` chạy trong máy ảo.

### Chạy hai gói phát hành

Tải `sf-kernel-v0.5.0-x86_64.tar.gz` và `SHA256SUMS` từ [SF Kernel](https://github.com/assnssters/sf-kernel/releases/tag/v0.5.0), cùng `sfos-v1.1.0-amd64.ext4.gz` từ [SFOS](https://github.com/assnssters/sfos/releases/tag/v1.1.0). Đặt ba tệp cạnh nhau trên máy Linux có QEMU x86-64 và Python 3.

```sh
sha256sum -c SHA256SUMS
tar -xzf sf-kernel-v0.5.0-x86_64.tar.gz
cd sf-kernel-v0.5.0-x86_64
./run.sh sfos ../sfos-v1.1.0-amd64.ext4.gz
```

Tại dấu nhắc `sfos#`, thử cài và chạy ba chương trình.

```sh
apt update
apt install -y hello bc file
hello
echo '6*7' | bc
file /usr/bin/hello
dpkg -s hello
exit
```

`hello` in `Hello, world!`, `bc` trả về `42` và `file` nhận dạng tệp ELF x86-64. `exit` ghi dữ liệu rồi tắt máy. Dùng `./run.sh sfos` để mở lại cùng hệ thống. Đặt `SFOS_DIR` trỏ tới cùng một thư mục tuyệt đối khi chuyển sang phiên bản kernel khác.

[Xem ảnh cài hello và kiểm tra phiên bản SFOS trong QEMU](https://github.com/assnssters/sfos/blob/v1.1.0/docs/sfos.png)

### Dựng từ hai kho mã nguồn

Sau khi cài [công cụ biên dịch](#biên-dịch-và-chạy-thử), đặt hai thư mục `sf-kernel/` và `sfos/` cạnh nhau. Từ thư mục `sf-kernel/`, chạy các lệnh sau.

```sh
make -C ../sfos
make -j8 sfos-image
make sfos
```

- `make -C ../sfos` tạo `../sfos/build/sfos.ext4` dung lượng 1 GiB. Đặt `SFOS_FS=/path/to/sfos.ext4` hoặc `SFOS_FS=/path/to/sfos.ext4.gz` khi dùng ảnh khác.
- `make sfos-image` tạo `state/sfos/boot.img` chứa lệnh khởi động `/.sfinit sfos`. Lần đầu nó tạo bản sao ghi được `state/sfos/rootfs.ext4`. Những lần sau SF dựng lại đĩa khởi động và dùng lại volume này. `make clean` giữ nguyên `state/sfos/`.
- `make sfos` thực hiện bước trên rồi chạy QEMU với 896 MiB RAM và mạng IPv4. Để thử trên một bản sao mới, dùng `make sfos SFOS_DIR=state/sfos-thu`. Chờ QEMU thoát trước khi mở lại cùng một volume hoặc chạy `e2fsck -fn state/sfos/rootfs.ext4`.
- `make sfos CMD="/bin/sh -ec 'hello && dpkg -s hello'"` chỉ chạy lệnh đã chỉ định. Mặc định `OPTIONS=sf.quiet=1` ẩn các dòng nạp ELF và khởi chạy tiến trình. Dùng `OPTIONS=sf.strace=1` để xem đường dẫn thực thi và thống kê syscall thiếu.

Khi chuyển từ SF Kernel v0.3.0, dữ liệu cũ nằm ở `state/may/`. Sau khi tắt máy ảo cũ, dùng `make sfos SFOS_DIR=state/may CMD=/sbin/may-init` để mở lại volume đó với init của phiên bản trước.

### Kiểm tra APT trực tuyến

`make -s test-apt SFOS_FS=/đường/dẫn/sfos.ext4.gz` cần Internet, dùng bản sao tạm của `SFOS_FS` và ghi `build/apt.log`. [Bài thử](tools/apt_test.py) xác minh chỉ mục qua `gpgv`, cài gói và các phụ thuộc, kiểm tra `dpkg --audit` và quyền sở hữu chỉ mục `man-db`. Sau khi khởi động lại, bài thử chạy các lệnh kiểm tra phần cứng, cập nhật chỉ mục và cài lại `hello`. [Nhật ký hai lần khởi động](docs/apt.log) có kết quả `e2fsck -fn` sau mỗi lần tắt máy.

Trong SFOS, bạn có thể kiểm tra các thiết bị của máy ảo bằng các lệnh sau.

```sh
apt install -y x11-apps iproute2 pciutils net-tools
dpkg --audit
ip -br a
ip route
lsblk -f
lspci -n
lscpu -ye
ps aux
```

Trước khi cài gói, `ip`, `ifconfig` và một số lệnh khác có bản BusyBox trong `/.sfbin`. Thư mục này nằm cuối `PATH` để ưu tiên công cụ của Ubuntu. [procfs](kernel/proc.c) cung cấp dữ liệu về tiến trình, luồng, descriptor và bộ nhớ. [sysfs](kernel/sysfs.c) cung cấp thông tin CPU, đĩa, PCI, mạng và framebuffer. Trên [ổ Plasma](#kde-plasma-trên-sfos), gõ `xclock &` trong Terminal để mở đồng hồ của gói `x11-apps`. Desktop native hỗ trợ [một phần giao thức X11](docs/desktop.md#implementation-and-limits).

Trong [lần thử thêm](https://github.com/assnssters/sfos/blob/v1.1.0/docs/apt-tools.log), `apt install -y curl wget nano` cài 17 gói. Sau khi khởi động lại, `curl` và GNU `wget` tải qua HTTP cùng tệp `InRelease` với SHA256 trùng khớp. Đã kiểm tra `nano --version`. Các cảnh báo về trang `man` xuất hiện do Ubuntu Base lược bỏ tài liệu này.

## Biên dịch và chạy thử

Trên Debian hoặc Ubuntu x86-64, dùng GNU Make ≥ 4.3, Python ≥ 3.11 và GNU tar. Các lệnh dưới đây cài công cụ cho cả hai ABI, hai backend native và các bài thử.

```sh
sudo apt-get install build-essential binutils linux-libc-dev python3 python3-pil \
    musl-tools gcc-mingw-w64-x86-64 gcc-mingw-w64-i686 qemu-system-x86 e2fsprogs dosfstools \
    curl ca-certificates openssl file busybox-static tar gzip xz-utils zstd fakeroot \
    ncurses-base libwayland-dev libwayland-bin wayland-protocols libxcb1-dev \
    libxkbcommon0 xkb-data git x11-utils wayland-utils qemu-system-gui \
    x11proto-dev libvterm-dev fonts-dejavu-mono
git submodule update --init --depth 1 -- user/sf-desktop
make -j8 all build/shell.img
make shell
```

`make shell` mở Bash qua serial. `make shell-gui` mở cửa sổ QEMU. Dùng các phím mũi tên để xem lịch sử và sửa dòng lệnh, gõ `exit` hoặc Ctrl+D ở dòng trống để thoát. Thử các lệnh sau trong Bash.

```sh
cd /tmp; pwd
export CARD=green; echo "$CARD test"
echo first >file; echo second >>file; cat <file | cat
false && echo bad || echo $?; true && echo done
uname -a
hello.exe
```

Ảnh `build/sfsh.img` dành cho kiểm thử [`sfsh`](user/sfsh.c) và lưu trữ. [TTY](kernel/tty.c) quản lý termios và nhóm tiến trình riêng của từng terminal. Ctrl+C gửi `SIGINT` đến nhóm đang giữ terminal. Trong [phiên thử serial](docs/shell.log), ngắt `cat` rồi gõ `echo $?` cho kết quả `130`.

| Lệnh | Kết quả |
| --- | --- |
| `make` | Tạo ảnh đĩa raw `build/sf.img` dung lượng 49 MiB |
| `make run` | Chạy PID 1 của bộ thử ELF và PE, truyền serial ra terminal |
| `make shell` / `make shell-gui` | Chạy `build/shell.img` qua serial hoặc cửa sổ QEMU |
| `make sfos` | Khởi động SFOS từ `SFOS_FS` lần đầu, dùng lại dữ liệu trong `SFOS_DIR` các lần sau |
| `make test-apt` | Thử cài gói qua Internet trên volume tạm và kiểm tra lại sau khi boot |
| `make winapi` | Đếm hàm, dữ liệu và chuyển tiếp xuất từ các module thực trong `System32` |
| `make test-windows` | Kiểm tra ứng dụng Windows x64, runtime và launcher trên volume tạm |
| `make test-services` | Kiểm tra 16 mục đăng ký qua sáu lần boot, gồm phân quyền, tự khởi động, ghi dữ liệu khi tắt máy, quá hạn và xoá dịch vụ |
| `make test-winmng WINMNG=./winmng.exe` | Kiểm tra đăng nhập, tài nguyên, danh sách tiến trình, đăng xuất, khởi động lại dịch vụ và lưu cấu hình qua hai lần khởi động SFOS trên volume tạm |
| `make shell-screenshot` | Gõ lệnh bằng PS/2 qua QMP, lưu `build/bash.png` và `build/shell-capture.log` |
| `make test-screen` / `make test-screen-sfos` | Chạy và chụp desktop qua QMP trên ảnh Bash hoặc bản sao SFOS |
| `make test-plasma PLASMA_DIR=build/plasma-test SFOS_FS=/path/to/sfos.ext4.gz` | Thử riêng KDE với chuột và bàn phím PS/2, tìm trong Kickoff, nhập liệu Win32, đổi kích thước Terminal và mở lại phiên |
| `make sfrun` | Biên dịch trình chạy native tĩnh với musl |
| `make -s -j8 test` | Chạy bộ thử gốc và các kiểm tra mở rộng, lưu log trong `build/` |
| `make screenshot` | Tạo `build/window.png` và `build/capture.log` |
| `make gui` | Mở cửa sổ QEMU, giữ hình cuối sau khi PID 1 thoát |
| `make clean` | Xóa `build/` và `sfrun`, giữ cache rootfs ngoài `build/` |

QEMU chạy TCG với `-cpu max`, một CPU, RAM 128 MiB mặc định, 384 MiB cho `make boot` và 896 MiB cho `make sfos`. Các đích kiểm thử và chụp ảnh chạy được trên máy không có màn hình. Để dùng `make gui`, `make shell-gui` hoặc `make app-gui`, cần phiên đồ họa và QEMU có GTK hoặc SDL. Trên Ubuntu có thể cài thêm `qemu-system-gui`.

## Khởi động rootfs Linux trong QEMU

Ví dụ dùng Alpine minirootfs 3.21.3. Sau khi chạy ma trận kiểm thử, có thể dùng luôn tệp `sf-alpine.tar.gz` trong `${SF_CACHE:-$HOME/.cache/sf-kernel}`.

```sh
curl -fL https://dl-cdn.alpinelinux.org/alpine/v3.21/releases/x86_64/alpine-minirootfs-3.21.3-x86_64.tar.gz -o alpine.tar.gz
make boot ROOTFS=alpine.tar.gz CMD=/bin/sh
make boot ROOTFS=alpine.tar.gz OPTIONS=sf.strace=1 \
    CMD="/bin/sh -c 'uname -a && cat /etc/os-release && ls / && apk --version'"
```

[`tools/mkrootfs.sh`](tools/mkrootfs.sh) nhận thư mục, tar phẳng, `.tar.gz`, `.tar.xz`, `.tar.zst`, tar từ `docker export`, ảnh raw chứa trực tiếp ext2/3/4 hoặc ảnh `.ext4.gz`. Công cụ dùng `mke2fs -d` cho cây tệp và tự dùng `fakeroot` nếu có khi người dùng thường nhập archive. `fakeroot` giúp giữ UID, GID và mode đặc biệt của tệp, nhất là với Arch. `--fs ext2`, `--fs ext3` hoặc `--fs ext4` chọn định dạng khi tạo ảnh mới. Với ảnh raw hoặc `.ext4.gz`, công cụ sao chép hoặc giải nén hệ thống tệp sẵn có.

`make boot-image ROOTFS=…` tạo đĩa BIOS `boot.img` cùng `rootfs.ext4` trong `BOOT_DIR` (mặc định `build`). `make boot` còn gắn volume qua virtio-blk và khởi động QEMU. Nếu không đặt `CMD`, [init](user/init.c) ưu tiên `/bin/bash`, sau đó thử `/bin/sh` và `/bin/busybox sh`. Với rootfs thiếu shell, init thử `/sbin/init` rồi `/init`. `CMD` chỉ định chương trình và đối số, dùng `/bin/sh -c` cho câu lệnh có toán tử. Trình nạp theo `PT_INTERP` trong ELF và giải liên kết trong rootfs, kể cả `/bin → usr/bin`, symlink tuyệt đối và đường dẫn `#!`.

### Dùng lại dữ liệu giữa các lần chạy

Mỗi lần boot từ thư mục, archive hoặc ảnh ở đường dẫn khác, bản làm việc `BOOT_DIR/rootfs.ext4` được tạo lại. Để ghi trực tiếp lên cùng một ảnh, tạo ảnh một lần rồi đặt `ROOTFS` trùng với đích này. Nên đặt volume cần giữ bên ngoài `build/` để có thể chạy `make clean`.

```sh
tools/mkrootfs.sh alpine.tar.gz state/rootfs.ext4
make boot BOOT_DIR=state ROOTFS=state/rootfs.ext4 \
    CMD="/bin/sh -c 'echo persistent >/root/record && sync'"
make boot BOOT_DIR=state ROOTFS=state/rootfs.ext4 CMD='/bin/cat /root/record'
e2fsck -fn state/rootfs.ext4
```

Đĩa dữ liệu dùng [virtio-blk hoặc ATA PIO thứ cấp](arch/x86_64/virtio.c), [lwext4](third_party/lwext4/) với cache 64 mục và flush khi `fsync`, `sync` hay PID 1 thoát. Khi dùng ảnh thử nội bộ có đĩa dữ liệu thứ hai, volume xuất hiện ở `/vol`. Khi boot rootfs ngoài, volume là `/`. Các nút `devtmpfs`, `procfs`, `sysfs` và `tmpfs` được SF cung cấp trong `/dev`, `/proc`, `/sys` và `/tmp`. Ghi vào `/tmp` chỉ tồn tại trong RAM.

### Mạng và chẩn đoán syscall

Trên x86-64, `make boot`, `make sfos`, `./run.sh sfos` và `./run.sh exe` dùng mạng user-mode của QEMU. Chọn card bằng `SF_NIC=virtio` (mặc định), `SF_NIC=e1000` (Intel 82540EM) hoặc `SF_NIC=rtl8139` (Realtek RTL8139). Ví dụ, `SF_NIC=e1000 SF_FORWARD=8765:8765 ./run.sh sfos` dùng card Intel và chuyển tiếp cổng cho WinMNG. ARM64 dùng VirtIO MMIO.

SF dùng một card `sf0`. Khi có nhiều card, kernel ưu tiên VirtIO, tiếp theo là Intel rồi Realtek. [Mã mạng](kernel/net.c) dùng [lwIP 2.2.1](third_party/lwip/) cho Ethernet, ARP, IPv4, ICMP, UDP, TCP, DHCP và DNS. DHCP cấp `10.0.2.15`, gateway `10.0.2.2` và DNS `10.0.2.3` trong cấu hình thử. SF cập nhật `/etc/resolv.conf` từ DHCP. Khi không có phản hồi DHCP, kernel tiếp tục khởi động sau tối đa ba giây và thử lại ở chế độ nền.

Trên Alpine, chạy `busybox ifconfig -a` và `busybox route -n` để xem `lo`, `sf0`, MAC, MTU, lưu lượng và bảng định tuyến IPv4. Linux đọc các thông tin này qua `ioctl`, `/proc/net/dev` và `/proc/net/route`. Khi không có card, chỉ còn `lo`. [NETLINK_ROUTE](kernel/rtnetlink.c) hỗ trợ truy vấn liên kết, địa chỉ và tuyến IPv4 ở chế độ chỉ đọc. Trên Windows, `GetAdaptersAddresses` và `GetIfTable2` trả về thông tin của `sf0`.

Linux và Winsock hỗ trợ `FIONBIO`, `FIONREAD` và gửi nhận một gói UDP qua nhiều vùng đệm. Với datagram, `FIONREAD` trên Linux trả về độ dài gói đầu tiên, còn Winsock trả về tổng số byte đang chờ. `WSASend`, `WSASendTo`, `WSARecv` và `WSARecvFrom` hỗ trợ thao tác đồng bộ. Socket `AF_UNIX` trên Linux hỗ trợ stream, datagram, tên dạng đường dẫn hoặc tên trừu tượng và truyền descriptor qua `SCM_RIGHTS`. Xem thêm [giới hạn kích thước gói và hàng đợi](docs/network.md#socket-io).

Linux và Winsock dùng chung ngăn xếp IPv4, kể cả raw socket với số giao thức từ 1 đến 254. `SF_DNS` chọn DNS, `SF_FORWARD` chuyển tiếp một cổng TCP qua loopback cho `./run.sh sfos` và `./run.sh exe`. Khi rootfs thiếu chứng chỉ CA, SF dùng các CA Mozilla được bản phân phối trên máy biên dịch chọn. Đặt `SF_CA_BUNDLE` khi đóng gói để dùng tệp PEM riêng hoặc đặt chuỗi trống để tắt gói dự phòng. `make test-tls` kiểm tra HTTPS, sai tên máy chủ, CA không tin cậy và ưu tiên CA của guest.

`SF_POLICY=policy.json ./run.sh sfos` áp dụng [quy tắc theo đường dẫn thực thi](docs/policy.md) cho cả ELF và PE. Chế độ `audit` ghi log, `enforce` chặn thao tác bị cấm. Tiến trình con kế thừa hạn chế. Chính sách SF chỉ bao phủ các thao tác đã liệt kê trong tài liệu.

`make test-nics` chạy lần lượt cả ba card trên Linux và Windows. Để kiểm tra riêng một card, dùng `make test-net SF_NIC=e1000` hoặc `make test-winsock SF_NIC=rtl8139`. [Bộ thử Linux](tests/network.c) kiểm tra socket, `poll`, `select`, `epoll`, sau đó Alpine chạy `nslookup`, `ping` và `wget`. Linux đối chiếu SHA-256 của tệp tải về. [Bộ thử Winsock](tests/winsock.c) kiểm tra tên card, MAC, số byte vào và ra, raw IPv4 trên loopback và khởi động lại TCP. Cả hai kiểm tra dữ liệu HTTP 256 KiB qua nhiều vòng bộ đệm nhận. [Máy chủ DNS và HTTP](tools/nettest.py) dùng cổng tạm trên loopback của host.

Đặt `OPTIONS=sf.strace=1` để in từng syscall trả `ENOSYS` kèm PID. Khi PID 1 thoát, SF tổng hợp các số syscall từ 0 đến 511 theo tần suất giảm dần. Ví dụ [Debian](docs/qemu-debian.log) có `[strace] ENOSYS nr=334 count=5`. Đây là `rseq`, glibc có thể chạy tiếp khi thiếu syscall này.

## Chạy native bằng `sfrun`

Trên Linux x86-64, chạy với tài khoản thường. Ví dụ sau dùng cùng archive và ảnh vừa tạo. Trong phiên `/bin/sh`, gõ `pwd`, `id -u`, `echo ok >/share/written` rồi `exit`. [Log chạy các ví dụ với UID 65534](docs/examples.log) ghi lại cả hai lần QEMU khởi động và lần `sfrun` đọc lại `record`.

```sh
make -j8 sfrun
mkdir -p share
./sfrun -r alpine.tar.gz -b "$PWD/share:/share" -w /root -0 -- /bin/sh
./sfrun --backend ptrace -r alpine.tar.gz -- /bin/sh -c 'uname -a && apk --version'
./sfrun --backend sigsys --image state/rootfs.ext4 -w /root -- /bin/cat record
```

- `-r` nhận thư mục, tar hoặc ảnh ext. Tệp trong thư mục được sửa tại chỗ. Tar được giải nén vào thư mục tạm cho mỗi phiên. Dùng `-b host:guest` nhiều lần để chia sẻ đường dẫn. Đích guest là đường dẫn tuyệt đối. Mặc định có `/dev`, `/proc`, `/sys`, `/tmp` và `/etc/resolv.conf` từ host nếu tồn tại.
- `-w` đặt thư mục làm việc, mặc định `/`. `-0` mô phỏng UID/GID 0 cho guest. Tệp tạo trên bind vẫn thuộc người dùng thật. `uname` và kết nối mạng dùng kernel Linux của host. `sfrun` là lớp tương thích đường dẫn và syscall, không tạo môi trường cách ly bảo mật.
- `--image` mở ảnh bằng [bộ điều hợp lwext4](host/image.c), không cần mount hay loop device. `sfrun` khóa ảnh, tạo cây tệp riêng dưới `TMPDIR` hoặc `/tmp`, đợi các tiến trình con kết thúc rồi ghi các block thay đổi và `fsync`. Cần đủ chỗ cho cây đã giải nén. Nếu ghi lại lỗi, chương trình trả mã 125 và in đường dẫn chứa dữ liệu cần khôi phục.
- [Backend ptrace](host/ptrace.c) mặc định dùng `SECCOMP_RET_TRACE` và theo dõi fork, vfork, clone, exec. [Backend SIGSYS](host/sigsys.c) dùng `SECCOMP_RET_TRAP`, stack tín hiệu riêng và [trampoline syscall](host/x86_64.S). Cả hai dùng chung [trình nạp ELF và ld.so](host/loader.c), [bộ dịch đường dẫn](host/path.c) và [bảng syscall amd64](host/syscalls_amd64.c). Guest chạy trực tiếp trên CPU. ELF ngoại kiến trúc bị từ chối với mã 126.

## Dùng chương trình riêng làm PID 1

`make app` thay `/init` trong bản đóng gói riêng, tạo `build/app.cpio` và `build/app.img`, rồi khởi động ảnh đó. Có thể thay chương trình mà không phải liên kết lại kernel. Tệp được nhận dạng theo header nên tên `/init` dùng được cho cả `.exe`. Môi trường ban đầu có `argv[0] = "/init"`, `argc = 1` và `PATH=/bin`. Các chương trình thử trong `/bin` được bỏ khỏi ảnh ứng dụng.

Biên dịch cùng [mã nguồn C](examples/hello.c) cho hai ABI và chạy từng bản bằng các lệnh sau.

```sh
make -j8
musl-gcc -Os examples/hello.c -o build/hello
x86_64-w64-mingw32-gcc -Os examples/hello.c -o build/hello.exe
make app APP=build/hello
make app APP=build/hello.exe
```

Hai bản lần lượt in `Hello from a Linux main() on SF` và `Hello from a MinGW main() on SF`. Trên máy có bản GNU `uname` ở `/usr/bin/gnuuname`, lệnh `make app APP=/usr/bin/gnuuname` đã nạp trực tiếp tệp này qua glibc, in `Linux` và thoát với trạng thái 0.

Các ví dụ dưới đây dùng ứng dụng có sẵn sau khi biên dịch.

```sh
make app APP=build/root/bin/client.exe DLLS=build/root/bin/plugin.dll
make app APP=build/root/bin/native.exe
make app-screenshot APP=build/root/bin/window.exe
make app-gui APP=build/root/bin/window.exe
```

- `DLLS="path/a.dll path/b.dll"` đặt các DLL cạnh `/init`. Trình nạp tìm trong `/Windows/System32` cho AMD64 hoặc `/Windows/SysWOW64` cho i386 trước, sau đó tìm trong thư mục chứa tệp thực thi. Mỗi DLL cần có tên riêng, kể cả khi bỏ qua hoa thường.
- `make app-image APP=...` chỉ tạo ảnh đĩa. Mỗi lần chạy một đích `app*` sẽ tạo lại `build/app.img`.
- `make app-screenshot` chụp framebuffer sau khi PID 1 thoát thành công và ghi `build/app-window.png` cùng `build/app-capture.log`. Có thể xem [ảnh WinMain chạy riêng](docs/winmain.png) và [log khởi động](docs/winmain.log).

## Chạy PE từ terminal Linux

Tại Bash trong máy ảo, `winrun` tìm chương trình Windows và trả về mã thoát của nó. `cmd.exe` mở Command Prompt. Bạn có thể bỏ đuôi `.exe` khi dùng hai lệnh này. Trình nạp kiểm tra đầu tệp và trả về lỗi Windows 193 cho ELF, kể cả khi đổi tên thành `.exe`, và DLL. Khi không chỉ định thư mục, thứ tự tìm là thư mục ứng dụng, thư mục hiện tại, System32, Windows và `PATH` của Windows.

```sh
winrun cmd /c ver
cmd.exe /c 'set Greeting=hello world && echo %Greeting%'
winrun tasklist
winrun reg add 'HKCU\Software\SF' /v Theme /d Blue
winrun reg query 'HKCU\Software\SF'
winrun calc '6*7'
xstart terminal --cmd
```

Trong Command Prompt, gõ `help` để xem lệnh có sẵn. `/c` chạy lệnh rồi thoát, `/k` tiếp tục phiên tương tác, `/q` ẩn dấu nhắc. Có thể dùng `%NAME%`, `%CD%`, `%ERRORLEVEL%`, `&`, `&&` và `||`. Dùng Bash cho đường ống và chuyển hướng tệp.

| Nhóm | Tiện ích |
| --- | --- |
| Hệ thống và dịch vụ | `taskmgr`, `tasklist`, `systeminfo`, `hostname`, `whoami`, `sc` |
| Registry và mạng | `regedit`, `reg`, `ipconfig`, `getmac` |
| Tệp và văn bản | `explorer`, `tree`, `more`, `find`, `findstr`, `fc`, `attrib`, `xcopy`, `where`, `notepad` |
| Khác | `timeout`, `calc` |

Các tiện ích hỗ trợ một phần tùy chọn Windows. `findstr` tìm chuỗi cố định, `more` in nội dung, `xcopy` chép một tệp và `calc` tính một phép toán với hai số nguyên. Registry tồn tại đến lúc khởi động lại. Trong desktop, `taskmgr`, `regedit`, `explorer` và `calc` không có tham số sẽ mở cửa sổ Win32. `notepad.exe FILE` mở trình soạn thảo Notes trong desktop hoặc in nội dung trên console.

[Runtime i386](runtime/i386/) gồm `ntdll`, `kernel32` và `msvcrt` cho một số ứng dụng console 32-bit. Dùng `python3 tools/winapi.py build/root/Windows/SysWOW64 --check ./example32.exe` để đối chiếu hàm import. `make test-wincli` kiểm tra relocation HIGHLOW, đối số và tệp Unicode, callback TLS, luồng tạm dừng và tiến trình con 64-bit.

Trên máy chủ, `./run.sh exe file.exe [đối số…]` khởi động SF Kernel trong QEMU/TCG và nạp trực tiếp PE32+ AMD64 hoặc PE32 i386 ở Ring 3 bằng runtime của SF. Trên Debian hoặc Ubuntu, gói phát hành cần `qemu-system-x86`, `python3`, `e2fsprogs` và `dosfstools`. Khi dùng mã nguồn, chạy `make -j8 build/sfos/boot.img` trước.

Lệnh đầu chạy chương trình mẫu có sẵn trong gói và in `Hello from a MinGW main() on SF`. Các lệnh tiếp theo dùng tệp của bạn trên máy chủ. Với `jq.exe` x64, lệnh thứ hai in `42`.

```sh
./run.sh exe build/root/bin/hello.exe
printf '[20,22]' | ./run.sh exe ./jq.exe add
WIN_APPS='./plugin.dll' ./run.sh exe ./client.exe
WIN_APPS='./jq.exe ./sqlite3.exe' ./run.sh sfos ../sfos-v1.1.0-amd64.ext4.gz
```

Launcher phân biệt stdout và stderr, giữ cả byte NUL và trả 8 bit thấp của mã thoát cho shell Linux. Khi stdin là pipe hoặc tệp, launcher đọc đến EOF trước khi khởi động. Dữ liệu này, ứng dụng và runtime phải vừa trong initramfs 64 MiB.

| Đường dẫn Windows | Trong SF | Nội dung |
| --- | --- | --- |
| `Z:/root` | `/root` | Dữ liệu của người dùng trong máy ảo |
| `C:/` | `/Windows` | Thư mục Windows trên volume ghi được |
| `C:/Windows/System32` và `C:/System32` | `/Windows/System32` | Các module runtime do SF biên dịch |
| `C:/Windows/SysWOW64` và `C:/SysWOW64` | `/Windows/SysWOW64` | Runtime i386 |
| `C:/Users/root` | `/root` | Hồ sơ của root, gồm `AppData` và `.winmng` |
| `C:/Program Files` và `C:/ProgramData` | `/Windows/Program Files` và `/Windows/ProgramData` | Chương trình và dữ liệu dùng chung |
| `C:/Apps` | `/Windows/Apps` | EXE đang chạy và các tệp trong `WIN_APPS` |

`WIN_APPS` nhận danh sách EXE, DLL hoặc SYS để đưa vào đĩa khởi động của `./run.sh exe`, `./run.sh sfos` hoặc `make sfos`. Shell SFOS có `/Windows/Apps` trong `PATH`. Có thể chạy `jq.exe`, `C:/Apps/jq.exe` hoặc chép tệp vào `/root` rồi gọi `Z:/root/jq.exe`. Dữ liệu ghi trên volume SFOS nằm trong `state/sfos/rootfs.ext4`. Khi chưa có volume này, launcher dùng `SFOS_FS` hoặc `../sfos/build/sfos.ext4` nếu có. Nếu cả hai đều vắng mặt, `./run.sh exe` tự tạo `state/sfos/exe.ext4` riêng. Dùng `SFOS_DIR` để chọn thư mục lưu volume.

### Thử runtime Windows

`CreateToolhelp32Snapshot` ghi lại danh sách tiến trình và luồng tại thời điểm gọi. Mỗi danh sách có vị trí duyệt riêng. Với tiến trình khác, `OpenProcess` hỗ trợ quyền truy vấn và chờ kết thúc. Chương trình có thể đọc đường dẫn tệp thực thi, thời gian CPU, bộ nhớ, số handle, thống kê I/O và thông tin tài khoản `SF\root`. Thao tác chờ cần quyền `SYNCHRONIZE`. [Bài thử MinGW](tests/win11.c) kiểm tra cả ELF lẫn PE và xác nhận `DuplicateHandle` không cấp thêm quyền cho handle truy vấn.

Gói v0.5.0 có sẵn hai chương trình kiểm tra ABI cùng DLL và driver mẫu. Các lệnh sau dùng thư mục riêng để lưu tệp thử. Khi dựng từ mã nguồn, cần chạy thêm `make -j8 build/win/win10.exe build/win/win11.exe build/win/sfdevice.sys build/root/bin/plugin.dll`.

```sh
SFOS_DIR=state/wintest WIN_APPS=build/root/bin/plugin.dll ./run.sh exe build/win/win10.exe
SFOS_DIR=state/wintest WIN_APPS='build/win/win10.exe build/win/sfdevice.sys' ./run.sh exe build/win/win11.exe
```

`make -s -j8 test-windows` cần ảnh SFOS, tải ứng dụng vào `SF_CACHE` và kiểm tra SHA256 theo [danh sách nguồn](tools/windows_test.py). Sáu chương trình Windows x64 nguyên bản đã chạy gồm `jq.exe` 1.8.2, `lz4.exe` 1.11.1, `zstd.exe` 1.6.0 cùng `sqlite3.exe`, `sqldiff.exe` và `sqlite3_rsync.exe` 3.55.0. [Log](docs/windows.log) ghi kết quả lọc JSON, so khớp SHA256 sau nén và giải nén, đồng bộ cơ sở dữ liệu và `PRAGMA integrity_check` sau khi boot lại. Bài thử còn nén luồng có 10 MiB byte NUL bằng `zstd.exe`, giải nén bằng `zstd` trên Linux rồi đối chiếu từng byte.

![Console SFOS chạy các chương trình Windows trong QEMU](docs/windows.png)

### Thao tác với tệp Windows

Khi hai tiến trình Windows mở cùng một tệp, `CreateFileA/W` kiểm tra quyền đọc, ghi và xoá của mỗi bên với chế độ chia sẻ của bên kia, kể cả khi dùng hai liên kết cứng. Mở chỉ để xem thuộc tính không chặn lượt mở khác. `DuplicateHandle` có thể giảm quyền của bản sao nhưng vẫn giữ chế độ chia sẻ ban đầu. Khi chuyển hướng các luồng chuẩn qua `STARTUPINFO`, mỗi luồng giữ quyền riêng, kể cả quyền chỉ ghi nối vào cuối tệp.

`CopyFileExA/W` báo tiến độ theo từng khối 64 KiB. `PROGRESS_STOP` giữ phần đã chép, `PROGRESS_CANCEL` xoá phần đó và `PROGRESS_QUIET` tắt thông báo tiếp theo. `NtQueryDirectoryFile` trả về từng nhóm tên UTF-16. Các handle nhân bản dùng chung vị trí duyệt. Mở lại thư mục tạo lượt duyệt riêng. [Bài thử Windows](tests/winfiles.c) còn kiểm tra mở đường dẫn tương đối sau khi đổi tên thư mục cha và xoá liên kết tượng trưng mà vẫn giữ nguyên đích.

Thông thường, SF đánh dấu tệp chờ xoá cho tới khi đóng hết các lượt mở qua tên đó. Với `FILE_DISPOSITION_FLAG_POSIX_SEMANTICS`, tên biến mất khi đóng handle yêu cầu xoá và mọi bản sao của nó. Các handle khác vẫn đọc, ghi và đổi kích thước được. `make test-storage` kiểm tra 18 điểm trên ext2, ext3 và ext4, gồm ghi qua tên đã xoá khi còn liên kết cứng và tạo tệp mới cùng tên. Khi mất liên kết cuối, SF giữ nội dung tệp còn mở trong RAM, tối đa 128 MiB tuỳ bộ nhớ còn trống.

`GetFinalPathNameByHandleA/W` thường trả về đường dẫn có tiền tố `\\?\`. Riêng với `winmng.exe` và cờ mặc định, SF trả về dạng `C:\…` để WinMNG nhận đúng ổ đĩa khi xem **Properties** và tính chỗ trống trước khi nén.

### Bộ nhớ chia sẻ trên Windows

`CreateFileMappingA/W` tạo [section](kernel/section.c) từ tệp hoặc từ vùng RAM ban đầu chứa toàn byte 0 (`INVALID_HANDLE_VALUE`). Tiến trình khác có thể dùng `OpenFileMappingA/W` để mở theo tên hoặc dùng handle kế thừa hay nhân bản. Tên phân biệt hoa thường. Tên không có tiền tố và tên có `Local\` thuộc phiên terminal hiện tại. `Global\` dùng chung giữa các phiên. Khi đóng handle cuối cùng, tên được giải phóng. Các vùng đã ánh xạ vẫn dùng được cho tới khi bỏ ánh xạ hoặc tiến trình thoát.

Hai tiến trình tạo ánh xạ riêng cho cùng một tệp vẫn dùng chung trang, kể cả khi mở qua hai liên kết cứng. `ReadFile` và `WriteFile` cũng thấy dữ liệu này. Với `FILE_MAP_COPY`, lần ghi đầu tiên vào mỗi trang tạo bản sao riêng, kể cả khi dùng trang đó làm bộ đệm nhận của `ReadFile`. SF ghi các trang chia sẻ đã thay đổi về tệp khi gọi `FlushViewOfFile`, bỏ ánh xạ có quyền ghi hoặc thoát tiến trình. Để đồng bộ xuống đĩa, gọi thêm `FlushFileBuffers` trên handle tệp sau `FlushViewOfFile`.

Bạn có thể đổi tên tệp đang ánh xạ hoặc thư mục chứa tệp. Khi còn handle hoặc vùng ánh xạ, SF chặn việc xóa, thay thế hoặc cắt tệp ngắn hơn section lớn nhất còn dùng. Khi tăng kích thước tệp, SF điền byte 0 vào phần mới.

`make test-windows` đọc lại dữ liệu sau khi khởi động lại. `make test-policy` kiểm tra quyền [ghi đĩa](docs/policy.md) khi mở theo tên và khi kế thừa handle.

## Từ BIOS đến user space

1. [Boot sector](arch/x86_64/boot.S) dài 512 byte. BIOS nạp nó ở `0x7c00`. Bootloader đọc kernel từ LBA 1, lấy bản đồ RAM E820, thiết lập video VBE và chuyển sang protected mode.
2. [Mã khởi động](arch/x86_64/entry.S) tạo bảng trang, bật long mode, NX và `syscall`, đặt stack rồi gọi [`kernel_main`](kernel/main.c). Kernel thiết lập GDT, TSS, IDT, PIC và PIT 100 Hz.
3. [Bộ nhớ](kernel/memory.c) quản lý trang vật lý 4 KiB bằng bitmap và bộ đếm tham chiếu. Heap tách và gộp các khối nhỏ trong một trang, thu hồi nguyên khối với cấp phát nhiều trang. `fork` sao chép các trang người dùng. `munmap` thu hồi cả bảng trang rỗng.
4. [VFS](kernel/vfs.c) mở hai phân vùng qua IDE, đọc `/boot/initramfs.cpio` từ ext2 và giải nén định dạng `newc`. Ảnh nội bộ chứa `/init` cùng các thư viện. Với rootfs ngoài, archive chứa `.sfroot` mang lệnh và tùy chọn boot, runtime Windows và các ứng dụng được chọn. Hệ thống tệp Linux nằm trên volume ext riêng.
5. [`run_init`](kernel/task.c) mở ba descriptor console, nạp chương trình PID 1 và dùng `iretq` để vào Ring 3. Bộ lập lịch round-robin lưu và phục hồi thanh ghi, trạng thái FPU/SSE, FS, GS và bảng trang. Các tác vụ có thể chờ bằng futex, mutex, bộ đếm thời gian hoặc chờ tác vụ khác kết thúc.

| Vị trí trên ảnh | Nội dung | Truy cập trong máy ảo |
| --- | --- | --- |
| LBA 0 và vùng trước phân vùng đầu | MBR, `build/kernel.bin` và vùng đệm | BIOS đọc lúc khởi động |
| LBA 2048, tối thiểu 8 MiB | ext2, block 4096 byte, chứa initramfs và các tệp thử | `/disk`, chỉ đọc |
| Ngay sau ext2, 40 MiB | FAT32, tệp `CHAIN.TXT` nằm ở hai cụm 3 và 5 | `/fat`, chỉ đọc |

`build/kernel.elf` giữ symbol và thông tin gỡ lỗi. `build/kernel.bin` là phần mã nhị phân mà bootloader nạp. [Công cụ đóng gói](tools/disk.py) tạo cả hai hệ thống tệp trực tiếp trong tệp ảnh, không cần mount trên máy biên dịch.

## Hai ABI trên cùng kernel

**Linux.** [Trình nạp ELF](kernel/exec.c) hỗ trợ `ET_EXEC`, PIE, `PT_LOAD`, `PT_INTERP`, `argv`, `envp` và `auxv`. Với ảnh nội bộ, Makefile chép trình liên kết động musl, trình liên kết động glibc và `libc.so.6` từ máy biên dịch. Có thể đặt `MUSL_LOADER`, `GLIBC_LOADER` và `GLIBC` nếu các tệp nằm ở vị trí khác. Rootfs ngoài dùng loader và thư viện của chính nó. [Bộ xử lý syscall Linux](kernel/linux.c) thực hiện một phần ABI x86-64 cho tệp, bộ nhớ, tiến trình, luồng, tín hiệu, thời gian và mạng.

**Windows.** [Trình nạp PE](kernel/pe.c) ánh xạ các section, áp dụng relocation `DIR64` hoặc `HIGHLOW`, điền IAT theo tên hoặc ordinal và tạo PEB, TEB cùng thông tin TLS. `ntdll.dll` chạy callback TLS và `DllMain` ở Ring 3. Các DLL gọi [phân hệ NT](kernel/nt.c) theo [bảng số dịch vụ của SF](include/nt_services.h). Kernel quản lý handle, tệp, bộ nhớ ảo, tiến trình, luồng, đối tượng đồng bộ, Registry và trạng thái cửa sổ.

`make winapi` thống kê các module và hàm xuất từ [runtime SF](runtime/). `shell32.dll` dùng [mã `CommandLineToArgvW` của Wine 11.0](third_party/wine/). [Bộ thử Windows 10](tests/win10.c) dùng MSVCRT và [bộ thử Windows 11](tests/win11.c) dùng UCRT. Chúng kiểm tra `LoadLibrary`, TLS, `CreateProcessW`, handle kế thừa, sự kiện, mutex và semaphore có tên. Các view của cùng một section dùng chung trang vật lý qua handle kế thừa hoặc nhân bản. `FlushViewOfFile` ghi các trang được chọn về tệp. [Driver phần mềm thử nghiệm](tests/sfdevice.c) chạy `DriverEntry` và xử lý IOCTL đồng bộ ở Ring 3 trong tiến trình nạp driver.

![Ảnh VGA sau khi native.exe gọi MessageBoxA](docs/window.png)

### Console Windows trong Bash

`CONIN$` và `CONOUT$` mở thiết bị của phiên hiện tại, kể cả khi Bash đã chuyển đầu ra chuẩn vào tệp. `ReadConsoleW` và `WriteConsoleW` chuyển đổi giữa UTF-16 và UTF-8. `GetConsoleScreenBufferInfo` trả về kích thước mới sau khi phóng to hoặc khôi phục cửa sổ. Khi nhân bản hoặc kế thừa handle, SF giữ hướng nhập, xuất và quyền của từng handle.

`AttachConsole`, `FreeConsole` và `GetConsoleProcessList` hỗ trợ nối, ngắt và liệt kê tiến trình trên console. Chỉ có thể nối trong cùng phiên terminal và VT đã khởi tạo tiến trình; đường dẫn thô `Z:\dev\pts\N`, `/dev/console` hoặc VT khác cũng không vượt qua giới hạn này. Handle chuẩn tường minh khác `NULL` được giữ nguyên; các luồng còn thiếu sẽ được nối vào console. Tiến trình detached và dịch vụ SCM không thể nối vào phiên không liên quan hoặc mở console vật lý qua đường vòng.

`CreateProcessW` nhận `DETACHED_PROCESS` và `CREATE_NO_WINDOW` để chạy tiến trình con tách khỏi console của cha. `STARTF_USESTDHANDLES` cho phép truyền tệp hoặc pipe. `GetStdHandle` trả về `NULL` cho luồng bị bỏ trống. [Bài thử PE](tests/windows.c) kiểm tra lỗi nối console, danh sách tiến trình, quyền truy cập PTY hiện tại, từ chối PTY và VT khác, pipe qua Ctrl+C. Bash cũng chờ toàn bộ tiến trình nếu luồng chính thoát sớm.

## Chạy lại bộ kiểm thử

`./test-qemu.sh` chạy ba nhóm `core`, `arm64` và `sfos`. Chọn một nhóm bằng `./test-qemu.sh core`, `./test-qemu.sh arm64` hoặc `./test-qemu.sh sfos`. Cài thêm `gcc-aarch64-linux-gnu libc6-dev-arm64-cross binutils-aarch64-linux-gnu qemu-system-arm` cho ARM64. Khi thiếu `SFOS_FS` và `../sfos/build/sfos.ext4`, script tải SFOS 1.1 và kiểm tra SHA-256. Đặt `WINMNG=/đường/dẫn/winmng.exe` để kiểm tra thêm tệp riêng trên máy cá nhân. Log nằm trong `build/qemu-*.log`. [GitHub Actions](.github/workflows/qemu.yml) chạy từng nhóm và lưu ảnh chụp cùng log trong 14 ngày.

Để kiểm tra thêm sáu rootfs và hai backend native, chạy các lệnh sau.

```sh
make clean
make -s -j8 test
make -s -j8 screenshot app-screenshot APP=build/root/bin/window.exe
```

[Công cụ chuẩn bị rootfs](tools/distros.py) dùng BusyBox tĩnh trên máy hoặc tải gói `busybox-static` bằng APT. Lần đầu, công cụ tải năm archive còn lại, kiểm tra SHA256 và tạo ảnh ext4 cho QEMU. Nếu thiếu nguồn hoặc sai checksum, ma trận báo lỗi. Cache mặc định ở `~/.cache/sf-kernel`, có thể đổi bằng `SF_CACHE`. Lần đo này cache dùng khoảng 1,3 GiB. Cần thêm chỗ trống cho `build/`, các bản sao và cây giải nén tạm. Để kiểm tra lại bước tạo ảnh, dùng cache mới chỉ chứa nguồn hoặc đặt `SF_CACHE` đến thư mục trống có quyền ghi.

### Kiểm tra thêm với Docker export

Khi đã có tar phẳng của container Alpine, chạy `make test-docker-export DOCKER_EXPORT=/đường/dẫn/export.tar` hoặc truyền cùng biến cho `make test`. Có thể tạo tar trên máy có Docker từ `alpine.tar.gz` ở trên.

```sh
docker import alpine.tar.gz sf-alpine:local
docker create --network=none --name sf-root sf-alpine:local /bin/sh
docker export -o export.tar sf-root
sha256sum export.tar
make -s -j8 test DOCKER_EXPORT="$PWD/export.tar"
```

[Docker Engine 27.5.1](docs/docker-source.log) tạo archive đã thử trong máy ảo Linux Alpine. [Log nhập và chạy](docs/docker-export.log) ghi lại cùng SHA256, kiểm tra `/.dockerenv`, đầu ra của bốn lệnh và `e2fsck -fn`. Máy chạy bộ thử chỉ cần tệp đã xuất. Với `docker save` hoặc OCI, cần lấy cây rootfs đã ghép các layer trước. Riêng mẫu Fedora 43 trong ma trận có một layer và được công cụ chuẩn bị tự tách.

### Bằng chứng kiểm thử của bản v0.5.0

[Lần chạy từ mã nguồn sạch](docs/test.log) với `DOCKER_EXPORT` trỏ tới bản xuất Alpine đạt **178/178 điểm**, gồm 175 điểm mặc định và 3 điểm Docker export. Ma trận đạt 72/72 trên BusyBox, Alpine, Debian, Ubuntu, Arch và Fedora. Hai backend native đều chạy với UID 65534.

| Bộ thử | Số điểm kiểm tra | Bằng chứng |
| --- | ---: | --- |
| Kernel, ELF, PE, bộ nhớ, luồng và tín hiệu | 37 | [Log v0.5.0](docs/test.log), [VGA](docs/capture.log) |
| `test-shell` và `shell-screenshot` | 16 + 2 | [Serial qua PTY](docs/shell.log), [PS/2 và VGA](docs/shell-capture.log) |
| `test-storage` | 15 | [ext2/ATA, ext3 và ext4/virtio qua hai lần boot](docs/storage.log) |
| `test-formats` | 6 | [Thư mục, tar, gzip, xz, zstd, raw](docs/formats.log) |
| `test-distros`, `test-ptrace`, `test-sigsys` | 24 × 3 | [Sáu rootfs, bốn lệnh trên mỗi cách chạy](docs/distros.md) |
| `test-net` | 8 | [Socket, DHCP, DNS, ping, HTTP](docs/network.log) |
| `test-native` | 16 | [UID, bind, tiến trình con, mạng host, ảnh ext4](docs/native.log) |
| `test-interop` | 3 | [Một ảnh Alpine lần lượt qua ptrace, QEMU và SIGSYS](docs/interop.log) |
| `test-docker-export` khi đặt `DOCKER_EXPORT` | 3 | [Cùng một bản xuất trên ba cách chạy](docs/docker-export.log) |

### Kiểm thử trên nhánh main

`make test-windows` kiểm tra hai lần khởi động SFOS, các ứng dụng Windows nguyên bản, runtime, driver thử nghiệm và `./run.sh exe`. Tiến trình con ghi đầu tệp qua vùng nhớ dùng chung. Tiến trình cha ghi 7 byte cuối sau khi đóng các handle. Bài thử đọc lại cả hai phần trên ext4 ngay sau khi khởi động lại, trước khi chạy lại chương trình tạo tệp. Xem [log Windows](docs/windows.log), [ảnh console](docs/windows.png) và [log APT](docs/apt.log) để đối chiếu các lượt kiểm tra riêng.

`./run.sh test` kiểm tra [41 mốc trên cổng serial](docs/serial.log) và mã thoát. PID 1 dùng musl tĩnh gọi `fork` và `execve` để chạy lần lượt các chương trình ELF và PE. Chương trình Windows cuối cùng ghi `win32` vào `\Device\HarddiskVolume1\Tmp\shared.txt`. PID 1 đọc lại đúng 5 byte từ `/tmp/shared.txt` trước khi báo thành công.

Cả x86-64 và ARM64 hỗ trợ tối đa 16 cặp PTY qua `/dev/ptmx` và `/dev/pts`. [Bài thử chung](tests/pty.h) kiểm tra hàng đợi riêng, chế độ nhập theo dòng và nhập thô, đổi kích thước, Ctrl+C và đóng kết nối.

- [PID 1 Linux](tests/init.c) và [ứng dụng Windows](tests/windows.c) đọc thanh ghi `CS` để kiểm tra đặc quyền Ring 3. PID 1 cũng kiểm tra mã thoát của từng tiến trình con.
- Dòng `vector=14 ... error=0x7` xuất hiện vì một tiến trình con cố ý ghi vào trang chỉ đọc. Tiến trình cha kiểm tra `SIGSEGV` rồi tiếp tục. Bộ thử còn đối chiếu số trang trống sau khi bỏ ánh xạ 5 MiB, sau hai lần `execve` với tệp bị cắt ngắn và sau 32 chu kỳ `fork`/`exit`/`wait`.
- [Bản PIE dùng musl](tests/dynamic.c) tạo và chờ một pthread, tranh chấp mutex và kiểm tra TLS riêng. Bộ thử tín hiệu kiểm tra `SA_SIGINFO`, `ucontext_t`, mặt nạ tín hiệu và `rt_sigreturn`.
- [Bài thử tiến trình con](tests/child_signal.h) trên x86-64 và ARM64 kiểm tra hai trường hợp `SIGCHLD` đến trước hoặc trong lúc shell chờ bằng `sigsuspend`. Shell phải đọc được mã thoát qua `waitpid` và khôi phục đúng mặt nạ tín hiệu sau khi xử lý.
- [client.exe](tests/client.c) nhập hàm của [plugin.dll](tests/plugin.def) chỉ theo ordinal 7. [DLL thử nghiệm](tests/plugin.c) xác nhận callback TLS chạy trước `DllMain`, dữ liệu của hai luồng độc lập và cả luồng lẫn tiến trình đều nhận thông báo khi thoát.
- [window.exe](examples/window.c) dùng `WinMain` với `-mwindows`. Nó nhận `exec` khi được PID 1 Linux gọi và chuỗi rỗng khi tự làm PID 1. `native.exe` kiểm tra đường dẫn khác hoa thường, Registry, chờ mutex, bảo vệ bộ nhớ, `WM_CREATE`, `WM_PAINT`, `DrawTextA`, `WM_DESTROY` và `MessageBoxA`.

## Giới hạn hiện tại

- Đã kiểm chứng trên QEMU PC x86-64 với BIOS, IDE, virtio PCI kiểu legacy, console 640×480 và desktop đến 1920×1080, cùng QEMU `virt` ARM64 với console serial. Desktop native mặc định là 1024×768 và hỗ trợ tỷ lệ 100–200% theo bước 25 điểm phần trăm, với vùng làm việc tối thiểu 800×540. Cả hai kiến trúc dùng một CPU. Kernel có 64 vị trí cho tiến trình và luồng, 64 descriptor hoặc handle mỗi bảng, stack người dùng 512 KiB và bộ nhớ đệm 2.048 nút VFS. Trên x86-64, bộ cấp phát trang quản lý tối đa 3 GiB RAM. Đường dẫn tối đa 191 byte. ELF và PE nhận tối đa 64 đối số cùng 64 biến môi trường, mỗi chuỗi tối đa 511 byte chưa tính NUL.
- Các syscall Linux, dịch vụ NT và hàm xuất từ DLL mới bao phủ một phần API. Tệp ELF cần đủ thư viện trong rootfs. Ứng dụng PE cần các DLL và hàm import tương thích. Giao diện Win32 và driver phần mềm yêu cầu AMD64. Chưa hỗ trợ SEH đầy đủ hoặc số syscall trực tiếp của từng bản Windows. Tối đa 32 module PE.
- SFOS dùng `main` của `noble`, `noble-updates` và `noble-security`. Trong hệ thống một người dùng này, APT tải bằng quyền root, xác minh chữ ký kho và mã băm gói. APT tắt PTY và mặc định bỏ qua `Recommends`. Chưa kiểm chứng nâng cấp toàn hệ thống, `systemd` hoặc các gói đòi hỏi dịch vụ chạy nền. Ma trận sáu rootfs vẫn chỉ truy vấn phiên bản trình quản lý gói.
- SF hỗ trợ khóa `fcntl` toàn tệp và `mmap` riêng tư tối đa 128 MiB mỗi lần. Linux chia sẻ trang `memfd` qua `MAP_SHARED` và truyền descriptor qua `SCM_RIGHTS` trên socket Unix stream và datagram. `sync_file_range` đồng bộ cả volume. Mạng dùng IPv4. UDP nhận tùy chọn `IP_RECVERR` nhưng chưa xếp hàng lỗi ICMP.
- Win32 hỗ trợ `SEC_COMMIT` với `PAGE_READONLY`, `PAGE_READWRITE` và `PAGE_WRITECOPY` tối đa 128 MiB mỗi section. Độ lệch trong tệp và địa chỉ cố định của `MapViewOfFileEx` phải là bội số của 64 KiB. Chưa hỗ trợ ánh xạ có quyền thực thi, `SEC_IMAGE` và security descriptor.
- Bộ đọc ext2 của đĩa BIOS hỗ trợ block gián tiếp hai cấp. Initramfs tối đa 64 MiB, độc lập với dung lượng rootfs ngoài. FAT32 hỗ trợ tên ngắn 8.3. Mỗi tệp tmpfs tối đa 32 MiB, cấp phát theo nhu cầu. Dữ liệu tmpfs và Registry mất khi khởi động lại.
- SF dùng [lwext4](third_party/lwext4/LICENSE) tại `b2d8fe025940cf4091fc40334aedd64d56034cdc` và các hàm toán học musl có thông báo bản quyền trong [`third_party/musl-math/COPYRIGHT`](third_party/musl-math/COPYRIGHT); nanoprintf kèm điều khoản trong đầu/cuối [`third_party/nanoprintf.h`](third_party/nanoprintf.h). lwext4 build tắt journaling và xattr. Ảnh ext4 mới được tạo với `^metadata_csum_seed,^orphan_file`. Bộ thử kiểm tra tắt máy bình thường và `e2fsck -fn`. Độ bền khi mất điện chưa được kiểm tra. Ở chế độ ảnh native, chỉ tệp thường, thư mục và symlink được đưa vào cây tạm. UID/GID giả không thay thế cơ chế phân quyền của host.
- `sfrun` cần Linux amd64 cho phép seccomp và các syscall `process_vm_readv`/`process_vm_writev`. Backend ptrace cần quyền theo dõi tiến trình con. Backend SIGSYS dành tín hiệu `SIGSYS` cho trình chạy. Trình chạy native nhận ELF và script `#!`, các ví dụ PE chạy trong SF qua QEMU.
- SF chuyển tên UTF-16 của NT sang UTF-8 và chỉ bỏ qua khác biệt hoa thường với chữ cái ASCII khi tra đường dẫn và khóa Registry. Terminal hiển thị được các ký tự tiếng Việt dựng sẵn. Notes chỉ nhận ký tự ASCII in được và dấu xuống dòng, tối đa 4 KiB. Hỗ trợ WDM giới hạn ở một số thao tác với thiết bị phần mềm trong tiến trình. Driver phần cứng Windows ở Ring 0 chưa được hỗ trợ.
