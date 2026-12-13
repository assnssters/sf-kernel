"""Use one disposable Alpine disk, in place, across native and QEMU boots."""
from pathlib import Path
import secrets
import subprocess

from distros import guest_copy, image, native_workspace
from serial import Serial


def native(backend,script):
    proc=subprocess.run(['./sfrun','--backend',backend,'--image',disk,'-w','/root',
                         '--','/bin/sh','-c',script],stdout=subprocess.PIPE,text=True,
                        timeout=30,check=True,**host)
    return proc.stdout


log=Path('build/interop.log')
first,second=secrets.token_hex(12),secrets.token_hex(12)
with native_workspace() as (work,uid,host):
    disk=guest_copy(image('alpine'),work,uid).rename(work/'rootfs.ext4')
    native('ptrace',f'echo {first} >record && ln -s /root/record latest && '
           "printf '#!/bin/sh\\ncat /root/latest\\n' >check && chmod 755 check")
    # ROOTFS and the generated image path coincide, so no disk copy is made.
    tty=Serial(['timeout','35','make','-s','--no-print-directory','boot',f'BOOT_DIR={work}',
                f'ROOTFS={disk}','CMD=','OPTIONS=sf.strace=1'],log)
    try:
        boot=tty.expect('sf# ')
        assert '/.sfinit pid=1 ring=3' in boot and 'external root mounted on /' in boot
        tty.send('/root/check\n')
        assert f'\n{first}\n' in tty.expect('sf# ')
        tty.send(f'echo {second} >>/root/latest && rm /root/check && sync\n')
        tty.expect('sf# ')
        tty.send('exit\n')
        tty.expect(r'\[init\] status=0 .*\n')
        assert tty.guest.wait(timeout=5)==0
    finally:
        tty.close()
    out=native('sigsys','test ! -e check && test -L latest && cat latest')
    assert out==f'{first}\n{second}\n',out
    check=subprocess.run(['e2fsck','-fn',disk],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    with log.open('a') as f:
        f.write(f'sfrun sigsys uid={uid} read /root/latest\n{out}{check.stdout}')
    check.check_returncode()
    print('[pass] native ptrace to QEMU, automatic shell and shebang')
    print('[pass] QEMU to native SIGSYS, append via symlink and unlink')
    print('[pass] shared ext4 e2fsck -fn clean')
    print('Interoperability verified 3 checkpoints')
