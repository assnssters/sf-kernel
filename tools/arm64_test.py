"""Boot SF on the QEMU virt board with static and dynamic Linux processes."""
from pathlib import Path
import subprocess
import sys
import tempfile
from rootfs import create

build=Path('build/aarch64')


def boot(name,checks,*devices):
    result=subprocess.run([*sys.argv[1:],build/(name+'.elf'),*devices],capture_output=True,timeout=30)
    text=(result.stdout+result.stderr).decode(errors='replace').replace('\r','')
    (build/(name+'.log')).write_text(text)
    print(text,end='',flush=True)
    checks+=['SF kernel aarch64','[pass] PMM heap page isolation','[net] DHCP 10.0.2.15',
             '[exec] ELF64 /init pid=1 EL0 entry=', '[init] status=0 ']
    missing=[s for s in checks if s not in text]
    if result.returncode or missing or 'PANIC' in text or 'FAIL' in text:
        raise SystemExit(f'ARM64 {name} failed, exit={result.returncode}, missing={missing}')


boot('hello',['Hello from a Linux main() on SF'])
with tempfile.TemporaryDirectory(dir=build) as d:
    root=Path(d)/'root'
    root.mkdir()
    disk=Path(d)/'arm.ext4'
    create(root,disk)
    boot('check',['[elf] PT_INTERP /lib/ld-linux-aarch64.so.1','[pass] AArch64 args','[pass] fork',
                  '[pass] SIGCHLD before and during sigsuspend','[pass] glibc pthread','[pass] PTY isolation',
                  '[pass] virtio-mmio ext4','[pass] ARM64 sf0','[pass] lwIP UDP'],
         '-drive',f'if=none,id=root,format=raw,file={disk}','-device','virtio-blk-device,drive=root')
    subprocess.run(['e2fsck','-fn',disk],check=True)
    if subprocess.check_output(['debugfs','-R','cat /arm.txt',disk])!=b'SF arm64':
        raise SystemExit('Missing ARM64 write on the persisted volume')
print('ARM64 static and dynamic execution, isolation, threads, ext4 and networking verified')
