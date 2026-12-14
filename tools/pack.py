"""Build a deterministic SVR4 newc archive from a directory."""
from pathlib import Path
import argparse
import shlex

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('root', type=Path)
parser.add_argument('output', type=Path)
parser.add_argument('--app', type=Path, help='replace /init with this Linux ELF or Windows PE')
parser.add_argument('--shell',type=Path,help='use sfsh as /init, retaining /bin')
parser.add_argument('--external',action='store_true')
parser.add_argument('--cmd',default='')
parser.add_argument('--options',default='')
parser.add_argument('--dll', type=Path, action='append', default=[], help='add a DLL alongside /init')
args = parser.parse_args()
root = args.root
if args.app and not args.app.is_file():
    parser.error('APP must be a file')
archive = bytearray()


def add(ino, name, mode, data):
    name = name.encode() + b'\0'
    fields = [ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name), 0]
    archive.extend(b'070701' + b''.join(b'%08x' % x for x in fields))
    archive.extend(name)
    archive.extend(bytes(-len(archive) % 4))
    archive.extend(data)
    archive.extend(bytes(-len(archive) % 4))


if args.external:
    words=shlex.split(args.cmd)
    if len(words)>16 or any(len(w.encode())>=512 for w in words):
        parser.error('CMD exceeds argv limits')
    data=b''.join(w.encode()+b'\0' for w in [args.options,*words])
    add(1,'.sfroot',0o100444,data)
    add(0,'TRAILER!!!',0,b'')
    args.output.write_bytes(archive)
    raise SystemExit
for ino, path in enumerate(sorted(root.rglob('*')), 1):
    directory = path.is_dir()
    name = path.relative_to(root).as_posix()
    if args.shell and name=='init':
        path=args.shell
    if args.app:
        if name == 'init':
            path = args.app
        elif name.startswith('bin/'):
            continue
    add(ino, name, 0o40555 if directory else 0o100555, b'' if directory else path.read_bytes())
if args.app:
    libraries = set()
    for index, dll in enumerate(args.dll, 1):
        if not dll.is_file() or dll.suffix.lower() != '.dll' or dll.name.lower() in libraries:
            parser.error(f'Expected a DLL with a unique name, got {dll}')
        libraries.add(dll.name.lower())
        add(ino+index, dll.name, 0o100555, dll.read_bytes())
else:
    # Truncated images for the execve rollback checks in the test init.
    for index, (file, kind) in enumerate([('check', 'elf'), ('native.exe', 'exe')], 1):
        add(ino+index, 'bin/incomplete.'+kind, 0o100555, (root/'bin'/file).read_bytes()[:256])
add(0, 'TRAILER!!!', 0, b'')
args.output.write_bytes(archive)
