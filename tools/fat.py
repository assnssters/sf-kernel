"""Put a two-cluster, noncontiguous test file on an empty FAT32 volume."""
import struct
import subprocess


def create_volume(path):
    subprocess.run(['mkfs.fat', '-C', '-F', '32', '-s', '1', str(path), '40960'],
                   check=True, stdout=subprocess.DEVNULL)
    with path.open('r+b') as disk:
        bpb = disk.read(512)
        reserved, copies = struct.unpack_from('<HB', bpb, 14)
        fat_size, _, root = struct.unpack_from('<III', bpb, 36)
        first_data = reserved + copies*fat_size
        if root != 2 or bpb[13] != 1:
            raise ValueError('Expected root cluster 2, one sector per cluster')
        for index in range(copies):
            disk.seek((reserved+index*fat_size)*512 + 3*4)
            disk.write(struct.pack('<III', 5, 0, 0x0fffffff))
        disk.seek(first_data*512)
        disk.write(struct.pack('<11sB14xHI', b'CHAIN   TXT', 0x20, 3, 520))
        disk.seek((first_data+1)*512)
        disk.write(b'FAT32' + b'.'*507)
        disk.seek((first_data+3)*512)
        disk.write(b'cluster5')
        for sector in (1, 7):
            disk.seek(sector*512 + 488)
            disk.write(struct.pack('<II', 81920-first_data-3, 4))
    subprocess.run(['fsck.fat', '-n', str(path)], check=True, stdout=subprocess.DEVNULL)
