# Kiểm thử rootfs amd64

Sáu rootfs đạt **72/72 điểm** trong [lần dựng sạch](test.log). Mỗi ô dẫn tới đầu ra đầy đủ của bốn lệnh trên một rootfs. Hai backend `sfrun` chạy với UID/GID thật 65534 và tùy chọn `-0` cho guest.

| Rootfs | Phiên bản quan sát được | SF trong QEMU | `sfrun` ptrace | `sfrun` SIGSYS | `ENOSYS` trên SF |
| --- | --- | ---: | ---: | ---: | --- |
| BusyBox tĩnh | BusyBox v1.37.0 | [4/4](qemu-busybox.log) | [4/4](ptrace-busybox.log) | [4/4](sigsys-busybox.log) | `rseq` × 3 |
| Alpine 3.21.3 | apk-tools 2.14.6 | [4/4](qemu-alpine.log) | [4/4](ptrace-alpine.log) | [4/4](sigsys-alpine.log) | 0 |
| Debian 12 bookworm slim | apt 2.6.2 | [4/4](qemu-debian.log) | [4/4](ptrace-debian.log) | [4/4](sigsys-debian.log) | `rseq` × 5 |
| Ubuntu Base 24.04.4 LTS | apt 2.8.3 | [4/4](qemu-ubuntu.log) | [4/4](ptrace-ubuntu.log) | [4/4](sigsys-ubuntu.log) | `rseq` × 5 |
| Arch Linux bootstrap 2026.12.01 | Pacman v7.1.0 | [4/4](qemu-arch.log) | [4/4](ptrace-arch.log) | [4/4](sigsys-arch.log) | `rseq` × 5 |
| Fedora Linux 43 Container Image | dnf5 5.2.17.0 | [4/4](qemu-fedora.log) | [4/4](ptrace-fedora.log) | [4/4](sigsys-fedora.log) | `rseq` × 5 |

## Phương pháp

[Bộ thử](../tools/distros.py) chạy `/bin/sh -c` với `uname -a && cat /etc/os-release && ls /` rồi nối lệnh thứ tư bằng `&&`. Lệnh cuối là `busybox --help`, `apk --version`, `apt --version`, `pacman --version` hoặc `dnf --version` tùy rootfs. BusyBox in phiên bản trên dòng đầu của `--help`. Cây BusyBox tối thiểu do bộ thử tạo, gồm binary tĩnh, các symlink applet, thư mục cơ bản và `/etc/os-release`.

Mỗi lần chạy phải trả mã 0, có `Linux` và `x86_64` trong kết quả `uname`, đúng `ID` của rootfs, có `bin` và `etc` trong danh sách thư mục và có dòng phiên bản. QEMU còn phải ghi nhận PID 1 vào Ring 3 và thoát thành công. Các số phiên bản trong bảng trùng khớp trên cả ba cách chạy. Thử nghiệm dừng ở truy vấn phiên bản trình quản lý gói.

```sh
make -s -j8 test-distros
make -s -j8 test-ptrace
make -s -j8 test-sigsys
```

- QEMU 10.2.1 chạy TCG, `-cpu max`, một CPU, 384 MiB RAM, virtio-blk và virtio-net. SF trả `Linux sf 6.1.0-sf` qua `uname`. Các ảnh ext4 được tạo mới từ nguồn đã lưu trong `SF_CACHE` sau `make clean`. `OPTIONS=sf.strace=1` ghi từng lần lỗi và tổng số khi PID 1 thoát. Tổng hợp khớp với 23 dòng syscall, tất cả đều là số 334, tức `rseq`.
- `sfrun` chạy trực tiếp trên host Linux x86-64 và trả chuỗi `uname` của host. Đầu vào là thư mục BusyBox hoặc archive nguồn của từng distro. GNU tar báo bỏ qua `LIBARCHIVE.xattr.security.capability` của Arch. Cấu hình lwext4 của SF tắt xattr.
- [URL và SHA256 của năm archive](../tools/distros.py) được lưu cùng mã nguồn. Fedora dùng layer duy nhất của ảnh OCI, có SHA256 `859b9c41f57c90103c545a62cea9153c7b6b158cb603f844bbca822b5dda1f29`. BusyBox tĩnh từ gói Ubuntu `1:1.37.0-7ubuntu1` ở lần thử này có SHA256 `df12634c17fcdca839ae5dc47d7627b7558511f7645de7c99ccf097a0f28ed5b`.

## Trình nạp thực tế trong QEMU

| Rootfs | Đường dẫn sau khi giải symlink |
| --- | --- |
| BusyBox | Liên kết tĩnh, không có `PT_INTERP` |
| Alpine | `/lib/ld-musl-x86_64.so.1` |
| Debian, Ubuntu | `/usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2` |
| Arch | `/usr/lib/ld-linux-x86-64.so.2` |
| Fedora | `/usr/lib64/ld-linux-x86-64.so.2` |

## Cài gói Ubuntu trên SFOS

[SFOS](https://github.com/assnssters/sfos) dùng Ubuntu Base 24.04.4 LTS và có cấu hình APT riêng. `make test-apt` chạy trong QEMU với SF Kernel, RAM 896 MiB và một volume ext4 ghi được. [Log APT](https://github.com/assnssters/sfos/blob/v1.1.0/docs/apt.log) ghi hai lần boot, cài `hello`, `bc`, `file` cùng các phụ thuộc và kiểm tra lại sau khi khởi động. [Ảnh VGA](https://github.com/assnssters/sfos/blob/v1.1.0/docs/sfos.png) cho thấy kết quả cài gói tại dấu nhắc `sfos#`. [Thử nghiệm bổ sung](https://github.com/assnssters/sfos/blob/v1.1.0/docs/apt-tools.log) cài `curl`, `wget`, `nano` và tải cùng tệp qua hai chương trình HTTP.

## Các thử nghiệm dùng Alpine ngoài ma trận

- [Docker Engine 27.5.1](docker-source.log) xuất container Alpine 3.21.3 thành tar phẳng 8.122.368 byte. [Cả ba cách chạy](docker-export.log) đọc được `/.dockerenv`, chạy bốn lệnh và trả về `apk-tools 2.14.6`. SHA256 của archive trước và sau khi chuyển từ máy ảo Linux khớp nhau.
- [Mạng trong QEMU](network.log) nhận DHCP, phân giải `probe.sf.test` thành `10.0.2.2`, nhận 1/1 gói ICMP và tải đúng 38 byte HTTP bằng `wget`. [Hai phiên native](native.log) cũng tải đúng nội dung ngẫu nhiên qua TCP của host.
- [Kiểm thử liên thông](interop.log) tạo tệp và symlink trong phiên ptrace. QEMU tự chọn shell, chạy script qua `#!`, nối thêm dữ liệu và xóa script. SIGSYS đọc lại đúng hai dòng qua symlink. `e2fsck -fn` trả mã 0.
