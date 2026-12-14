"""Boot twice against one persistent disk and check the unmounted filesystem."""
from pathlib import Path
import subprocess
import sys
from serial import Serial

log=Path('build/storage.log')
log.write_text('')
for fs,bus in [('ext2','ide'),('ext3','virtio'),('ext4','virtio')]:
    image=Path('build/data.'+fs)
    image.unlink(missing_ok=True)
    opts=['-O','metadata_csum_seed'] if fs=='ext4' else []
    subprocess.run(['mke2fs','-q','-F','-t',fs,'-b','4096',*opts,image,'8192'],check=True)
    device=['-drive',f'file={image},format=raw,if=ide,index=2'] if bus=='ide' else [
        '-drive',f'file={image},format=raw,if=none,id=data','-device','virtio-blk-pci,drive=data,disable-modern=on']
    for action in ['write','read']:
        tty=Serial(sys.argv[1:]+device,'build/storage-boot.log')
        try:
            boot=tty.expect(r'sfsh\$ ')
            assert ('ATA PIO' if bus=='ide' else 'virtio-blk') in boot and 'mounted rw' in boot
            tty.send('storage '+action+'\n')
            result=tty.expect(r'sfsh\$ ')
            assert '[pass]' in result, result
            tty.send('exit\n')
            tty.expect(r'\[init\] status=0 .*\n')
            assert tty.guest.wait(timeout=3)==1
        finally:
            tty.close()
            with log.open('ab') as out: out.write(f'{fs} {action}\n'.encode()+tty.log)
    check=subprocess.run(['e2fsck','-fn',image],stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
    print(check.stdout.decode())
    with log.open('ab') as out: out.write(check.stdout)
    check.check_returncode()
print('Storage verified 9 checkpoints')
