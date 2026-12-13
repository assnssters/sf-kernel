# SF kernel x86-64

SF Kernel **v0.1.0** chạy rootfs Linux **amd64** dùng musl hoặc glibc trong QEMU. Dùng `make shell` để vào shell tích hợp hoặc `make boot ROOTFS=…` để mở shell của bản phân phối.

Kernel viết bằng C freestanding và GNU assembly, khởi động qua BIOS. Nó chọn ABI theo nội dung tệp và chạy cả **ELF64 Linux** lẫn **PE32+ Windows** ở Ring 3. Hai ABI dùng chung bộ lập lịch, bộ nhớ và VFS. `make shell` mở `sfsh` làm PID 1, có thể gọi cả chương trình Linux và Windows từ cùng một dòng lệnh.

[Kết quả sáu rootfs trên QEMU](docs/distros.md) · [Log kiểm thử](docs/test.log) · [Ảnh WinMain](docs/winmain.png)

## Bản phát hành

[Tải v0.1.0](https://github.com/assnssters/sf-kernel/releases/tag/v0.1.0) để dùng ảnh đĩa đã dựng. Giải nén gói `sf-kernel-v0.1.0-x86_64.tar.gz`, vào thư mục vừa tạo và chạy `./run.sh` để mở `sfsh` hoặc `./run.sh test` để chạy 37 kiểm tra gốc. Hai lệnh cần QEMU x86-64 và Python 3 trên máy chủ.

![sfsh nhận lệnh từ bàn phím PS/2 trong QEMU](docs/sfsh.png)

## Biên dịch và chạy thử

Trên Debian hoặc Ubuntu x86-64, dùng GNU Make ≥ 4.3, Python ≥ 3.11 và GNU tar. Các lệnh dưới đây cài công cụ cho cả hai ABI và các bài thử.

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
| `make shell-screenshot` | Gõ lệnh bằng PS/2 qua QMP, lưu `build/sfsh.png` và `build/shell-capture.log` |
| `make -s -j8 test` | Chạy bộ thử gốc và các kiểm tra mở rộng, lưu log trong `build/` |
| `make screenshot` | Tạo `build/window.png` và `build/capture.log` |
| `make gui` | Mở cửa sổ QEMU, giữ hình cuối sau khi PID 1 thoát |
| `make clean` | Xóa `build/`, giữ cache rootfs ngoài `build/` |

QEMU chạy TCG với `-cpu max`, một CPU, RAM 128 MiB mặc định và 384 MiB khi boot rootfs ngoài. Các đích kiểm thử và chụp ảnh chạy được trên máy không có màn hình. Để dùng `make gui`, `make shell-gui` hoặc `make app-gui`, cần phiên đồ họa và QEMU có GTK hoặc SDL. Trên Ubuntu có thể cài thêm `qemu-system-gui`.

## Khởi động rootfs Linux trong QEMU

Ví dụ dùng Alpine minirootfs 3.21.3. Sau khi chạy ma trận kiểm thử, có thể dùng luôn tệp `sf-alpine.tar.gz` trong `${SF_CACHE:-$HOME/.cache/sf-kernel}`.

```sh
curl -fL https://dl-cdn.alpinelinux.org/alpine/v3.21/releases/x86_64/alpine-minirootfs-3.21.3-x86_64.tar.gz -o alpine.tar.gz
make boot ROOTFS=alpine.tar.gz CMD=/bin/sh
make boot ROOTFS=alpine.tar.gz OPTIONS=sf.strace=1 \
    CMD="/bin/sh -c 'uname -a && cat /etc/os-release && ls / && apk --version'"
```

[`tools/mkrootfs.sh`](tools/mkrootfs.sh) nhận thư mục, tar phẳng, `.tar.gz`, `.tar.xz`, `.tar.zst`, tar từ `docker export` hoặc ảnh raw chứa trực tiếp ext2/3/4. Công cụ dùng `mke2fs -d` cho cây tệp và tự dùng `fakeroot` nếu có khi người dùng thường nhập archive. `fakeroot` giúp giữ UID, GID và mode đặc biệt của tệp, nhất là với Arch. `--fs ext2`, `--fs ext3` hoặc `--fs ext4` chọn định dạng khi tạo ảnh mới. Với ảnh raw, công cụ sao chép hệ thống tệp sẵn có.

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

## Từ BIOS đến user space

1. [Boot sector](arch/x86_64/boot.S) dài 512 byte. BIOS nạp nó ở `0x7c00`. Bootloader đọc kernel từ LBA 1, lấy bản đồ RAM E820, thiết lập video VBE và chuyển sang protected mode.
2. [Mã khởi động](arch/x86_64/entry.S) tạo bảng trang, bật long mode, NX và `syscall`, đặt stack rồi gọi [`kernel_main`](kernel/main.c). Kernel thiết lập GDT, TSS, IDT, PIC và PIT 100 Hz.
3. [Bộ nhớ](kernel/memory.c) dùng bitmap trang vật lý 4 KiB, heap có tách và gộp khối, cùng bảng trang riêng cho từng không gian địa chỉ. `fork` sao chép các trang người dùng. `munmap` thu hồi cả bảng trang rỗng.
4. [VFS](kernel/vfs.c) mở hai phân vùng qua IDE, đọc `/boot/initramfs.cpio` từ ext2 và giải nén định dạng `newc`. Ảnh nội bộ chứa `/init` cùng các thư viện. Với rootfs ngoài, archive chứa `.sfroot` mang lệnh và tùy chọn boot, còn các tệp thực thi nằm trên volume ext riêng.
5. [`run_init`](kernel/task.c) mở ba descriptor console, nạp chương trình PID 1 và dùng `iretq` để vào Ring 3. Bộ lập lịch round-robin lưu và phục hồi thanh ghi, trạng thái FPU/SSE, FS, GS và bảng trang. Các tác vụ có thể chờ bằng futex, mutex, bộ đếm thời gian hoặc chờ tác vụ khác kết thúc.

| Vị trí trên ảnh | Nội dung | Truy cập trong máy ảo |
| --- | --- | --- |
| LBA 0 và vùng trước phân vùng đầu | MBR, `build/kernel.bin` và vùng đệm | BIOS đọc lúc khởi động |
| LBA 2048, 8 MiB | ext2, block 4096 byte, chứa initramfs và các tệp thử | `/disk`, chỉ đọc |
| LBA 18432, 40 MiB | FAT32, tệp `CHAIN.TXT` nằm ở hai cụm 3 và 5 | `/fat`, chỉ đọc |

`build/kernel.elf` giữ symbol và thông tin gỡ lỗi. `build/kernel.bin` là phần mã nhị phân mà bootloader nạp. [Công cụ đóng gói](tools/disk.py) tạo cả hai hệ thống tệp trực tiếp trong tệp ảnh, không cần mount trên máy biên dịch.

## Hai ABI trên cùng kernel

**Linux.** [Trình nạp ELF](kernel/exec.c) hỗ trợ `ET_EXEC`, PIE, `PT_LOAD`, `PT_INTERP`, `argv`, `envp` và `auxv`. Với ảnh nội bộ, Makefile chép trình liên kết động musl, trình liên kết động glibc và `libc.so.6` từ máy biên dịch. Có thể đặt `MUSL_LOADER`, `GLIBC_LOADER` và `GLIBC` nếu các tệp nằm ở vị trí khác. Rootfs ngoài dùng loader và thư viện của chính nó. [Bộ xử lý syscall Linux](kernel/linux.c) thực hiện một phần ABI x86-64 cho tệp, bộ nhớ, tiến trình, luồng, tín hiệu, thời gian và mạng.

**Windows.** [Trình nạp PE](kernel/pe.c) ánh xạ các section, áp dụng relocation `DIR64`, điền IAT theo tên hoặc ordinal và tạo PEB, TEB cùng thông tin TLS. Các DLL `ntdll.dll`, `kernel32.dll`, `user32.dll` và `msvcrt.dll` được biên dịch từ [mã nguồn của SF](runtime/). `ntdll.dll` chạy callback TLS và `DllMain` ở Ring 3. Các lệnh `syscall` của DLL đi vào [phân hệ NT trong kernel](kernel/nt.c) theo [bảng số dịch vụ của SF](include/nt_services.h). Kernel quản lý handle, tệp, bộ nhớ ảo, luồng, mutex, Registry và trạng thái cửa sổ. Các hàm Win32 gọi lại mã ứng dụng ở Ring 3.

![Ảnh VGA sau khi native.exe gọi MessageBoxA](docs/window.png)

## Chạy lại bộ kiểm thử

```sh
make clean
make -s -j8 test
make -s -j8 screenshot app-screenshot APP=build/root/bin/window.exe
```

[Công cụ chuẩn bị rootfs](tools/distros.py) dùng BusyBox tĩnh trên máy hoặc tải gói `busybox-static` bằng APT. Lần đầu, công cụ tải năm archive còn lại, kiểm tra SHA256 và tạo ảnh ext4 cho QEMU. Nếu thiếu nguồn hoặc sai checksum, ma trận báo lỗi. Cache mặc định ở `~/.cache/sf-kernel`, có thể đổi bằng `SF_CACHE`. Lần đo này cache dùng khoảng 1,3 GiB. Cần thêm chỗ trống cho `build/`, các bản sao và cây giải nén tạm. Để kiểm tra lại bước tạo ảnh, dùng cache mới chỉ chứa nguồn hoặc đặt `SF_CACHE` đến thư mục trống có quyền ghi.

### Bằng chứng kiểm thử

Lần dựng sạch với `make -s -j8 test` đạt **108/108 điểm**. [Log tổng](docs/test.log) ghi lại kết quả từng bộ thử. Ma trận QEMU đạt 24/24 trên BusyBox, Alpine, Debian, Ubuntu, Arch và Fedora.

| Bộ thử | Số điểm kiểm tra | Bằng chứng |
| --- | ---: | --- |
| Kernel, ELF, PE, bộ nhớ, luồng, tín hiệu | 37 | [Serial](docs/serial.log), [VGA](docs/capture.log) |
| `test-shell` và `shell-screenshot` | 16 + 2 | [Serial qua PTY](docs/shell.log), [PS/2 và VGA](docs/shell-capture.log) |
| `test-storage` | 15 | [ext2/ATA, ext3 và ext4/virtio qua hai lần boot](docs/storage.log) |
| `test-formats` | 6 | [Thư mục, tar, gzip, xz, zstd, raw](docs/formats.log) |
| `test-distros` | 24 | [Sáu rootfs, bốn lệnh trên mỗi rootfs](docs/distros.md) |
| `test-net` | 8 | [Socket, DHCP, DNS, ping, HTTP](docs/network.log) |

Trong 37 điểm kiểm tra gốc, PID 1 dùng musl tĩnh gọi `fork` và `execve` để chạy lần lượt các chương trình ELF và PE. Chương trình Windows cuối cùng ghi `win32` vào `\Device\HarddiskVolume1\Tmp\Shared.txt`. PID 1 đọc lại đúng 5 byte từ `/tmp/shared.txt` trước khi báo thành công.

- [PID 1 Linux](tests/init.c) và [ứng dụng Windows](tests/windows.c) đọc thanh ghi `CS` để kiểm tra đặc quyền Ring 3. PID 1 cũng kiểm tra mã thoát của từng tiến trình con.
- Dòng `vector=14 ... error=0x7` xuất hiện vì một tiến trình con cố ý ghi vào trang chỉ đọc. Tiến trình cha kiểm tra `SIGSEGV` rồi tiếp tục. Bộ thử còn đối chiếu số trang trống sau khi bỏ ánh xạ 5 MiB, sau hai lần `execve` với tệp bị cắt ngắn và sau 32 chu kỳ `fork`/`exit`/`wait`.
- [Bản PIE dùng musl](tests/dynamic.c) tạo và chờ một pthread, tranh chấp mutex và kiểm tra TLS riêng. Bộ thử tín hiệu kiểm tra `SA_SIGINFO`, `ucontext_t`, mặt nạ tín hiệu và `rt_sigreturn`.
- [client.exe](tests/client.c) nhập hàm của [plugin.dll](tests/plugin.def) chỉ theo ordinal 7. [DLL thử nghiệm](tests/plugin.c) xác nhận callback TLS chạy trước `DllMain`, dữ liệu của hai luồng độc lập và cả luồng lẫn tiến trình đều nhận thông báo khi thoát.
- [window.exe](examples/window.c) dùng `WinMain` với `-mwindows`. Nó nhận `exec` khi được PID 1 Linux gọi và chuỗi rỗng khi tự làm PID 1. `native.exe` kiểm tra đường dẫn khác hoa thường, Registry, chờ mutex, bảo vệ bộ nhớ, `WM_CREATE`, `WM_PAINT`, `DrawTextA`, `WM_DESTROY` và `MessageBoxA`.

## Giới hạn hiện tại

- Đã kiểm chứng trên QEMU PC x86-64, BIOS, một CPU, IDE, virtio PCI kiểu legacy và VBE 640×480×32. Chưa kiểm chứng trên phần cứng thật. Kernel có 24 vị trí cho tiến trình và luồng, 32 descriptor hoặc handle mỗi bảng, stack người dùng 512 KiB và 2.048 nút VFS. Đường dẫn tối đa 191 byte, tối đa 16 đối số và 16 biến môi trường, mỗi chuỗi tối đa 511 byte chưa tính NUL.
- Các syscall Linux, dịch vụ NT và hàm xuất từ DLL mới bao phủ một phần API. Tệp ELF cần đủ thư viện trong rootfs. Ứng dụng PE cần các DLL và hàm import tương thích. Chưa hỗ trợ PE 32-bit, export chuyển tiếp, SEH đầy đủ hoặc số syscall trực tiếp của từng bản Windows. Tối đa 12 module PE, kể cả EXE.
- Ma trận kiểm tra việc chạy shell, tiện ích và in phiên bản trình quản lý gói. Cài đặt gói, khởi động toàn bộ dịch vụ hệ thống và `systemd` chưa được kiểm chứng. Kernel chỉ hỗ trợ `mmap` riêng tư, tối đa 64 MiB mỗi lần. Mạng SF hiện dùng IPv4, `AF_UNIX` hỗ trợ cặp socket stream. Kiểm tra DNS và HTTP dùng máy chủ cục bộ.
- Bộ đọc ext2 của đĩa BIOS giới hạn initramfs ở `(12 + 1024) × 4096 = 4.243.456` byte. FAT32 hỗ trợ tên ngắn 8.3. Giới hạn này của initramfs không áp dụng cho volume rootfs ngoài. Mỗi tệp tmpfs tối đa 64 KiB. Dữ liệu tmpfs và Registry mất khi khởi động lại.
- SF dùng [lwext4](third_party/lwext4/LICENSE) tại `b2d8fe025940cf4091fc40334aedd64d56034cdc`, tắt journaling và xattr. Ảnh ext4 mới được tạo với `^metadata_csum_seed,^orphan_file`. Bộ thử kiểm tra tắt máy bình thường và `e2fsck -fn`. Độ bền khi mất điện chưa được kiểm tra.
- Tên đường dẫn và khóa Registry phía NT giới hạn ở ASCII. Các callback cửa sổ chạy đồng bộ. `MessageBoxA` vẽ lên framebuffer rồi trả về ngay, chưa có tương tác chuột hoặc bàn phím.
