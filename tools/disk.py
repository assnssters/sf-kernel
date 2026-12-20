"""Build the BIOS disk, optionally with a writable root on the same medium."""
import argparse
from pathlib import Path
import struct
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
import rootfs

parser = argparse.ArgumentParser(description=__doc__)
for name in ('boot', 'kernel', 'archive', 'image'):
    parser.add_argument(name, type=Path)
parser.add_argument('--root', type=Path, help='ext filesystem, compressed ext4, directory or tar')
parser.add_argument('--plasma', type=Path, nargs=2, metavar=('DIST', 'STAGE'))
parser.add_argument('--xfce', type=Path, nargs=2, metavar=('DIST', 'STAGE'))
args = parser.parse_args()
if (args.plasma or args.xfce) and not args.root:
    parser.error('--plasma/--xfce requires --root')
boot, kernel, archive, image = args.boot, args.kernel, args.archive, args.image
if image.exists() and (not image.is_file() or any(image.samefile(p) for p in
                       (boot, kernel, archive, args.root) if p and p.exists())):
    parser.error('choose a separate output image file')
if args.root and (image.exists() or image.is_symlink()):
    parser.error('raw output already exists, choose a fresh RAW_IMAGE to preserve its data')
image.parent.mkdir(parents=True, exist_ok=True)
if boot.stat().st_size != 512 or kernel.stat().st_size > 512 * 1024:
    sys.exit('Boot sector or kernel exceeds BIOS staging area')
if archive.stat().st_size > 64 * 1024 * 1024:
    sys.exit('Boot archive exceeds 64 MiB')
# Retain the original 8 MiB partition for small guests. Reserve room for
# metadata and indirect blocks when embedding larger application bundles.
blocks = max(2048, (archive.stat().st_size + 4095) // 4096 + 1024)
with TemporaryDirectory(dir=image.parent) as stage:
    root = Path(stage) / 'volume'
    (root / 'boot').mkdir(parents=True)
    shutil.copyfile(archive, root / 'boot/initramfs.cpio')
    ext2 = Path(stage) / 'volume.ext2'
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '4096', '-I', '256',
                    '-d', root, ext2, str(blocks)], check=True)
    fat = Path(stage) / 'volume.fat'
    subprocess.run(['mkfs.fat', '-C', '-F', '32', '-s', '1', '-n', 'SF', fat, '40960'],
                   check=True, stdout=subprocess.DEVNULL)
    first = 2048 + blocks * 8
    if args.root:
        volume = args.root
        if args.plasma:
            volume = Path(stage) / 'plasma.ext4'
            subprocess.run([sys.executable, Path(__file__).with_name('plasma_image.py'),
                            args.root, volume, *args.plasma], check=True)
        elif args.xfce:
            volume = Path(stage) / 'xfce.ext4'
            subprocess.run([sys.executable, Path(__file__).with_name('xfce_image.py'),
                            args.root, volume, *args.xfce], check=True)
        elif not rootfs.raw(volume):
            volume = Path(stage) / 'root.ext4'
            rootfs.create(args.root, volume)
        size = volume.stat().st_size
        start = (first + fat.stat().st_size // 512 + 2047) & ~2047
        if size % 512 or size // 512 + start > 0xffffffff:
            parser.error('root must fit the MBR and use whole 512-byte sectors')
        subprocess.run(['e2fsck', '-fn', volume], check=True)
    # An existing QEMU snapshot may still be using the old boot disk.
    disk = Path(stage) / 'disk.img'
    with disk.open('wb') as out:
        mbr = bytearray(boot.read_bytes())
        struct.pack_into('<I', mbr, 458, blocks * 8)
        struct.pack_into('<I', mbr, 470, first)
        if args.root:
            mbr[440:444] = b'SFR1'
            struct.pack_into('<B3sB3sII', mbr, 478, 0, b'\xfe\xff\xff', 0x83,
                             b'\xfe\xff\xff', start, size // 512)
        out.write(mbr)
        out.write(kernel.read_bytes())
        out.seek(1024 * 1024)
        out.write(ext2.read_bytes())
        with fat.open('rb') as src:
            shutil.copyfileobj(src,out)
        if args.root:
            out.seek(start * 512)
            with volume.open('rb') as src:
                while data := src.read(1024 * 1024):
                    if data.count(0) == len(data):
                        out.seek(len(data), 1)
                    else:
                        out.write(data)
            if out.tell() != start * 512 + size:
                sys.exit('root size changed during packaging')
            out.truncate()
    if args.root:
        image.hardlink_to(disk)
        print(f'{image}  {image.stat().st_size} bytes, writable root at LBA {start}')
    else:
        disk.replace(image)
