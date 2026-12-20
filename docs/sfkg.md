# SF package formats: `.sfkg` and `.sfbdl`

`.sfkg` is the kernel package (a small indexed archive of files and
directories). `.sfbdl` is the boot descriptor that tells the kernel where to
find the kernel image, the initial ramdisk and the command line. Both use the
same container layout, so one reader (`kernel/sfpkg.c`) and one writer
(`tools/sfpkg.py`) handle both.

All integers are **little-endian**. All offsets are byte offsets from the
start of the file. The format is deliberately simple so a freestanding kernel
can parse it with pointer casts and bounds checks, with no allocation.

## 1. Container layout

```
 offset             size              contents
 0                  64                header
 64                 48 * entries      member table
 table_offset+       strings_size      string table (UTF-8 member names)
 data_offset        ...               member data, each member 16-byte aligned
 total_size                           end of file
```

The data area starts at the first 16-byte boundary at or after the end of the
string table. Every member's data is padded with zero bytes to a 16-byte
boundary, so a member's payload can be mapped or copied page-aligned.

### 1.1 Header (64 bytes)

| Offset | Size | Field          | Meaning                                                     |
|-------:|-----:|----------------|-------------------------------------------------------------|
| 0      | 4    | `magic`        | `SFKG` (`.sfkg`) or `SFBD` (`.sfbdl`)                        |
| 4      | 2    | `version`      | Format version, currently `1`                                |
| 6      | 2    | `header_size`  | Size of this header, currently `64`                          |
| 8      | 4    | `flags`        | Header flags; must be `0` in version 1                       |
| 12     | 4    | `entries`      | Number of members in the table                              |
| 16     | 8    | `total_size`   | Whole file size in bytes                                    |
| 24     | 4    | `table_offset` | Offset of the member table, always `64`                      |
| 28     | 4    | `table_size`   | `entries * 48`                                              |
| 32     | 4    | `strings_offset` | Offset of the string table, `64 + table_size`              |
| 36     | 4    | `strings_size` | Size of the string table in bytes                            |
| 40     | 4    | `data_offset`  | Offset of the first member's data, 16-byte aligned           |
| 44     | 4    | `header_crc`   | CRC-32 (IEEE) of bytes 0..47 with this field zeroed          |
| 48     | 16   | `reserved`     | Zero                                                         |

### 1.2 Member (48 bytes, one per entry)

| Offset | Size | Field          | Meaning                                                     |
|-------:|-----:|----------------|-------------------------------------------------------------|
| 0      | 4    | `name_offset`  | Offset of the name inside the string table                  |
| 4      | 2    | `name_length`  | Name length in bytes (no NUL terminator is stored)          |
| 6      | 2    | `type`         | `1` = file, `2` = directory                                  |
| 8      | 4    | `mode`         | Unix permission bits, for example `0644` or `0755`          |
| 12     | 4    | `data_offset`  | Offset of this member's data in the file                    |
| 16     | 8    | `size`         | Data size in bytes, excluding alignment padding             |
| 24     | 4    | `crc`          | CRC-32 (IEEE) of the member data                             |
| 28     | 4    | `flags`        | Member flags; must be `0` in version 1                       |
| 32     | 16   | `reserved`     | Zero                                                         |

Names live in the string table, so several members can point at the same
entry; member names must still be unique within one container. Names are
relative, `/`-separated paths such as `initramfs.cpio` or `boot/vmlinuz`.

### 1.3 Validity rules

A reader accepts a container only when all of these hold:

1. `magic` is `SFKG` or `SFBD`, `version` is `1`, `header_size` is `64`,
   `flags` is `0`.
2. `total_size` equals the file size.
3. `header_crc` matches the header with the CRC field zeroed.
4. `table_offset >= 64` (the tool writes exactly `64`) and `table_size` is
   `entries * 48`; the table fits.
5. `strings_offset >= table_offset + table_size` and the string table fits.
6. `data_offset >= strings_offset + strings_size`, is 16-byte aligned and fits.
7. Each member name is in bounds, unique and non-empty; `type` is `1` or `2`;
   `flags` is `0`.
8. Each member's data is in bounds, 16-byte aligned and does not overlap the
   previous member.
9. Each member's `crc` matches its data. Directories have `size` 0.

The kernel checks the magic, version, header size, `total_size`, the table
and string bounds and the bounds of the member it looks up. It does not verify
CRCs; `tools/sfpkg.py verify` checks every rule above, including CRCs.

## 2. `.sfkg` kernel package

A `.sfkg` is a general archive: the kernel, modules, firmware, an initramfs,
and so on. The kernel's `sfpkg_boot` reader looks up a member named
`initramfs.cpio` and passes its bytes to the cpio unpacker. Convention:

| Member             | Type | Purpose                                            |
|--------------------|------|-----------------------------------------------------|
| `initramfs.cpio`   | file | SVR4 newc archive used as the initramfs (required)   |
| `kernel/...`       | file | Kernel or module payloads                          |
| `modules/...`      | file | Loadable modules                                   |
| `firmware/...`     | file | Firmware blobs                                     |

`tools/sfpkg.py pack kg` refuses to write a package without
`initramfs.cpio`.

## 3. `.sfbdl` boot descriptor

A `.sfbdl` is stored at `boot/initramfs.sfbdl` on the boot partition. The
kernel reads it first and falls back to `boot/initramfs.cpio` when it is
absent, so the BIOS raw-image flow keeps working without a descriptor.

| Member             | Type | Purpose                                              |
|--------------------|------|-------------------------------------------------------|
| `initramfs.cpio`   | file | Initramfs bytes, inline                             |
| `package`          | file | Path of a `.sfkg` on the boot volume (an alternative) |
| `cmdline`          | file | Boot command line, whitespace separated              |
| `kernel`           | file | Kernel image path or bytes (for loaders)             |
| `layout`           | file | Disk layout, see below                              |

Exactly one of `initramfs.cpio` and `package` is required. When `package` is
present it is a relative path of printable ASCII shorter than 192 bytes; the
kernel reads that file and looks up `initramfs.cpio` inside it.

`cmdline` is applied after the initramfs is unpacked and only when the archive
is an external root (starts with `/.sfroot`). It overrides the `/.sfroot`
contents: each whitespace-separated token becomes one NUL-terminated argument,
at most 64 arguments, each shorter than 512 bytes and the whole line shorter
than 4096 bytes.

`layout` describes the disk for a boot loader. It is optional and ignored by
the current kernel; tools may store it as text, one `key=value` per line:

```
kernel_lba=2048
initrd_lba=4096
root_lba=8192
root_sectors=262144
console=ttyS0
```

## 4. Example

A descriptor holding a 768-byte initramfs and the command line
`sf.quiet=1 /bin/sh`, built with:

```
python3 -c "open('/tmp/opencode/sfpkg/initramfs.cpio','wb').write(bytes(range(256))*3)"
python3 tools/sfpkg.py pack bdl /tmp/opencode/sfpkg/sample.sfbdl \
    initramfs.cpio=/tmp/opencode/sfpkg/initramfs.cpio \
    --cmdline 'sf.quiet=1 /bin/sh'
```

The hexdumps below use `od -A d -t x1z` (decimal offsets).

Header:

```
0000000 53 46 42 44 01 00 40 00 00 00 00 00 02 00 00 00  >SFBD..@.........<
0000016 e0 03 00 00 00 00 00 00 40 00 00 00 60 00 00 00  >........@...`...<
0000032 a0 00 00 00 15 00 00 00 c0 00 00 00 49 1d 08 c3  >............I...<
0000048 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00  >................<
```

- `53 46 42 44` = `SFBD`, `01 00` = version 1, `40 00` = header size 64.
- `02 00 00 00` = 2 members, `e0 03` = total size 992.
- `40 00 00 00` = table at 64, `60 00 00 00` = table size 96 (2 * 48).
- `a0 00 00 00` = strings at 160, `15 00 00 00` = 21 bytes.
- `c0 00 00 00` = data at 192, `49 1d 08 c3` = header CRC.

Member 0 (`initramfs.cpio`, data at 192, size 768):

```
0000064 00 00 00 00 0e 00 01 00 a4 01 00 00 c0 00 00 00  >................<
0000080 00 03 00 00 00 00 00 00 2a df c0 b0 00 00 00 00  >........*.......<
```

Member 1 (`cmdline`, data at 960, size 18):

```
0000112 0e 00 00 00 07 00 01 00 24 01 00 00 c0 03 00 00  >........$.......<
0000128 12 00 00 00 00 00 00 00 e1 d2 d7 1b 00 00 00 00  >................<
```

String table (offset 160): `initramfs.cpio` then `cmdline`:

```
0000160 69 6e 69 74 72 61 6d 66 73 2e 63 70 69 6f 63 6d  >initramfs.cpiocm<
0000176 64 6c 69 6e 65 00 00 00 00 00 00 00 00 00 00 00  >dline...........<
```

## 5. Tool

`tools/sfpkg.py` needs only the Python standard library:

```
python3 tools/sfpkg.py pack bdl out.sfbdl NAME=PATH ... [--cmdline TEXT] [--package PATH]
python3 tools/sfpkg.py pack kg  out.sfkg  NAME=PATH ...
python3 tools/sfpkg.py list out.sfkg
python3 tools/sfpkg.py unpack out.sfkg DESTINATION [--member NAME]
python3 tools/sfpkg.py verify out.sfkg
python3 tools/sfpkg.py selftest
```

`pack` reads each `NAME=PATH` entry from disk (`--base` sets the base for
relative paths). `unpack` refuses names that are absolute or contain `..`.
`verify` checks structure and CRCs, and `selftest` packs, unpacks and
corrupts a synthetic image to prove that both round trips and detection work.
