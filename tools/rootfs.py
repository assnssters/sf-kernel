"""Import an unpacked Linux tree, tar stream or raw ext filesystem, without mounting."""
import argparse
import gzip
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def raw(path):
    if not path.is_file():
        return False
    with path.open('rb') as f:
        f.seek(1080)
        return f.read(2)==b'\x53\xef'


def extract(path, dest):
    if path.is_dir():
        return path
    dest.mkdir(parents=True)
    # GNU tar defers absolute symlinks until extraction has finished.
    subprocess.run(['tar','--numeric-owner','--delay-directory-restore','--exclude=dev/*','--exclude=./dev/*',
                    '--exclude=*/dev/console','-xf',path,'-C',dest],check=True)
    children=list(dest.iterdir())
    dirs=[p for p in children if not p.is_symlink() and p.is_dir()]
    if len(dirs)==1 and dirs[0].name not in ('bin','usr') and any(p.name in ('bin','usr','init') for p in dirs[0].iterdir()):
        return dirs[0]
    return dest


def create(src, output, fs='ext4'):
    if not src.exists():
        raise SystemExit(f'Rootfs not found: {src}')
    output.parent.mkdir(exist_ok=True,parents=True)
    if src.resolve()==output.resolve():
        if raw(src): return
        raise SystemExit('Input and output must be distinct')
    if src.is_dir() and output.resolve().is_relative_to(src.resolve()):
        raise SystemExit('Place the output outside the rootfs')
    if src.is_file() and src.name.endswith('.ext4.gz'):
        with tempfile.TemporaryDirectory(dir=output.parent) as work:
            image=Path(work)/'image'
            with gzip.open(src,'rb') as reader, image.open('wb') as writer:
                while block:=reader.read(1024*1024):
                    if block.count(0)==len(block):
                        writer.seek(len(block),1)
                    else:
                        writer.write(block)
                writer.truncate()
            if not raw(image): raise SystemExit('Expected a compressed ext filesystem')
            image.replace(output)
        return
    # Preserve owners and execute-only modes in the image while allowing mke2fs
    # to read the temporary files under an unprivileged account.
    if os.geteuid() and src.is_file() and not raw(src) and shutil.which('fakeroot'):
        subprocess.run(['fakeroot',sys.executable,__file__,src,output,'--fs',fs],check=True)
        return
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        image=Path(work)/'image'
        if raw(src):
            subprocess.run(['cp','--sparse=always','--reflink=auto',src,image],check=True)
        else:
            root=extract(src,Path(work)/'root')
            size=int(subprocess.check_output(['du','-sk',root]).split()[0])
            opts=['-O','^metadata_csum_seed,^orphan_file'] if fs=='ext4' else []
            subprocess.run(['mke2fs','-q','-F','-t',fs,'-b','4096','-i','8192',*opts,'-d',root,
                            image,str(max(8192,8192+size//3))],check=True)
        image.replace(output)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('output',type=Path,nargs='?',default=Path('build/rootfs.ext4'))
    parser.add_argument('--fs',choices=['ext2','ext3','ext4'],default='ext4')
    args=parser.parse_args()
    create(args.source,args.output,args.fs)
