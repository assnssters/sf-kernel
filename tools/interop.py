"""Use a single writable ext disk across two QEMU boots and both native backends."""
import os
from pathlib import Path
import shlex
import subprocess
from distros import image, native_workspace


def run(*command, **kwargs):
    print('$',shlex.join(map(str,command)),file=log)
    result=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=40,**kwargs)
    log.write(result.stdout)
    if result.returncode:
        raise RuntimeError(result.stdout)
    return result.stdout


def boot(src,cmd):
    return run('make','-s','--no-print-directory','boot',f'ROOTFS={src}',f'ROOT_DISK={disk}',
               f"CMD=/bin/sh -ec '{cmd}'",'OPTIONS=sf.strace=1')


root=image('alpine')
if not root:
    print('SKIP cross-mode ext4 (Alpine download unavailable)')
    raise SystemExit
with native_workspace() as (work,kwargs), Path('build/interop.log').open('w') as log:
    disk=work/'shared.ext4'
    boot(root,'echo QEMU > /root/probe')
    uid=kwargs.get('user',os.getuid())
    if not os.getuid(): os.chown(disk,uid,uid)
    print('Host UID',uid,file=log)
    assert uid!=0
    expected='QEMU\n'
    for backend in ('ptrace','trap'):
        out=run('./sfrun','--backend',backend,'--image',disk,'--','/bin/sh','-ec',
                f'cat /root/probe && echo {backend} >> /root/probe',**kwargs)
        assert out==expected,out
        print('[pass]',backend,'read previous data and appended to the same image')
        expected+=backend+'\n'
    out=boot(disk,'cat /root/probe')
    assert '\n'+expected in out and '[init] status=0 ' in out,out
    print('[pass] QEMU reopens the image with both native writes')
    run('e2fsck','-fn',disk)
    print('[pass] shared ext4 e2fsck')
    print('Cross mode verified 4 checkpoints')
