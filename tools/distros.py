"""Shared rootfs fixtures. Preserve downloads and generated images across clean builds."""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess
import sys
import tarfile
import tempfile
from contextlib import contextmanager
from rootfs import create

CACHE=Path(os.environ.get('SF_CACHE',Path.home()/'.cache/sf-kernel')).absolute()
SOURCES={
    'alpine':('tar.gz','https://dl-cdn.alpinelinux.org/alpine/v3.21/releases/x86_64/alpine-minirootfs-3.21.3-x86_64.tar.gz','1a694899e406ce55d32334c47ac0b2efb6c06d7e878102d1840892ad44cd5239'),
    'debian':('tar.gz','https://raw.githubusercontent.com/debuerreotype/docker-debian-artifacts/865e49bb5782df1fa4b4c4d8d474e3583b67bfda/bookworm/slim/oci/blobs/rootfs.tar.gz','b1dd3d113aab1041fd80cc61d9db7ffbc058f756bf46fc149a0d9aa8b85935f4'),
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
                    if not shutil.which('apt-get') or subprocess.run(['apt-get','download','busybox-static'],cwd=d).returncode: return None
                    subprocess.run(['dpkg-deb','-x',next(Path(d).glob('*.deb')),d],check=True)
                    shutil.copy2(next(p for p in Path(d).rglob('busybox') if p.is_file()),binary)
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
        if not shutil.which('curl') or subprocess.run(['curl','-fsSL','--connect-timeout','8','--max-time','180',url,'-o',part]).returncode:
            return None
    else:
        part=archive
    with part.open('rb') as f:
        if hashlib.file_digest(f,'sha256').hexdigest()!=checksum:
            raise RuntimeError(f'Unexpected SHA256: {archive}')
    if part!=archive: part.replace(archive)
    if suffix.startswith('oci'):
        layer=CACHE/f'sf-{name}.tar'
        with tarfile.open(archive) as t,layer.open('wb') as out:
            shutil.copyfileobj(t.extractfile(max(t,key=lambda m:m.size)),out)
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
def native_workspace():
    # The caller may be building inside /root. Stage only public fixtures for the test uid.
    with tempfile.TemporaryDirectory() as temp:
        work=Path(temp)
        shutil.copy('sfrun',work/'sfrun')
        credentials={}
        if not os.geteuid():
            credentials=dict(user=65534,group=65534,extra_groups=[])
            os.chown(work,65534,65534)
        yield work,dict(cwd=work,env={**os.environ,'TMPDIR':str(work)},**credentials)


def matrix(backend):
    count=0
    for name,(version,marker) in CASES.items():
        root=image(name) if backend=='qemu' else source(name)
        if not root:
            print(f'SKIP {name} (download unavailable)'); continue
        commands='uname -a && cat /etc/os-release && ls / && '+version
        if backend=='qemu':
            command=['make','-s','--no-print-directory','boot',f'ROOTFS={root}','ROOT_DISK=build/matrix.ext4',
                     f"CMD=/bin/sh -c '{commands}'",'OPTIONS=sf.strace=1']
            result=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=65)
        else:
            with native_workspace() as (work,kwargs):
                if root.is_dir(): shutil.copytree(root,work/'rootfs',symlinks=True)
                else:
                    shutil.copyfile(root,work/'rootfs')
                    (work/'rootfs').chmod(0o644)
                command=['./sfrun','--backend',backend,'-0','-r','rootfs','--','/bin/sh','-c',commands]
                result=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=90,**kwargs)
                assert not list(work.glob('sfrun-*')), 'sfrun left temporary files'
        out=result.stdout
        path=Path(f'build/{backend}-{name}.log'); path.write_text(out)
        checks=['Linux ','ID='+name,marker]
        versions=[line.strip() for line in out.splitlines() if marker in line and not line.startswith('[')]
        if backend=='qemu': checks+=['pid=1 ring=3','[init] status=0 ']
        if result.returncode or not versions or not {'bin','etc'}<=set(out.split()) or not all(s in out for s in checks):
            print(out); raise RuntimeError(f'{name}: failed {backend} ({result.returncode})')
        print(f'[pass] {backend} {name}: uname, os-release, ls, {versions[0]}')
        count+=4
    print(f'{backend} distro matrix verified {count} checkpoints')


if __name__=='__main__': matrix(sys.argv[1])
