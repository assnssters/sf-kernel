"""Boot the same distro-independent fixture from every supported input format."""
from pathlib import Path
import io
import shutil
import subprocess
import tarfile
import tempfile


def boot(src,cmd='',reject=False):
    command=['make','-s','--no-print-directory','boot',f'ROOTFS={src}',f'ROOT_DISK={disk}',f'CMD={cmd}','OPTIONS=sf.strace=1']
    p=subprocess.run(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=25)
    log.write(' '.join(command)+'\n'+p.stdout)
    if bool(p.returncode)!=reject or (not reject and '[init] status=0 ' not in p.stdout):
        raise RuntimeError(p.stdout)
    return p.stdout


with tempfile.TemporaryDirectory(dir='build') as temp, Path('build/imports.log').open('w') as log:
    stage=Path(temp)
    disk=stage/'work.ext4'
    root=stage/'root'
    (root/'usr/bin').mkdir(parents=True)
    (root/'proc').mkdir()
    (root/'mnt').mkdir()
    (root/'mnt/disk').write_text('disk')
    (root/'bin').symlink_to('usr/bin')
    (root/'via-link').symlink_to('/file')
    (root/'file').write_bytes(bytes(4096)+b'SF-data')
    shutil.copy('build/abi',root/'usr/bin/probe')
    (root/'init').write_text('#!/bin/probe from script\n')
    (root/'init').chmod(0o755)
    foreign=bytearray(Path('build/abi').read_bytes()[:64])
    foreign[18:20]=(183).to_bytes(2,'little')
    (root/'foreign').write_bytes(foreign)
    (root/'foreign').chmod(0o755)
    sources=[root]
    for ext in ('tar','tar.gz','tar.xz','tar.zst'):
        archive=stage/('export.'+ext)
        subprocess.run(['tar','-caf',archive,'-C',root,'.'],check=True)
        sources.append(archive)
    checks=['init, shebang','virtual root entries','nested tmpfs','private file offset',
            'statfs, statx','prlimit64','robust mutex','alarm, periodic']
    for src in sources:
        out=boot(src)
        assert all('[pass] '+marker in out for marker in checks),out
        assert '[strace] ENOSYS nr=334 count=1' in out,out
        print('[pass] rootfs',src.name)
    raw=stage/'disk.ext4'
    shutil.copyfile(disk,raw)
    out=boot(raw,'/bin/probe reopen')
    assert '[pass] persisted disk and fresh tmpfs' in out,out
    print('[pass] raw ext4 second boot and tmpfs reset')
    out=boot(raw,'/foreign',reject=True)
    assert 'machine 183' in out and 'amd64' in out and 'errno=8' in out,out
    print('[pass] incompatible architecture rejected')
    log.flush()
    subprocess.run(['e2fsck','-fn',disk],stdout=log,stderr=log,check=True)
    print('[pass] rootfs e2fsck')
    # An archive can carry permissions and owners the importing user cannot
    # reproduce locally. The export omits parent directories and wraps the root.
    wrapped=stage/'wrapped.tar'
    with tarfile.open(wrapped,'w') as archive:
        archive.add('build/abi','tree/usr/bin/probe')
        for name,mode in [('tool',0o4110),('private',0)]:
            entry=tarfile.TarInfo('tree/etc/'+name)
            entry.mode,entry.uid,entry.gid,entry.size=mode,123,234,4
            archive.addfile(entry,io.BytesIO(b'data'))
        link=tarfile.TarInfo('tree/etc/alias')
        link.type,link.linkname=tarfile.LNKTYPE,'tree/etc/tool'
        archive.addfile(link)
        archive.addfile(tarfile.TarInfo('manifest'))
    out=boot(wrapped,'/usr/bin/probe metadata')
    assert '[pass] archive permissions, owners and hardlinks' in out,out
    print('[pass] wrapped tar preserves restricted modes, owners and hardlinks')
    print(f'Rootfs imports and ABI verified {len(sources)+len(checks)+4} checkpoints')
