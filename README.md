# SF kernel x86-64

SF chạy chương trình từ rootfs **Linux amd64** với musl hoặc glibc theo hai cách. Trong QEMU, kernel SF tự khởi động qua BIOS, nạp chương trình ở Ring 3 và xử lý syscall. Trên máy Linux x86-64, `sfrun` chạy mã máy trực tiếp bằng CPU của máy chủ, không cần quyền root hay QEMU. Bản QEMU còn hỗ trợ **PE32+ Windows** và có shell `sfsh` riêng.

[Lần chạy đầy đủ](docs/suite.log) đạt **180 checkpoint, 0 ca bỏ qua**, gồm 37 checkpoint gốc. Cả sáu rootfs đều chạy được bốn lệnh kiểm chứng trên QEMU và hai backend của `sfrun`. [Bảng kết quả](#ma-trận-rootfs-amd64) có log từng phiên.

![Alpine chạy uname, cat, ls và apk trên SF trong QEMU](docs/rootfs-window.png)

## Biên dịch và kiểm thử

Máy kiểm thử dùng Ubuntu 26.04 x86-64, GNU Make 4.4.1, Python 3.14.4, e2fsprogs 1.47.2 và QEMU 10.2.1. Bộ thử đầy đủ cần GNU Make từ 4.3, GCC, binutils, libc tĩnh, musl-tools, MinGW-w64 x86-64, QEMU hệ x86, e2fsprogs với `mke2fs -d` hỗ trợ tar qua libarchive, dosfstools, Python từ 3.11, GNU tar, gzip, xz và zstd. Pillow dùng để chụp VGA. `curl` dùng để tải rootfs. Bộ thử dùng `file` để nhận diện BusyBox tĩnh trên máy. Nếu thiếu bản tĩnh, nó thử tải gói `busybox-static` qua APT và giải nén bằng `dpkg-deb`.

```sh
make clean
make -s -j8 test
make screenshot
```

`make clean` xóa cả ảnh làm việc trong `build/`. Có thể chạy thẳng `make test` để giữ ảnh `build/rootfs.ext4`. [Bộ điều phối](tools/suite.py) dùng đĩa kiểm thử riêng, chạy các giai đoạn theo thứ tự và lưu kết quả vào `build/suite.log`.

[Công cụ lấy rootfs](tools/distros.py) lưu archive và ảnh ext trong `~/.cache/sf-kernel/`. Có thể đổi thư mục bằng `SF_CACHE`. Công cụ đối chiếu SHA-256 của năm archive distro với giá trị đã ghim. Khi mất mạng, bộ thử dùng bản đã lưu và ghi `SKIP` kèm lý do cho những ca thiếu dữ liệu. Tổng checkpoint chỉ tính các ca đã chạy thành công. Lỗi checksum, lỗi chạy hoặc sai kết quả làm bộ thử thất bại.

| Lệnh | Kết quả |
| --- | --- |
| `make` | Tạo ảnh đĩa raw `build/sf.img` dung lượng 49 MiB |
| `make run` | In serial trực tiếp ra terminal và thoát cùng PID 1 |
| `make test` | Chạy cả QEMU và hai backend native, tính tổng từ các bộ thử vừa qua |
| `make screenshot` | Chụp [cửa sổ PE32+](docs/window.png) vào `build/window.png` và ghi [log](docs/capture.log) |
| `make gui` | Mở cửa sổ QEMU, giữ hình cuối sau khi PID 1 thoát |
| `make clean` | Xóa `build/` và tệp `sfrun`, kể cả ảnh làm việc trong `build/` |

Để dùng `make gui` hoặc `make app-gui`, cần phiên đồ họa và QEMU có GTK hoặc SDL. Trên Ubuntu có thể cài thêm `qemu-system-gui`. Đóng cửa sổ QEMU để kết thúc phiên xem.

Hai ảnh nén `build/sf.img.gz` và `build/shell.img.gz` đã được giải nén và [khởi động dưới UID 65534](docs/release-images.log). Ảnh đầu chạy bộ thử gốc. Ảnh sau vào `sfsh` để nhập lệnh qua serial.

## Shell của SF

```sh
make shell
```

[`sfsh`](user/sfsh.c) chạy ở PID 1. `make shell` mở [phiên tương tác](docs/interactive-shell.log) qua serial COM1. [TTY](arch/x86_64/tty.c) hỗ trợ nhập theo dòng, echo, sửa dòng, `termios` và nhóm tiến trình chạy ở tiền cảnh. Trong [bài thử serial](docs/shell.log), Ctrl-C ngắt `cat` và trả trạng thái 130 cho `$?`. Ctrl-D ở dòng trống kết thúc shell. `make shell-screenshot` dùng QMP gửi phím qua PS/2 và [ghi lại phiên](docs/shell-capture.log) trước khi chụp framebuffer.

![Phiên sfsh dùng PS/2 và VGA](docs/shell-window.png)

Các lệnh dưới đây đã chạy trong `sfsh`. Shell tìm chương trình theo `PATH`, hỗ trợ biến môi trường, dấu nháy, pipeline, `<`, `>`, `>>`, `;`, `&&`, `||` và `&`. `mount` trong ví dụ gắn một vùng tmpfs.

```sh
help
cd /tmp; pwd
export CARD=green; echo "$CARD test"
echo first >file; echo second >>file; cat <file | cat
false && echo bad || echo $?; true && echo done
mount -t tmpfs none /mnt; echo yes >/mnt/a; cat /mnt/a; umount /mnt
ps
glibc
hello.exe
true &
```

## Khởi động rootfs trong QEMU

`ROOTFS` nhận thư mục, tar chứa cây tệp như đầu ra của `docker export`, tar.gz, tar.xz, tar.zst hoặc ảnh raw chứa trực tiếp ext2, ext3 hay ext4. [Công cụ nhập](tools/rootfs.py) nhận ra thư mục bao ngoài archive qua cấu trúc cây. Kernel phân giải liên kết tuyệt đối từ `/` của khách, hỗ trợ `/bin` liên kết tới `usr/bin`, đọc `#!` và nạp đúng `PT_INTERP` từ rootfs. Cùng một đường nạp được dùng cho mọi distro.

Với đầu vào thư mục, tài khoản chạy `make boot` cần đọc được các tệp nguồn. Với tar, `mke2fs` lấy dữ liệu và thông tin chủ sở hữu trực tiếp từ archive, kể cả tệp có mode `0000`. Khi cần bỏ thư mục bao ngoài, tạo thư mục cha còn thiếu hoặc xử lý hardlink, công cụ tạo tar tạm cạnh ảnh đầu ra. [Bài thử riêng với `sf-docker-export.tar`](docs/docker-export.log) chạy cùng bốn lệnh trên Alpine trong QEMU và cả hai backend native.

Hai lệnh dưới đây dùng archive Alpine đã tải khi chạy `make test` với cache mặc định. Lệnh đầu [tự tìm shell](docs/interactive-boot.log). Lệnh sau [chỉ định `/bin/sh`](docs/interactive-cmd.log) và đặt đĩa ở đường dẫn riêng. Gõ `exit` để kết thúc mỗi phiên.

```sh
make boot ROOTFS="$HOME/.cache/sf-kernel/sf-alpine.tar.gz"
make boot ROOTFS="$HOME/.cache/sf-kernel/sf-alpine.tar.gz" CMD=/bin/sh ROOT_DISK=build/session.ext4
```

QEMU dùng một vCPU TCG, 128 MiB RAM cho bản thử gốc và 384 MiB cho `make boot`. Khi thiếu `CMD`, SF tìm tệp thực thi theo thứ tự `sh`, `bash`, `busybox sh`, rồi đến `init`. Các thư mục `/dev`, `/proc`, `/sys` và `/tmp` do VFS của SF cung cấp. Với `OPTIONS=sf.strace=1`, kernel ghi số syscall trả `ENOSYS` theo PID và tổng hợp tần suất khi PID 1 thoát.

`CMD` được tách thành `argv` theo dấu nháy. Để dùng toán tử của shell, truyền cả chuỗi lệnh cho `/bin/sh -c`. Lệnh sau đã tạo [ảnh Alpine](docs/rootfs-window.png) ở đầu trang và [log serial](docs/rootfs-capture.log).

```sh
make -s boot-screenshot ROOTFS="$HOME/.cache/sf-kernel/sf-alpine.tar.gz" ROOT_DISK=build/capture.ext4 CMD="/bin/sh -c 'uname -a && cat /etc/os-release && ls / && apk --version'"
```

**Lưu dữ liệu qua lần boot tiếp theo.** `make boot` và `make boot-screenshot` chuẩn bị `build/boot.img` cùng đĩa ghi được `ROOT_DISK`, mặc định là `build/rootfs.ext4`. Mỗi lần truyền lại thư mục, archive hoặc một ảnh nguồn khác, công cụ tạo lại đĩa làm việc. Để giữ dữ liệu, đặt `ROOTFS` trùng đường dẫn `ROOT_DISK` trong lần boot tiếp theo. Kernel đồng bộ đĩa khi PID 1 thoát. `/tmp` nằm trong RAM.

## Chạy trực tiếp trên Linux bằng sfrun

Để biên dịch riêng `sfrun`, cần GCC, các header của Linux, libc tĩnh và Make. GNU tar cùng chương trình giải nén tương ứng cần cho đầu vào archive. Cả hai [backend](host/backend.c) dùng chung [trình nạp ELF và ld.so](host/loader.c), [bộ dịch đường dẫn](host/paths.c) và [bảng syscall amd64](host/amd64.h).

```sh
make sfrun
./sfrun -r "$HOME/.cache/sf-kernel/sf-alpine.tar.gz" -0 -- /bin/sh
```

[Hai phiên shell tương tác](docs/interactive-native.log) đã chạy dưới UID 65534 trên máy chủ. Các ví dụ sau dùng thư mục BusyBox, ghi `hello` ra `build/shared/out` từ Alpine, rồi chạy `apt` của Debian bằng backend `trap`. Xem [kết quả Alpine và Debian](docs/examples-native.log).

```sh
./sfrun -r "$HOME/.cache/sf-kernel/sf-busybox" -- /bin/sh -c 'uname -a && cat /etc/os-release && ls / && busybox --help'
mkdir -p build/shared
./sfrun -r "$HOME/.cache/sf-kernel/sf-alpine.tar.gz" -b build/shared:/mnt -w /root -0 -- /bin/sh -c 'id && pwd && cat /etc/os-release && echo hello > /mnt/out'
cat build/shared/out
./sfrun --backend trap -r "$HOME/.cache/sf-kernel/sf-debian.tar.gz" -- /bin/sh -c 'uname -a && cat /etc/os-release && ls / && apt --version'
```

| Tùy chọn | Tác dụng |
| --- | --- |
| `-r` | Dùng trực tiếp thư mục, giải nén archive vào cây tạm hoặc nhận diện ảnh ext qua superblock |
| `--image` | Đọc và ghi lại ảnh ext bằng lwext4, không cần mount hay loop device |
| `-b host:guest` | Ánh xạ thêm đường dẫn, có thể dùng nhiều lần. Đường dẫn khách phải tuyệt đối |
| `-w /root` | Đổi thư mục làm việc trước khi chạy chương trình |
| `-0` | Mô phỏng UID và GID 0 cho chương trình, quyền trên máy chủ vẫn do Linux kiểm tra |
| `--backend ptrace` | Mặc định. Dùng `SECCOMP_RET_TRACE` và theo dõi cả tiến trình con |
| `--backend trap` | Dùng `SECCOMP_RET_TRAP`, handler `SIGSYS` và hàm gọi syscall trực tiếp trong tiến trình |

`sfrun` tự ánh xạ `/dev`, `/proc`, `/sys`, `/tmp` và `/etc/resolv.conf` của máy chủ nếu có. Mạng dùng trực tiếp socket Linux. Chương trình con tiếp tục thấy đường dẫn khách, kể cả `/proc/self/exe`. Với đầu vào thư mục, thao tác ghi tác động trực tiếp lên cây nguồn. Với archive, chỉ các thay đổi trong đường dẫn được ánh xạ ra máy chủ tồn tại sau phiên chạy.

## Dùng chung ảnh ext4 giữa QEMU và sfrun

[`sfrun --image`](host/image.c) khóa ảnh để ghi, tạo cây làm việc trong `TMPDIR` hoặc `/tmp`, rồi đồng bộ thay đổi khi các tiến trình kết thúc. Cần quyền ghi ảnh và dung lượng tạm đủ cho cây đã giải nén. Ví dụ này tạo ảnh Alpine, ghi từ QEMU, nối thêm một dòng bằng `sfrun` rồi khởi động lại từ đúng đĩa đã sửa.

```sh
tools/mkrootfs.sh "$HOME/.cache/sf-kernel/sf-alpine.tar.gz" build/alpine.ext4
make -s boot ROOTFS=build/alpine.ext4 CMD="/bin/sh -c 'echo QEMU > /root/probe && cat /root/probe'" OPTIONS=sf.strace=1
./sfrun --backend trap --image build/rootfs.ext4 -- /bin/sh -c 'cat /root/probe && echo sfrun >> /root/probe'
make -s boot ROOTFS=build/rootfs.ext4 CMD="/bin/sh -c 'cat /root/probe'"
e2fsck -fn build/rootfs.ext4
```

[Log chạy trực tiếp](docs/interop.log) cho thấy lần boot cuối đọc được hai dòng `QEMU` và `sfrun`. `e2fsck -fn` hoàn thành cả năm bước với mã thoát 0. Trong [bài thử tự động](docs/interop-suite.log), hai backend lần lượt ghi `ptrace` và `trap` vào cùng ảnh dưới UID 65534. [SHA-256 của đĩa làm việc](docs/working-disk.log) giữ nguyên qua cả `make -s -j8 test-interop` và `make -s -j8 test`.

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

[Hai bản](docs/app.log) lần lượt in `Hello from a Linux main() on SF` và `Hello from a MinGW main() on SF`. Trên máy có bản GNU `uname` ở `/usr/bin/gnuuname`, lệnh `make app APP=/usr/bin/gnuuname` đã nạp trực tiếp tệp này qua glibc, in `Linux` và thoát với trạng thái 0.

Các ví dụ dưới đây dùng ứng dụng có sẵn sau khi biên dịch.

```sh
make app APP=build/root/bin/client.exe DLLS=build/root/bin/plugin.dll
make app APP=build/root/bin/native.exe
make app-screenshot APP=build/root/bin/window.exe
make app-gui APP=build/root/bin/window.exe
```

- `DLLS` nhận danh sách đường dẫn cách nhau bằng khoảng trắng và đặt các DLL cạnh `/init`. Trình nạp tìm trong `/Windows/System32` trước, sau đó tìm trong thư mục chứa tệp thực thi. Mỗi DLL cần có tên riêng, kể cả khi bỏ qua hoa thường.
- `make app-image APP=build/hello` chỉ tạo ảnh đĩa. Mỗi lần chạy một đích `app*` sẽ tạo lại `build/app.img`.
- `make app-screenshot` chụp framebuffer sau khi PID 1 thoát thành công và ghi `build/app-window.png` cùng `build/app-capture.log`. Có thể xem [ảnh WinMain chạy riêng](docs/winmain.png) và [log khởi động](docs/winmain.log).

## Từ BIOS đến user space

1. [Boot sector](arch/x86_64/boot.S) dài 512 byte. BIOS nạp nó ở `0x7c00`. Bootloader đọc kernel từ LBA 1, lấy bản đồ RAM E820, thiết lập video VBE và chuyển sang protected mode.
2. [Mã khởi động](arch/x86_64/entry.S) tạo bảng trang, bật long mode, NX và `syscall`, đặt stack rồi gọi [`kernel_main`](kernel/main.c). Kernel thiết lập GDT, TSS, IDT, PIC và PIT 100 Hz.
3. [Bộ nhớ](kernel/memory.c) dùng bitmap trang vật lý 4 KiB, heap có tách và gộp khối, cùng bảng trang riêng cho từng không gian địa chỉ. `fork` sao chép các trang người dùng. `munmap` thu hồi cả bảng trang rỗng.
4. [VFS](kernel/vfs.c) mở hai phân vùng qua IDE và đọc `/boot/initramfs.cpio` định dạng `newc` từ ext2. Bản gốc dùng cây tệp trong initramfs. Với `make boot`, initramfs chứa `.sfroot` mang tùy chọn và tham số cho PID 1, còn `/` nằm trên [đĩa ext ghi được](kernel/volume.c). Kernel tạo các thiết bị console, null, zero, random, các nút `/proc`, `/sys` và vùng ghi `/tmp` trong RAM.
5. Khi phát hiện virtio-net, [phân hệ mạng](kernel/net.c) khởi tạo card và yêu cầu cấp địa chỉ qua DHCP. [`run_init`](kernel/task.c) mở ba descriptor console, nạp chương trình đầu tiên rồi dùng `iretq` để vào Ring 3. Bộ lập lịch round-robin lưu và phục hồi thanh ghi, trạng thái FPU/SSE, FS, GS và bảng trang. Các tác vụ có thể chờ bằng futex, mutex, bộ đếm thời gian hoặc chờ tác vụ khác kết thúc.

| Vị trí trên đĩa BIOS | Nội dung | Truy cập trong bản gốc |
| --- | --- | --- |
| LBA 0 và vùng trước phân vùng đầu | MBR, `build/kernel.bin` và vùng đệm | BIOS đọc lúc khởi động |
| LBA 2048, 8 MiB | ext2, block 4096 byte, chứa initramfs và các tệp thử | `/disk`, chỉ đọc |
| LBA 18432, 40 MiB | FAT32, tệp `CHAIN.TXT` nằm ở hai cụm 3 và 5 | `/fat`, chỉ đọc |

`build/kernel.elf` giữ symbol và thông tin gỡ lỗi. `build/kernel.bin` là phần mã nhị phân mà bootloader nạp. [Công cụ đóng gói](tools/disk.py) tạo cả hai hệ thống tệp trực tiếp trong tệp ảnh, không cần mount trên máy biên dịch.

### Đĩa dữ liệu và mạng

[Trình điều khiển PCI](arch/x86_64/virtio.c) dùng virtio-blk với hàng đợi tách đôi và hỗ trợ flush. SF dùng ATA PIO trên kênh IDE thứ hai khi không có virtio-blk. Kernel và `sfrun` cùng dùng [lwext4](third_party/lwext4/) tại bản `b2d8fe025940cf4091fc40334aedd64d56034cdc`, bổ sung hỗ trợ `metadata_csum_seed`. Thư viện xử lý block, extent và inode với cache 64 block. Xem [giấy phép lwext4](third_party/lwext4/LICENSE).

Trong [bài thử lưu trữ](tests/storage.c), đĩa được gắn tại `/vol`. Với từng cặp ext2/ATA, ext3/virtio và ext4/virtio, lần boot đầu tạo tệp, ghi dữ liệu, cắt ngắn, nối thêm, đổi tên, tạo liên kết, đặt quyền và đồng bộ. Lần boot sau đọc lại đúng 65.536 byte, UID/GID `123/234`, mode `0640`, mtime `222` và liên kết tượng trưng. Cả ba ảnh đều [qua `e2fsck -fn`](docs/storage.log).

[lwIP](third_party/lwip/) bản `STABLE-2_2_1_RELEASE` xử lý Ethernet, ARP, IPv4, ICMP, UDP, TCP, DHCP và DNS với virtio-net. Xem [giấy phép lwIP](third_party/lwip/COPYING). [Bài thử socket](docs/sockets.log) bao gồm `AF_INET`, `AF_UNIX` theo đường dẫn và tên trừu tượng, `socketpair`, `bind`, `listen`, `connect`, `accept4`, `shutdown`, `poll`, `select` và `epoll`.

Trong [phiên Alpine qua mạng user của QEMU](docs/network.log), DHCP cấp `10.0.2.15`, gateway `10.0.2.2` và DNS `10.0.2.3`. BusyBox ping gateway nhận lại 1/1 gói. `nslookup` hỏi máy chủ DNS thử nghiệm qua UDP và nhận `sf.test` trỏ tới `10.0.2.2`. `wget` lấy dữ liệu từ máy chủ HTTP trên host và [bộ thử](tools/network.py) đối chiếu đủ 8.192 byte giữa hai dấu mốc. Hai máy chủ cục bộ giúp chạy lại bài thử khi ngoại tuyến. Phiên riêng dùng `nslookup example.org` đã nhận [bản ghi A và AAAA](docs/dns.log) qua DNS của QEMU.

## Hai ABI trên cùng kernel

**Linux.** [Trình nạp ELF](kernel/exec.c) hỗ trợ `ET_EXEC`, PIE, `PT_LOAD`, `PT_INTERP`, `argv`, `envp` và `auxv`. Với ảnh thử tích hợp, Makefile chép trình liên kết động musl, trình liên kết động glibc và `libc.so.6` từ máy biên dịch. Có thể đặt `MUSL_LOADER`, `GLIBC_LOADER` và `GLIBC` nếu các tệp nằm ở vị trí khác. Với rootfs ngoài, trình liên kết động và thư viện được lấy trực tiếp từ cây tệp của khách.

[Bộ xử lý syscall Linux](kernel/linux.c) thực hiện một phần ABI x86-64. [Chương trình thử ABI](tests/abi.c) kiểm tra `mmap` tệp theo offset, `mremap`, `statfs`, `statx`, `flock` qua `dup`, `prlimit64`, `getrandom`, khôi phục robust mutex sau `EOWNERDEAD` và hẹn giờ `ITIMER_REAL`. `SIGALRM` định kỳ ngắt `poll` với `EINTR`. [Log nhập rootfs](docs/imports.log) còn kiểm tra shebang, các điểm gắn ảo, đổi tên thư mục lồng nhau trong tmpfs và đọc tệp đang mở sau khi xóa.

**Windows.** [Trình nạp PE](kernel/pe.c) ánh xạ các section, áp dụng relocation `DIR64`, điền IAT theo tên hoặc ordinal và tạo PEB, TEB cùng thông tin TLS. Các DLL `ntdll.dll`, `kernel32.dll`, `user32.dll` và `msvcrt.dll` được biên dịch từ [mã nguồn của SF](runtime/). `ntdll.dll` chạy callback TLS và `DllMain` ở Ring 3. Các lệnh `syscall` của DLL đi vào [phân hệ NT trong kernel](kernel/nt.c) theo [bảng số dịch vụ của SF](include/nt_services.h). Kernel quản lý handle, tệp, bộ nhớ ảo, luồng, mutex, Registry và trạng thái cửa sổ. Các hàm Win32 gọi lại mã ứng dụng ở Ring 3.

## Kết quả kiểm thử

[Dòng cuối của `make -s -j8 test`](docs/suite.log) ghi `SF suite verified 180 checkpoints, 0 skipped cases`.

[Bản dựng sạch từ gói nguồn](docs/unprivileged.log) cũng đạt 180 checkpoint dưới UID/GID 65534 với `PATH=/usr/bin:/bin`. Cache ban đầu chỉ có năm archive và cây BusyBox. Cả sáu ảnh ext4 được tạo mới đều qua `e2fsck -fn`. `debugfs` xác nhận tệp `dbus-daemon-launch-helper` của Arch giữ mode `04110`, UID 0, GID 81. Hai tệp `shadow` và `gshadow` của Fedora giữ mode `0000`.

| Bộ thử | Checkpoint | Bằng chứng |
| --- | ---: | --- |
| Kernel gốc, ELF64 và PE32+ | 37 | [Serial từ BIOS tới khi PID 1 thoát](docs/serial.log) |
| Shell và TTY | 16 | [Pipeline, chuyển hướng, Ctrl-C và Ctrl-D](docs/shell.log) |
| Lưu trữ | 9 | [Ghi, đọc sau reboot và fsck trên ba loại ext](docs/storage.log) |
| Nhập rootfs và Linux ABI | 17 | [Thư mục, bốn dạng tar, UID/GID, quyền, hardlink, ảnh raw, VFS và ABI](docs/imports.log) |
| Sáu rootfs trong QEMU | 24 | [Ma trận bên dưới](#ma-trận-rootfs-amd64) |
| Socket | 5 | [Socket cục bộ, UDP và TCP](docs/sockets.log) |
| Mạng QEMU | 4 | [DHCP, ICMP, DNS và HTTP](docs/network.log) |
| Sáu rootfs với `sfrun` | 48 | [24 ptrace và 24 trap](#ma-trận-rootfs-amd64) |
| Tích hợp native dưới UID 65534 | 16 | [Bind, tiến trình con, HTTP, kiến trúc và ghi ảnh](docs/native.log) |
| Dùng chung ảnh ext4 | 4 | [QEMU → ptrace → trap → QEMU và fsck](docs/interop-suite.log) |
| **Tổng** | **180** | **0 ca bỏ qua** |

### Ma trận rootfs amd64

Mỗi ô kết quả liên kết tới log của bốn lệnh. Ba lệnh đầu là `uname -a`, `cat /etc/os-release` và `ls /`. Lệnh thứ tư xem phiên bản công cụ của distro. Rootfs BusyBox độc lập được tạo từ binary tĩnh, các symlink applet và `/etc/os-release` do bộ thử tạo. Rootfs này dùng `busybox --help` vì không có trình quản lý gói.

| Rootfs | Lệnh thứ tư và kết quả | SF trong QEMU | `sfrun` ptrace | `sfrun` trap |
| --- | --- | ---: | ---: | ---: |
| BusyBox tĩnh | `busybox --help` → 1.37.0 | [4/4](docs/qemu-busybox.log) | [4/4](docs/ptrace-busybox.log) | [4/4](docs/trap-busybox.log) |
| Alpine 3.21.3, musl | `apk --version` → 2.14.6 | [4/4](docs/qemu-alpine.log) | [4/4](docs/ptrace-alpine.log) | [4/4](docs/trap-alpine.log) |
| Debian 12 bookworm slim, glibc | `apt --version` → 2.6.2 | [4/4](docs/qemu-debian.log) | [4/4](docs/ptrace-debian.log) | [4/4](docs/trap-debian.log) |
| Ubuntu Base 24.04.4, glibc | `apt --version` → 2.8.3 | [4/4](docs/qemu-ubuntu.log) | [4/4](docs/ptrace-ubuntu.log) | [4/4](docs/trap-ubuntu.log) |
| Arch bootstrap 2026.12.01, glibc | `pacman --version` → 7.1.0 | [4/4](docs/qemu-arch.log) | [4/4](docs/ptrace-arch.log) | [4/4](docs/trap-arch.log) |
| Fedora 43 Minimal, glibc | `dnf --version` → dnf5 5.2.17.0 | [4/4](docs/qemu-fedora.log) | [4/4](docs/ptrace-fedora.log) | [4/4](docs/trap-fedora.log) |

Trong QEMU, `uname` nhận `Linux sf 6.1.0-sf` từ kernel SF. Với `sfrun`, nó nhận thông tin kernel của máy chủ. Bộ thử native hạ quyền xuống UID/GID 65534 nếu được khởi chạy bằng root. `-0` thay đổi kết quả truy vấn danh tính trong chương trình. [Bài thử bind](tools/native.py) kiểm tra chủ sở hữu tệp trên máy chủ vẫn là UID thường.

Trong sáu log QEMU trên, syscall duy nhất trả `ENOSYS` là `rseq` (334), chủ ý để libc dùng đường dự phòng. Alpine không phát sinh `ENOSYS` trong ma trận hoặc bài thử mạng. Các kết quả xác nhận bốn lệnh trên từng rootfs. Việc cài đặt, nâng cấp gói và khởi động đầy đủ các dịch vụ của distro chưa được kiểm chứng.

### Các kiểm tra gốc

- [PID 1 Linux](tests/init.c) và [ứng dụng Windows](tests/windows.c) đọc thanh ghi `CS` để kiểm tra đặc quyền Ring 3. PID 1 cũng kiểm tra mã thoát của từng tiến trình con.
- Dòng `vector=14 ... error=0x7` xuất hiện vì một tiến trình con cố ý ghi vào trang chỉ đọc. Tiến trình cha kiểm tra `SIGSEGV` rồi tiếp tục. Bộ thử còn đối chiếu số trang trống sau khi bỏ ánh xạ 5 MiB, sau hai lần `execve` với tệp bị cắt ngắn và sau 32 chu kỳ `fork`/`exit`/`wait`.
- [Bản PIE dùng musl](tests/dynamic.c) tạo và chờ một pthread, tranh chấp mutex và kiểm tra TLS riêng. Bộ thử tín hiệu kiểm tra `SA_SIGINFO`, `ucontext_t`, mặt nạ tín hiệu và `rt_sigreturn`.
- [client.exe](tests/client.c) nhập hàm của [plugin.dll](tests/plugin.def) chỉ theo ordinal 7. [DLL thử nghiệm](tests/plugin.c) xác nhận callback TLS chạy trước `DllMain`, dữ liệu của hai luồng độc lập và cả luồng lẫn tiến trình đều nhận thông báo khi thoát.
- [window.exe](examples/window.c) dùng `WinMain` với `-mwindows`. Nó nhận `exec` khi được PID 1 Linux gọi và chuỗi rỗng khi tự làm PID 1. `native.exe` kiểm tra đường dẫn khác hoa thường, Registry, chờ mutex, bảo vệ bộ nhớ, `WM_CREATE`, `WM_PAINT`, `DrawTextA`, `WM_DESTROY` và `MessageBoxA`.

## Giới hạn hiện tại

- **Kiến trúc.** Đã kiểm chứng QEMU PC x86-64 với BIOS, một CPU, VBE 640×480×32 và thiết bị virtio PCI dạng transitional. Chưa kiểm chứng trên phần cứng thật. `sfrun` cần Linux x86-64 có seccomp và backend mặc định cần `ptrace`. Cả hai chế độ từ chối ELF sai kiến trúc. [Ca thử ELF machine 183](docs/native.log) hướng dẫn chọn rootfs x86-64. Chưa hỗ trợ aarch64 hoặc Termux.
- **Tài nguyên của kernel SF.** Tối đa 24 tác vụ gồm cả luồng, 32 descriptor hoặc handle mỗi bảng, 2.048 nút VFS, stack người dùng 512 KiB và stack kernel 128 KiB. Đường dẫn tối đa 191 byte. `execve` nhận tối đa 16 đối số và 16 biến môi trường, mỗi chuỗi tối đa 511 byte, chưa tính byte NUL.
- **Linux ABI trong QEMU.** `mmap` hỗ trợ `MAP_PRIVATE` với giới hạn 64 MiB mỗi lần. Tệp trên đĩa được nạp toàn bộ khi đọc, tối đa 128 MiB và còn phụ thuộc RAM trống. `fork` sao chép trang. `prlimit64` cho thay đổi `RLIMIT_NOFILE` trong giới hạn hiện tại. Robust futex chưa có kế thừa ưu tiên. Các đồng hồ dựa vào PIT 100 Hz tính từ lúc boot. `getrandom` dùng bộ sinh giả ngẫu nhiên đơn giản. `/proc` và `/sys` mới cung cấp một phần giao diện Linux.
- **Hệ thống tệp.** Ảnh raw phải chứa trực tiếp hệ thống tệp ext. Trình đọc chưa xử lý bảng phân vùng của ảnh nguồn, SquashFS hay nhiều lớp OCI. Mã lwext4 hiện tắt journaling và xattr. `e2fsck` được kiểm tra sau khi tắt máy bình thường. Mỗi tệp tmpfs tối đa 64 KiB. `/tmp` của SF và Registry mất sau reboot.
- **Đĩa BIOS.** Vùng nạp kernel tối đa 512 KiB. Trình đọc ext2 trên đĩa BIOS hỗ trợ block trực tiếp và gián tiếp một cấp, giới hạn initramfs ở `(12 + 1024) × 4096 = 4.243.456` byte. Giới hạn này chỉ áp dụng cho initramfs. FAT32 trên đĩa BIOS chỉ đọc và hỗ trợ tên ngắn 8.3.
- **Mạng trong QEMU.** SF hỗ trợ IPv4 với tập con các tùy chọn socket Linux. Chưa hỗ trợ kết nối IPv6, phân mảnh hoặc ghép lại gói IP. Bài thử HTTP dùng BusyBox `wget` qua mạng user của QEMU.
- **Chạy trực tiếp.** `sfrun` dịch các syscall trong bảng amd64 và chia sẻ thiết bị, mạng, `/proc` và `/tmp` của máy chủ. Đây là lớp tương thích có quyền của tài khoản đang chạy. Backend `trap` dành riêng `SIGSYS`. Hai backend dùng descriptor 197 để giữ cấu hình khi `exec`. Với `--image`, dữ liệu được ghi lại khi kết thúc phiên. Việc đồng bộ bao phủ tệp thường, thư mục, symlink, hardlink, quyền cơ bản và mtime.
- **Windows.** Tối đa 12 module PE, kể cả EXE. API NT và Win32 mới bao phủ một phần. Chưa hỗ trợ PE 32-bit, export chuyển tiếp, SEH đầy đủ hoặc số syscall riêng của từng bản Windows. Đường dẫn và khóa Registry phía NT giới hạn ở ASCII. Các callback cửa sổ chạy đồng bộ. `MessageBoxA` vẽ lên framebuffer rồi trả về ngay.
