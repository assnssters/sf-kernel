from pathlib import Path
import struct
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory
from fat import create_volume

boot, kernel, archive, image = map(Path, sys.argv[1:])
if boot.stat().st_size != 512 or kernel.stat().st_size > 512 * 1024:
    sys.exit('Boot sector or kernel exceeds BIOS staging area')
if archive.stat().st_size > 64 * 1024 * 1024:
    sys.exit('Boot archive exceeds 64 MiB')
# Retain the original 8 MiB partition for small guests. Reserve room for
# metadata and indirect blocks when embedding larger application bundles.
blocks = max(2048, (archive.stat().st_size + 4095) // 4096 + 1024)
with TemporaryDirectory(dir=image.parent) as stage:
    root = Path(stage) / 'volume'
    shutil.copytree('tests/disk', root)
    (root / 'boot').mkdir()
    shutil.copyfile(archive, root / 'boot/initramfs.cpio')
    ext2 = Path(stage) / 'volume.ext2'
    subprocess.run(['mke2fs', '-q', '-F', '-t', 'ext2', '-b', '4096', '-I', '256',
                    '-d', root, ext2, str(blocks)], check=True)
    fat = Path(stage) / 'volume.fat'
    create_volume(fat)
    # An existing QEMU snapshot may still be using the old boot disk.
    disk = Path(stage) / 'disk.img'
    with disk.open('wb') as out:
        mbr = bytearray(boot.read_bytes())
        struct.pack_into('<I', mbr, 458, blocks * 8)
        struct.pack_into('<I', mbr, 470, 2048 + blocks * 8)
        out.write(mbr)
        out.write(kernel.read_bytes())
        out.seek(1024 * 1024)
        out.write(ext2.read_bytes())
        with fat.open('rb') as src:
            shutil.copyfileobj(src,out)
    disk.replace(image)
