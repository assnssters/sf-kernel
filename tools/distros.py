"""Shared rootfs fixtures. Preserve downloads and generated images across clean builds."""
from contextlib import contextmanager
from pathlib import Path
import hashlib
import os
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from rootfs import create

CACHE=Path(os.environ.get('SF_CACHE',Path.home()/'.cache/sf-kernel')).absolute()
SOURCES={
    'alpine':('tar.gz','https://dl-cdn.alpinelinux.org/alpine/v3.21/releases/x86_64/alpine-minirootfs-3.21.3-x86_64.tar.gz','1a694899e406ce55d32334c47ac0b2efb6c06d7e878102d1840892ad44cd5239'),
    'debian':('tar.gz','https://raw.githubusercontent.com/debuerreotype/docker-debian-artifacts/dist-amd64/bookworm/slim/oci/blobs/rootfs.tar.gz','b1dd3d113aab1041fd80cc61d9db7ffbc058f756bf46fc149a0d9aa8b85935f4'),
    'ubuntu':('tar.gz','https://cdimage.ubuntu.com/ubuntu-base/releases/24.04/release/ubuntu-base-24.04.4-base-amd64.tar.gz','c1e67ef7b17a6300e136118bd1dc04725009cb376c1aad10abcf8cd453628d58'),
    'arch':('tar.zst','https://geo.mirror.pkgbuild.com/iso/2026.12.01/archlinux-bootstrap-2026.12.01-x86_64.tar.zst','9aae9261f3cbbbec396f73ca0173834f0f451e33679ad753f1a80a0dec7eeb0c'),
    'fedora':('oci.tar.xz','https://download.fedoraproject.org/pub/fedora/linux/releases/43/Container/x86_64/images/Fedora-Container-Base-Generic-Minimal-43-1.6.x86_64.oci.tar.xz','945adf1835d7cb63cefe623f888de65daae7fff3e5b1a6ac93175e4b8acc9321'),
}
CASES={
    'busybox':('busybox --help','BusyBox v'), 'alpine':('apk --version','apk-tools '),
    'debian':('apt --version','apt '), 'ubuntu':('apt --version','apt '),
    'arch':('pacman --version','Pacman v'), 'fedora':('dnf --version','dnf5 version ')
}


def source(name):
    CACHE.mkdir(parents=True,exist_ok=True)
    if name=='busybox':
        root=CACHE/'sf-busybox'
        binary=root/'bin/busybox'
        if not binary.exists():
            binary.parent.mkdir(exist_ok=True,parents=True)
            local=shutil.which('busybox')
            if local and 'statically linked' in subprocess.check_output(['file',local],text=True):
                shutil.copy2(local,binary)
            else:
                with tempfile.TemporaryDirectory(dir=CACHE) as d:
                    if subprocess.run(['apt-get','download','busybox-static'],cwd=d).returncode: return None
                    subprocess.run(['dpkg-deb','-x',next(Path(d).glob('*.deb')),d],check=True)
                    shutil.copy2(next(Path(d).rglob('busybox')),binary)
        for cmd in ['sh','ls','cat','uname','id','readlink','ping','wget','mkdir','true']:
            link=root/'bin'/cmd
            if not link.is_symlink(): link.symlink_to('/bin/busybox')
        for folder in ['etc','tmp','dev','proc','root','sys']: (root/folder).mkdir(exist_ok=True)
        (root/'etc/os-release').write_text('NAME=BusyBox\nID=busybox\n')
        return root
    suffix,url,checksum=SOURCES[name]
    archive=CACHE/f'sf-{name}.{suffix}'
    if not archive.exists():
        part=archive.with_suffix('.part')
        if subprocess.run(['curl','-fsSL','--connect-timeout','8','--max-time','180',url,'-o',part]).returncode:
            return None
        part.replace(archive)
    with archive.open('rb') as f:
        if hashlib.file_digest(f,'sha256').hexdigest()!=checksum:
            raise RuntimeError(f'Unexpected SHA256: {archive}')
    if suffix.startswith('oci'):
        layer=CACHE/f'sf-{name}.tar'
        if not layer.exists():
            with tarfile.open(archive) as t, tempfile.NamedTemporaryFile(dir=CACHE,delete=False) as out:
                shutil.copyfileobj(t.extractfile(max(t,key=lambda m:m.size)),out)
            Path(out.name).replace(layer)
        return layer
    return archive


def image(name):
    target=CACHE/f'sf-{name}.ext4'
    if not target.exists():
        src=source(name)
        if not src: return None
        create(src,target)
    return target


@contextmanager
def guest_workspace():
    """Keep the guest runnable even when the checkout is under /root."""
    uid=os.getuid() or 65534
    identity={} if os.getuid() else dict(user=uid,group=uid,extra_groups=[])
    with tempfile.TemporaryDirectory() as tmp:
        work=Path(tmp).resolve()
        if identity: os.chown(work,uid,uid)
        env={'PATH':os.defpath+':/usr/sbin:/sbin','LC_ALL':'C','TMPDIR':str(work)}
        yield work,uid,dict(cwd=work,env=env,**identity)


@contextmanager
def native_workspace():
    with guest_workspace() as (work,uid,host):
        shutil.copy2('sfrun',work)
        yield work,uid,host


def guest_copy(src,work,uid):
    dest=work/src.name
    if src.is_dir():
        shutil.copytree(src,dest,symlinks=True)
    else:
        shutil.copyfile(src,dest)
    if not os.getuid():
        os.chown(dest,uid,uid)
        for path in dest.rglob('*'):
            os.chown(path,uid,uid,follow_symlinks=False)
    return dest


def verify(backend,name,result):
    # BusyBox enables colored directory names on the Linux console.
    out=re.sub(r'\x1b\[[0-9;]*m','',result.stdout)
    marker=CASES[name][1]
    version_line=next((line.strip() for line in out.splitlines() if marker in line and not line.startswith('[')),None)
    checks=[r'^Linux .*x86_64',r'^ID="?'+name+r'"?$',r'(^|\s)bin(\s|$)',r'(^|\s)etc(\s|$)']
    if backend=='qemu': checks+=[r'pid=1 ring=3',r'\[init\] status=0 ']
    if result.returncode or not version_line or not all(re.search(s,out,re.M) for s in checks):
        raise RuntimeError(f'{name}: failed {backend} ({result.returncode})\n{out[-2000:]}')
    return version_line


def matrix(backend):
    count=0
    for name,(version,_) in CASES.items():
        root=image(name) if backend=='qemu' else source(name)
        if not root:
            raise RuntimeError(f'{name}: rootfs unavailable, check downloads or SF_CACHE')
        commands='uname -a && cat /etc/os-release && ls / && '+version
        capture=dict(stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=65)
        if backend=='qemu':
            command=['make','-s','--no-print-directory','boot','BOOT_DIR=build/distro-boot',f'ROOTFS={root}',f"CMD=/bin/sh -c '{commands}'",'OPTIONS=sf.strace=1']
            result=subprocess.run(command,**capture)
        else:
            with native_workspace() as (work,uid,host):
                fixture=guest_copy(root,work,uid)
                command=['./sfrun','--backend',backend,'-0','-r',fixture,'--','/bin/sh','-c',commands]
                result=subprocess.run(command,**capture,**host)
                if not result.returncode and any(work.glob('sfrun-*')):
                    raise RuntimeError(f'{name}: {backend} left a temporary root behind')
        Path(f'build/{backend}-{name}.log').write_text(result.stdout)
        version_line=verify(backend,name,result)
        mode=backend if backend=='qemu' else f'{backend} uid={uid}'
        print(f'[pass] {mode} {name}: uname, os-release, ls, {version_line}',flush=True)
        count+=4
    print(f'{backend} distro matrix verified {count} checkpoints')


if __name__=='__main__': matrix(sys.argv[1])
