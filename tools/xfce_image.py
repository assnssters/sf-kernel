#!/usr/bin/env python3
"""Stage XFCE onto a copy of a stopped SFOS volume."""
import argparse
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

import rootfs


def existing_files(disk, paths):
    result = subprocess.run(['debugfs', '-f', '-', disk],
                            input=''.join(f'stat "/{path}"\n' for path in paths),
                            text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                            env=dict(os.environ, LC_ALL='C'), check=True)
    existing = set()
    for match in re.finditer(r'^debugfs: stat "(.+?)"\n(.*?)(?=^debugfs:|\Z)',
                             result.stdout, re.MULTILINE | re.DOTALL):
        if re.search(r'^Inode:', match.group(2), re.MULTILINE):
            existing.add(match.group(1).lstrip('/'))
    return existing


def install(tree, disk):
    entries = sorted(tree.rglob('*'))
    directories = [p.relative_to(tree).as_posix() for p in entries if p.is_dir()]
    resources = [*directories, *(p.relative_to(tree).as_posix() for p in entries
                 if p.is_file() and not p.is_relative_to(tree / 'opt')
                 and p != tree / 'usr/local/bin/xstart')]
    existing = existing_files(disk, resources)
    commands = []
    for path in entries:
        relative = path.relative_to(tree).as_posix()
        if path.is_symlink() or any(c in relative for c in '\n\r"\\'):
            raise ValueError(f'Unexpected overlay entry {relative}')
        if path.is_dir():
            if relative not in existing:
                commands.append(f'mkdir "/{relative}"')
        elif relative not in existing:
            commands.append(f'write "{relative}" "/{relative}"')
    result = subprocess.run(['debugfs', '-w', '-f', '-', disk.resolve()], cwd=tree,
                            text=True, input='\n'.join(commands) + '\n',
                            stdout=subprocess.DEVNULL, stderr=subprocess.PIPE,
                            env=dict(os.environ, LC_ALL='C'), check=True)
    for line in result.stderr.splitlines():
        if not line.startswith(('debugfs ', 'ext2fs_mkdir: Ext2 directory already exists',
                                'mkdir: Ext2 directory already exists')):
            raise RuntimeError(line)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('dist', type=Path)
    parser.add_argument('stage', type=Path)
    args = parser.parse_args()
    if args.output.exists() or args.source.resolve() == args.output.resolve():
        parser.error('choose a new output volume')
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        disk = Path(tmp) / 'rootfs.ext4'
        tree = Path(tmp) / 'overlay'
        subprocess.run([sys.executable, args.stage, args.dist, tree], check=True)
        rootfs.create(args.source, disk)
        subprocess.run(['e2fsck', '-fn', disk], check=True)
        mib = 1024 * 1024
        files = [p for p in tree.rglob('*') if p.is_file()]
        directories = sum(p.is_dir() for p in tree.rglob('*'))
        payload = sum(p.stat().st_size for p in files)
        required = payload + len(files) * 4096 + directories * 1024
        growth = max(256, (required * 3 // 2 + mib - 1) // mib + 64)
        size = disk.stat().st_size // mib + growth
        subprocess.run(['resize2fs', disk, f'{size}M'], check=True)
        install(tree, disk)
        subprocess.run(['e2fsck', '-fn', disk], check=True)
        os.link(disk, args.output)


if __name__ == '__main__':
    main()
