# SF kernel x86-64

SF chạy rootfs Linux **amd64** dùng musl hoặc glibc theo hai cách. `make boot ROOTFS=…` khởi động kernel SF trong QEMU. `./sfrun -r … -- /bin/sh` chạy trực tiếp trên Linux x86-64 với quyền người dùng thường, dùng CPU và mạng của máy chủ.

Kernel viết bằng C freestanding và GNU assembly, khởi động qua BIOS. Nó chọn ABI theo nội dung tệp và chạy cả **ELF64 Linux** lẫn **PE32+ Windows** ở Ring 3. Hai ABI dùng chung bộ lập lịch, bộ nhớ và VFS. `make shell` mở `sfsh` làm PID 1, có thể gọi cả chương trình Linux và Windows từ cùng một dòng lệnh.

[Chạy EXE](#chạy-pe-từ-terminal-linux) · [SFOS và APT](#sfos-và-apt) · [Sáu rootfs trên QEMU, ptrace và SIGSYS](docs/distros.md) · [Log kiểm thử](docs/test.log) · [Ảnh WinMain](docs/winmain.png)

## Bản phát hành

| Phiên bản | Tính năng | Điểm kiểm tra |
| --- | --- | ---: |
| [v0.5.0](https://github.com/assnssters/sf-kernel/releases/tag/v0.5.0) | `./run.sh exe`, runtime Windows x64, tiến trình con và ánh xạ tệp chia sẻ | 175 mặc định + 3 Docker, [Windows](docs/windows.log) và [APT](docs/apt.log) chạy riêng |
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
- `make sfos-image` lấy `build/boot.bin` và `build/kernel.bin` của SF sau khi biên dịch, tạo `state/sfos/boot.img` chứa lệnh khởi động `/sbin/sfos-init`. Lần đầu nó tạo bản sao ghi được `state/sfos/rootfs.ext4`. Những lần sau SF dựng lại đĩa khởi động và dùng lại volume này. `make clean` giữ nguyên `state/sfos/`.
- `make sfos` thực hiện bước trên rồi chạy QEMU với 896 MiB RAM và mạng IPv4. Để thử trên một bản sao mới, dùng `make sfos SFOS_DIR=state/sfos-thu`. Chờ QEMU thoát trước khi mở lại cùng một volume hoặc chạy `e2fsck -fn state/sfos/rootfs.ext4`.
- `make sfos CMD="/bin/sh -ec 'hello && dpkg -s hello'"` chỉ chạy lệnh đã chỉ định. Mặc định `OPTIONS=sf.quiet=1` ẩn các dòng nạp ELF và khởi chạy tiến trình. Dùng `OPTIONS=sf.strace=1` để xem đường dẫn thực thi và thống kê syscall thiếu.

Khi chuyển từ SF Kernel v0.3.0, dữ liệu cũ nằm ở `state/may/`. Sau khi tắt máy ảo cũ, dùng `make sfos SFOS_DIR=state/may CMD=/sbin/may-init` để mở lại volume đó với init của phiên bản trước.

### Kiểm tra APT trực tuyến

`make -s test-apt` cần Internet, dùng bản sao tạm của `SFOS_FS` và ghi `build/apt.log`. [Bài thử](tools/apt_test.py) kiểm tra hai lần boot, gồm xác minh chỉ mục qua `gpgv`, cài gói kèm phụ thuộc, chạy chương trình, kiểm tra trạng thái `dpkg`, cập nhật lần nữa và cài lại `hello`. `e2fsck -fn` kiểm tra volume sau mỗi lần tắt máy. [Bài thử APT](docs/apt.log) chạy riêng và không tính vào 178 điểm hồi quy.

Trong [lần thử thêm](https://github.com/assnssters/sfos/blob/v1.1.0/docs/apt-tools.log), `apt install -y curl wget nano` cài 17 gói. Sau khi khởi động lại, `curl` và GNU `wget` tải qua HTTP cùng tệp `InRelease` với SHA256 trùng khớp. Đã kiểm tra `nano --version`. Các cảnh báo về trang `man` xuất hiện do Ubuntu Base lược bỏ tài liệu này.

## Biên dịch và chạy thử

Trên Debian hoặc Ubuntu x86-64, dùng GNU Make ≥ 4.3, Python ≥ 3.11 và GNU tar. Các lệnh dưới đây cài công cụ cho cả hai ABI, hai backend native và các bài thử.

```sh
sudo apt-get install build-essential binutils linux-libc-dev python3 python3-pil \
    musl-tools gcc-mingw-w64-x86-64 qemu-system-x86 e2fsprogs dosfstools \
    curl ca-certificates file busybox-static tar gzip xz-utils zstd fakeroot
make -j8
make shell
```

Trong `sfsh`, gõ `help` để xem lệnh có sẵn và `exit` hoặc Ctrl-D ở dòng trống để thoát. Có thể thử các lệnh này trên cổng serial hoặc trong cửa sổ `make shell-gui`.

```sh
cd /tmp; pwd
export CARD=green; echo "$CARD test"
echo first >file; echo second >>file; cat <file | cat
false && echo bad || echo $?; true && echo done
mount -t tmpfs none /mnt; echo yes >/mnt/a; cat /mnt/a; umount /mnt
glibc
hello.exe
```

[`sfsh`](user/sfsh.c) có `cd`, `pwd`, `ls`, `cat`, `echo`, `export`, `env`, `mount`, `umount`, `ps`, `uname`, `exit`, `help`, `true`, `false`. Nó tìm lệnh ngoài theo `PATH`, hỗ trợ dấu nháy, biến môi trường, pipeline, chuyển hướng và chạy nền bằng `&`. [TTY](arch/x86_64/tty.c) xử lý termios, Backspace và Ctrl-U. Ctrl-C gửi `SIGINT` đến nhóm tiến trình đang giữ terminal. Trong [phiên thử serial](docs/shell.log), ngắt `cat` rồi gõ `echo $?` cho kết quả `130`.

| Lệnh | Kết quả |
| --- | --- |
| `make` | Tạo ảnh đĩa raw `build/sf.img` dung lượng 49 MiB |
| `make run` | Chạy PID 1 của bộ thử ELF và PE, truyền serial ra terminal |
| `make shell` / `make shell-gui` | Chạy `build/shell.img` qua serial hoặc cửa sổ QEMU |
| `make sfos` | Khởi động SFOS từ `SFOS_FS` lần đầu, dùng lại dữ liệu trong `SFOS_DIR` các lần sau |
| `make test-apt` | Thử cài gói qua Internet trên volume tạm và kiểm tra lại sau khi boot |
| `make winapi` | Đếm hàm, dữ liệu và chuyển tiếp xuất từ các module thực trong `System32` |
| `make test-windows` | Kiểm tra ứng dụng Windows x64, runtime và launcher trên volume tạm |
| `make shell-screenshot` | Gõ lệnh bằng PS/2 qua QMP, lưu `build/sfsh.png` và `build/shell-capture.log` |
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

`make boot-image ROOTFS=…` tạo đĩa BIOS `boot.img` cùng `rootfs.ext4` trong `BOOT_DIR` (mặc định `build`). `make boot` còn gắn volume qua virtio-blk và khởi động QEMU. Nếu không đặt `CMD`, [kernel](kernel/task.c) lần lượt tìm `/bin/sh`, `/bin/bash`, `/bin/busybox sh`, `/sbin/init`, `/init`. `CMD` chỉ định chương trình và đối số, dùng `/bin/sh -c` cho câu lệnh có toán tử. Trình nạp theo `PT_INTERP` trong ELF và giải liên kết trong rootfs, kể cả `/bin → usr/bin`, symlink tuyệt đối và đường dẫn `#!`.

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

`make boot` bật virtio-net và mạng user-mode của QEMU. [Mã mạng](kernel/net.c) dùng [lwIP 2.2.1](third_party/lwip/) cho Ethernet, ARP, IPv4, ICMP, UDP, TCP, DHCP và DNS. DHCP cấp `10.0.2.15`, gateway `10.0.2.2` và DNS `10.0.2.3` trong cấu hình thử. SF cập nhật `/etc/resolv.conf` từ DHCP.

`make test-net` chạy `ping -c 1 -W 3 10.0.2.2`, dùng `nslookup` truy vấn bản ghi A `probe.sf.test` trên máy chủ UDP cục bộ và dùng BusyBox `wget` lấy nội dung HTTP ngẫu nhiên từ máy chủ thử. [Chương trình kiểm tra socket](tests/network.c) chạy trong cùng rootfs Alpine, kiểm tra `AF_INET`, `AF_UNIX socketpair`, `poll`, `select` và `epoll`. Hai máy chủ chạy trên host, do [bộ thử](tools/nettest.py) chọn cổng trống và đối chiếu phản hồi.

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

- `DLLS="path/a.dll path/b.dll"` đặt các DLL cạnh `/init`. Trình nạp tìm trong `/Windows/System32` trước, sau đó tìm trong thư mục chứa tệp thực thi. Mỗi DLL cần có tên riêng, kể cả khi bỏ qua hoa thường.
- `make app-image APP=...` chỉ tạo ảnh đĩa. Mỗi lần chạy một đích `app*` sẽ tạo lại `build/app.img`.
- `make app-screenshot` chụp framebuffer sau khi PID 1 thoát thành công và ghi `build/app-window.png` cùng `build/app-capture.log`. Có thể xem [ảnh WinMain chạy riêng](docs/winmain.png) và [log khởi động](docs/winmain.log).

## Chạy PE từ terminal Linux

`./run.sh exe file.exe [đối số…]` khởi động SF Kernel trong QEMU/TCG và nạp trực tiếp PE32+ x86-64 ở Ring 3 bằng runtime của SF, không cần Wine. Trên Debian hoặc Ubuntu, gói phát hành cần `qemu-system-x86`, `python3`, `e2fsprogs` và `dosfstools`. Khi dùng mã nguồn, chạy `make -j8 build/sfos/boot.img` trước.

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
| `C:/System32` | `/Windows/System32` | Các module runtime do SF biên dịch |
| `C:/Apps` | `/Windows/Apps` | EXE đang chạy và các tệp trong `WIN_APPS` |

`WIN_APPS` nhận danh sách EXE, DLL hoặc SYS để đưa vào đĩa khởi động của `./run.sh exe`, `./run.sh sfos` hoặc `make sfos`. Shell SFOS có `/Windows/Apps` trong `PATH`. Có thể chạy `jq.exe`, `C:/Apps/jq.exe` hoặc chép tệp vào `/root` rồi gọi `Z:/root/jq.exe`. Dữ liệu ghi trên volume SFOS nằm trong `state/sfos/rootfs.ext4`. Khi chưa có volume này, launcher dùng `SFOS_FS` hoặc `../sfos/build/sfos.ext4` nếu có. Nếu cả hai đều vắng mặt, `./run.sh exe` tự tạo `state/sfos/exe.ext4` riêng. Dùng `SFOS_DIR` để chọn thư mục lưu volume.

### Thử runtime Windows

Gói v0.5.0 có sẵn hai chương trình kiểm tra ABI cùng DLL và driver mẫu. Các lệnh sau dùng thư mục riêng để lưu tệp thử. Khi dựng từ mã nguồn, cần chạy thêm `make -j8 build/win/win10.exe build/win/win11.exe build/win/sfdevice.sys build/root/bin/plugin.dll`.

```sh
SFOS_DIR=state/wintest WIN_APPS=build/root/bin/plugin.dll ./run.sh exe build/win/win10.exe
SFOS_DIR=state/wintest WIN_APPS='build/win/win10.exe build/win/sfdevice.sys' ./run.sh exe build/win/win11.exe
```

`make -s -j8 test-windows` cần ảnh SFOS, tải ứng dụng vào `SF_CACHE` và kiểm tra SHA256 theo [danh sách nguồn](tools/windows_test.py). Sáu chương trình Windows x64 nguyên bản đã chạy gồm `jq.exe` 1.8.2, `lz4.exe` 1.11.1, `zstd.exe` 1.6.0 cùng `sqlite3.exe`, `sqldiff.exe` và `sqlite3_rsync.exe` 3.55.0. [Log](docs/windows.log) ghi kết quả lọc JSON, so khớp SHA256 sau nén và giải nén, đồng bộ cơ sở dữ liệu và `PRAGMA integrity_check` sau khi boot lại. Bài thử còn nén luồng có 10 MiB byte NUL bằng `zstd.exe`, giải nén bằng `zstd` trên Linux rồi đối chiếu từng byte.

![Console SFOS chạy các chương trình Windows trong QEMU](docs/windows.png)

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

**Windows.** [Trình nạp PE](kernel/pe.c) ánh xạ các section, áp dụng relocation `DIR64`, điền IAT theo tên hoặc ordinal và tạo PEB, TEB cùng thông tin TLS. `ntdll.dll` chạy callback TLS và `DllMain` ở Ring 3. Các lệnh `syscall` của DLL đi vào [phân hệ NT](kernel/nt.c) theo [bảng số dịch vụ của SF](include/nt_services.h). Kernel quản lý handle, tệp, bộ nhớ ảo, tiến trình, luồng, đối tượng đồng bộ, Registry và trạng thái cửa sổ.

`make winapi` đếm được 10 module từ [runtime SF](runtime/) với 591 hàm xuất, 4 mục dữ liệu và 516 mục chuyển tiếp. [Bộ thử Windows 10](tests/win10.c) dùng MSVCRT và [bộ thử Windows 11](tests/win11.c) dùng UCRT. Chúng kiểm tra `LoadLibrary`, TLS, `CreateProcessW`, handle kế thừa, sự kiện, mutex và semaphore có tên. Các view của cùng một section dùng chung trang vật lý qua handle kế thừa hoặc nhân bản. `FlushViewOfFile` ghi các trang được chọn về tệp. [Driver phần mềm thử nghiệm](tests/sfdevice.c) chạy `DriverEntry` và xử lý IOCTL đồng bộ ở Ring 3 trong tiến trình nạp driver.

![Ảnh VGA sau khi native.exe gọi MessageBoxA](docs/window.png)

## Chạy lại bộ kiểm thử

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

### Bằng chứng kiểm thử

[Lần chạy từ mã nguồn sạch](docs/test.log) với `DOCKER_EXPORT` trỏ tới bản xuất Alpine đạt **178/178 điểm**, gồm 175 điểm mặc định và 3 điểm Docker export. Ma trận đạt 72/72 trên BusyBox, Alpine, Debian, Ubuntu, Arch và Fedora. Hai backend native đều chạy với UID 65534.

| Bộ thử | Số điểm kiểm tra | Bằng chứng |
| --- | ---: | --- |
| Kernel, ELF, PE, bộ nhớ, luồng, tín hiệu | 37 | [Serial](docs/serial.log), [VGA](docs/capture.log) |
| `test-shell` và `shell-screenshot` | 16 + 2 | [Serial qua PTY](docs/shell.log), [PS/2 và VGA](docs/shell-capture.log) |
| `test-storage` | 15 | [ext2/ATA, ext3 và ext4/virtio qua hai lần boot](docs/storage.log) |
| `test-formats` | 6 | [Thư mục, tar, gzip, xz, zstd, raw](docs/formats.log) |
| `test-distros`, `test-ptrace`, `test-sigsys` | 24 × 3 | [Sáu rootfs, bốn lệnh trên mỗi cách chạy](docs/distros.md) |
| `test-net` | 8 | [Socket, DHCP, DNS, ping, HTTP](docs/network.log) |
| `test-native` | 16 | [UID, bind, tiến trình con, mạng host, ảnh ext4](docs/native.log) |
| `test-interop` | 3 | [Một ảnh Alpine lần lượt qua ptrace, QEMU và SIGSYS](docs/interop.log) |
| `test-docker-export` khi đặt `DOCKER_EXPORT` | 3 | [Cùng một bản xuất trên ba cách chạy](docs/docker-export.log) |

`make test-windows` kiểm tra hai lần khởi động SFOS, các ứng dụng Windows nguyên bản, runtime, driver thử nghiệm và `./run.sh exe`. Tiến trình con ghi đầu tệp qua vùng nhớ dùng chung. Tiến trình cha ghi 7 byte cuối sau khi đóng các handle. Bài thử đọc lại cả hai phần trên ext4 ngay sau khi khởi động lại, trước khi chạy lại chương trình tạo tệp. Xem [log Windows](docs/windows.log), [ảnh console](docs/windows.png) và [log APT](docs/apt.log) để đối chiếu các lượt kiểm tra riêng.

Trong 37 điểm kiểm tra gốc, PID 1 dùng musl tĩnh gọi `fork` và `execve` để chạy lần lượt các chương trình ELF và PE. Chương trình Windows cuối cùng ghi `win32` vào `\Device\HarddiskVolume1\Tmp\shared.txt`. PID 1 đọc lại đúng 5 byte từ `/tmp/shared.txt` trước khi báo thành công.

- [PID 1 Linux](tests/init.c) và [ứng dụng Windows](tests/windows.c) đọc thanh ghi `CS` để kiểm tra đặc quyền Ring 3. PID 1 cũng kiểm tra mã thoát của từng tiến trình con.
- Dòng `vector=14 ... error=0x7` xuất hiện vì một tiến trình con cố ý ghi vào trang chỉ đọc. Tiến trình cha kiểm tra `SIGSEGV` rồi tiếp tục. Bộ thử còn đối chiếu số trang trống sau khi bỏ ánh xạ 5 MiB, sau hai lần `execve` với tệp bị cắt ngắn và sau 32 chu kỳ `fork`/`exit`/`wait`.
- [Bản PIE dùng musl](tests/dynamic.c) tạo và chờ một pthread, tranh chấp mutex và kiểm tra TLS riêng. Bộ thử tín hiệu kiểm tra `SA_SIGINFO`, `ucontext_t`, mặt nạ tín hiệu và `rt_sigreturn`.
- [client.exe](tests/client.c) nhập hàm của [plugin.dll](tests/plugin.def) chỉ theo ordinal 7. [DLL thử nghiệm](tests/plugin.c) xác nhận callback TLS chạy trước `DllMain`, dữ liệu của hai luồng độc lập và cả luồng lẫn tiến trình đều nhận thông báo khi thoát.
- [window.exe](examples/window.c) dùng `WinMain` với `-mwindows`. Nó nhận `exec` khi được PID 1 Linux gọi và chuỗi rỗng khi tự làm PID 1. `native.exe` kiểm tra đường dẫn khác hoa thường, Registry, chờ mutex, bảo vệ bộ nhớ, `WM_CREATE`, `WM_PAINT`, `DrawTextA`, `WM_DESTROY` và `MessageBoxA`.

## Giới hạn hiện tại

- Đã kiểm chứng trên QEMU PC x86-64, BIOS, một CPU, IDE, virtio PCI kiểu legacy và VBE 640×480×32. Chưa kiểm chứng trên phần cứng thật. Kernel có 24 vị trí cho tiến trình và luồng, 32 descriptor hoặc handle mỗi bảng, stack người dùng 512 KiB và 2.048 nút VFS. Đường dẫn tối đa 191 byte. ELF và PE nhận tối đa 64 đối số cùng 64 biến môi trường; mỗi chuỗi tối đa 511 byte chưa tính NUL.
- Các syscall Linux, dịch vụ NT và hàm xuất từ DLL mới bao phủ một phần API. Tệp ELF cần đủ thư viện trong rootfs. Ứng dụng PE cần các DLL và hàm import tương thích. Chưa hỗ trợ PE 32-bit, SEH đầy đủ hoặc số syscall trực tiếp của từng bản Windows. Tối đa 32 module PE.
- SFOS dùng `main` của `noble`, `noble-updates` và `noble-security`. Trong hệ thống một người dùng này, APT tải bằng quyền root, xác minh chữ ký kho và mã băm gói. APT tắt PTY và mặc định bỏ qua `Recommends`. Chưa kiểm chứng nâng cấp toàn hệ thống, `systemd` hoặc các gói đòi hỏi dịch vụ chạy nền. Ma trận sáu rootfs vẫn chỉ truy vấn phiên bản trình quản lý gói.
- SF hỗ trợ khóa `fcntl` toàn tệp, `mmap` riêng tư tối đa 128 MiB mỗi lần và ánh xạ Linux `MAP_SHARED` tệp chỉ đọc dưới dạng bản sao tại thời điểm ánh xạ. Win32 có file mapping `PAGE_READONLY`/`PAGE_READWRITE` tối đa 128 MiB, chia sẻ view qua section handle và ghi về tệp bằng `FlushViewOfFile`; tên mapping và security descriptor chưa được hỗ trợ. `sync_file_range` đồng bộ cả volume. Đồng hồ realtime lấy mốc UTC từ RTC khi boot, đồng hồ monotonic dùng PIT 100 Hz. Mạng SF dùng IPv4, `AF_UNIX` hỗ trợ cặp socket stream. UDP nhận tùy chọn `IP_RECVERR` nhưng chưa xếp hàng lỗi ICMP.
- Bộ đọc ext2 của đĩa BIOS hỗ trợ block gián tiếp hai cấp. Initramfs tối đa 64 MiB, độc lập với dung lượng rootfs ngoài. FAT32 hỗ trợ tên ngắn 8.3. Mỗi tệp tmpfs tối đa 32 MiB, cấp phát theo nhu cầu. Dữ liệu tmpfs và Registry mất khi khởi động lại.
- SF dùng [lwext4](third_party/lwext4/LICENSE) tại `b2d8fe025940cf4091fc40334aedd64d56034cdc` và các hàm toán học musl có thông báo bản quyền trong [`third_party/musl-math/COPYRIGHT`](third_party/musl-math/COPYRIGHT); nanoprintf kèm điều khoản trong đầu/cuối [`third_party/nanoprintf.h`](third_party/nanoprintf.h). lwext4 build tắt journaling và xattr. Ảnh ext4 mới được tạo với `^metadata_csum_seed,^orphan_file`. Bộ thử kiểm tra tắt máy bình thường và `e2fsck -fn`. Độ bền khi mất điện chưa được kiểm tra. Ở chế độ ảnh native, chỉ tệp thường, thư mục và symlink được đưa vào cây tạm. UID/GID giả không thay thế cơ chế phân quyền của host.
- `sfrun` cần Linux amd64 cho phép seccomp và các syscall `process_vm_readv`/`process_vm_writev`. Backend ptrace cần quyền theo dõi tiến trình con. Backend SIGSYS dành tín hiệu `SIGSYS` cho trình chạy. Trình chạy native nhận ELF và script `#!`, các ví dụ PE chạy trong SF qua QEMU.
- SF chuyển tên UTF-16 của NT sang UTF-8 và chỉ bỏ qua khác biệt hoa thường với chữ cái ASCII khi tra đường dẫn và khóa Registry. Các callback cửa sổ chạy đồng bộ. `MessageBoxA` vẽ lên framebuffer rồi trả về ngay, chưa có tương tác chuột hoặc bàn phím. Hỗ trợ WDM giới hạn ở một số thao tác với thiết bị phần mềm trong tiến trình, chưa hỗ trợ driver phần cứng ở Ring 0.
