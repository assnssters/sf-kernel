"""Import with an ordinary UID, boot the resulting disk in place, then check it."""
from pathlib import Path
import shutil
import subprocess

from distros import guest_copy, guest_workspace, source


formats=[('directory',[]),('tar',[]),('tar.gz',['-z']),('tar.xz',['-J']),('tar.zst',['--zstd']),('raw',[])]
script='uname -a && cat /etc/os-release && readlink /bin && readlink /usr/bin/sh && mkdir /tmp/data && echo ok >/tmp/data/check && cat /tmp/data/check'
with guest_workspace() as (work,uid,host),Path('build/formats.log').open('w') as log:
    for tool in ['mkrootfs.sh','rootfs.py']:
        shutil.copy2(Path('tools')/tool,work)
    tree=guest_copy(source('busybox'),work,uid)
    # Resolve /bin/sh through a relative usr-merge link and an absolute symlink.
    (tree/'usr').mkdir()
    (tree/'bin').rename(tree/'usr/bin')
    (tree/'bin').symlink_to('usr/bin')
    disk=work/'rootfs.ext4'
    for kind,options in formats:
        if kind=='directory':
            src=tree
        elif kind=='raw':
            src=disk.rename(work/'previous.raw')
        else:
            src=work/f'guest.{kind}'
            subprocess.run(['tar',*options,'-cf',src,'-C',tree,'.'],check=True,**host)
        disk.unlink(missing_ok=True)
        print(f'Import {kind} uid={uid}',file=log)
        subprocess.run(['./mkrootfs.sh',src,disk],check=True,**host)
        boot=subprocess.run(['timeout','30','make','-s','--no-print-directory','boot',f'BOOT_DIR={work}',
                             f'ROOTFS={disk}',f"CMD=/bin/sh -c '{script}'",'OPTIONS='],
                            stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
        log.write(boot.stdout)
        checks=['/usr/bin/busybox pid=1 ring=3','Linux sf ','\nID=busybox\n','\nusr/bin\n','\n/bin/busybox\n','\nok\n','[init] status=0 ']
        if boot.returncode or not all(text in boot.stdout for text in checks):
            raise RuntimeError(f'{kind} boot failed\n{boot.stdout}')
        log.flush()
        subprocess.run(['e2fsck','-fn',disk],check=True,stdout=log,stderr=subprocess.STDOUT,**host)
        print(f'[pass] {kind} uid={uid}, usr-merge, absolute symlink, nested tmpfs, clean ext4',flush=True)
print(f'Rootfs formats verified {len(formats)} checkpoints')
