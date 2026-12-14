"""Import an unpacked Linux tree, tar stream or raw ext filesystem, without mounting."""
import argparse
from copy import copy
from pathlib import Path
import subprocess
import tarfile
import tempfile


def raw(path):
    if not path.is_file():
        return False
    with path.open('rb') as f:
        f.seek(1080)
        return f.read(2)==b'\x53\xef'


def archive_path(name):
    path=Path(name.lstrip('/'))
    if '..' in path.parts:
        raise SystemExit(f'Invalid archive member: {name}')
    return path


def archive_root(entries):
    # A wrapped tree may be accompanied by ordinary files such as a manifest.
    dirs={p.parts[0] for p,m in entries.items() if p.parts and (m.isdir() or len(p.parts)>1)}
    if len(dirs)==1:
        top=dirs.pop()
        if top not in ('bin','usr') and any(len(p.parts)>1 and p.parts[1] in ('bin','usr','init') for p in entries):
            return Path(top)
    return Path('.')


def renamed(member, path):
    item=copy(member)
    item.name=str(path)
    # Regenerate PAX paths from the new names, including long link targets.
    item.pax_headers={}
    return item


def prepare_archive(src, work):
    # Feed tar metadata to mke2fs directly. Extracting first loses ownership and
    # prevents an ordinary user from copying mode 0000 or execute-only files.
    with src.open('rb') as stream:
        zstd=stream.read(4)==b'\x28\xb5\x2f\xfd'
    if zstd and 'zst' not in tarfile.TarFile.OPEN_METH:
        # Python versions before 3.14 lack a built-in zstd reader.
        with (work/'input.tar').open('wb') as out:
            subprocess.run(['zstd','-dc','--',src],stdout=out,check=True)
        src=work/'input.tar'
    dest=work/'root.tar'
    with tarfile.open(src) as archive:
        entries={archive_path(m.name):m for m in archive}
        base=archive_root(entries)
        tree={p.relative_to(base):m for p,m in entries.items() if p.is_relative_to(base)}
        # mke2fs needs parent directories before their children, even when
        # an exporter has omitted directory records entirely.
        folders={p for p,m in tree.items() if m.isdir()}
        for path in tree:
            folders.update(path.parents)
        # -i 8192 reserves one inode for every two filesystem blocks.
        blocks=len(folders)+sum((m.size+4095)//4096 for m in tree.values())
        blocks=max(blocks,2*len(folders.union(tree)))
        # A regular export can go straight to libarchive without a second tar.
        seen={Path('.')}
        if base==Path('.') and len(entries)==len(archive.getmembers()):
            for path,member in tree.items():
                if path.parent not in seen or member.name.startswith('/') or member.islnk(): break
                if member.isdir(): seen.add(path)
            else:
                return src,blocks
        with tarfile.open(dest,'w') as out:
            for path in sorted(folders):
                if path in tree:
                    item=renamed(tree[path],path)
                    if not item.isdir():
                        raise SystemExit(f'Archive parent is not a directory: {path}')
                else:
                    item=tarfile.TarInfo(str(path))
                    item.type=tarfile.DIRTYPE
                    item.mode=0o755
                out.addfile(item)
            # Copy payloads in archive order so compressed inputs need only one rewind.
            for path,member in sorted(tree.items(),key=lambda pair:pair[1].offset):
                if member.isdir() or member.islnk(): continue
                item=renamed(member,path)
                if item.isfile():
                    item.type=tarfile.REGTYPE
                    with archive.extractfile(member) as contents:
                        out.addfile(item,contents)
                else:
                    out.addfile(item)
            for path,member in tree.items():
                if not member.islnk(): continue
                target=path
                links=set()
                while tree[target].islnk():
                    links.add(target)
                    name=archive_path(tree[target].linkname)
                    if not name.is_relative_to(base) or name.relative_to(base) not in tree:
                        raise SystemExit(f'Missing archive hardlink target: {name}')
                    target=name.relative_to(base)
                    if target in links:
                        raise SystemExit(f'Circular archive hardlink: {path}')
                # libarchive applies the last link's metadata to the shared inode.
                item=renamed(tree[target],path)
                item.type=tarfile.LNKTYPE
                item.linkname=str(target)
                item.size=0
                out.addfile(item)
        return dest,blocks


def create(src, output, fs='ext4'):
    if not src.exists():
        raise SystemExit(f'Rootfs not found: {src}')
    output.parent.mkdir(exist_ok=True,parents=True)
    if src.resolve()==output.resolve():
        if raw(src): return
        raise SystemExit('Input and output must be distinct')
    if src.is_dir() and output.resolve().is_relative_to(src.resolve()):
        raise SystemExit('Place the output outside the rootfs')
    with tempfile.TemporaryDirectory(dir=output.parent) as work:
        image=Path(work)/'image'
        if raw(src):
            subprocess.run(['cp','--sparse=always','--reflink=auto',src,image],check=True)
        else:
            if src.is_dir():
                root=src
                blocks=int(subprocess.check_output(['du','-s','-B4096','--',root]).split()[0])
            else:
                root,blocks=prepare_archive(src,Path(work))
            opts=['-O','^metadata_csum_seed,^orphan_file'] if fs=='ext4' else []
            subprocess.run(['mke2fs','-q','-F','-t',fs,'-b','4096','-i','8192',*opts,'-d',root,
                            image,str(8192+4*blocks//3)],check=True)
        image.replace(output)


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source',type=Path)
    parser.add_argument('output',type=Path,nargs='?',default=Path('build/rootfs.ext4'))
    parser.add_argument('--fs',choices=['ext2','ext3','ext4'],default='ext4')
    args=parser.parse_args()
    create(args.source,args.output,args.fs)
