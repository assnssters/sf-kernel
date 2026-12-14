"""Exercise a real Alpine docker export on all three execution paths."""
import hashlib
from pathlib import Path
import shutil
import subprocess
import sys

from distros import guest_copy, native_workspace, verify


script='test -f /.dockerenv && uname -a && cat /etc/os-release && ls / && apk --version'
with native_workspace() as (work,uid,host), Path('build/docker-export.log').open('w') as log:
    archive=guest_copy(Path(sys.argv[1]),work,uid)
    with archive.open('rb') as f:
        print(f'{hashlib.file_digest(f,"sha256").hexdigest()}  {archive.name}',file=log)
    print(script,file=log)
    for tool in ['mkrootfs.sh','rootfs.py']:
        shutil.copy2(Path('tools')/tool,work)
    disk=work/'rootfs.ext4'
    print(f'mkrootfs uid={uid}',file=log,flush=True)
    subprocess.run(['./mkrootfs.sh',archive,disk],check=True,stdout=log,stderr=subprocess.STDOUT,**host)
    for backend in ['qemu','ptrace','sigsys']:
        print(backend if backend=='qemu' else f'{backend} uid={uid}',file=log,flush=True)
        if backend=='qemu':
            cmd=['make','-s','--no-print-directory','boot',f'BOOT_DIR={work}',f'ROOTFS={disk}',
                 f"CMD=/bin/sh -c '{script}'",'OPTIONS=sf.strace=1']
        else:
            cmd=['./sfrun','--backend',backend,'-0','-r',archive,'--','/bin/sh','-c',script]
        result=subprocess.run(cmd,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=35,
                              **({} if backend=='qemu' else host))
        log.write(result.stdout)
        version=verify(backend,'alpine',result)
        if backend=='qemu':
            log.flush()
            subprocess.run(['e2fsck','-fn',disk],check=True,stdout=log,stderr=subprocess.STDOUT,**host)
        print(f'[pass] {backend} Alpine docker export, .dockerenv, uname, os-release, ls, {version}',flush=True)
print('Docker export verified 3 checkpoints')
