"""Build the checked-in Wine programs with Wine's own resource and PE tools."""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile


commit = 'db11d0fe6a169c457e23d007e20404643d067aa8'
digest = '18aaee150ad540885b9706ae73ccf6febca904049de2792199a9dc18a2772e6a'
wine = Path(__file__).resolve().parents[1] / 'third_party/wine'
modules = sorted(p.parent.relative_to(wine) for kind in ('programs', 'dlls')
                 for p in (wine / kind).glob('*/Makefile.in'))


def targets():
    for module in modules:
        name = module.name if module.suffix == '.cpl' else module.name + '.exe'
        yield module / 'x86_64-windows' / name


def extract(build):
    source = build / 'source'
    stamp = source / '.sf-revision'
    if stamp.exists() and stamp.read_text() == digest:
        return source
    if source.exists():
        raise SystemExit(f'Choose a new WINE_BUILD directory. Unrecognized source at {source}')
    archive = Path(os.getenv('WINE_ARCHIVE') or build / f'{commit}.tar.gz')
    with tempfile.TemporaryDirectory(dir=build) as tmp:
        if not archive.exists() and not os.getenv('WINE_ARCHIVE'):
            path = Path(tmp) / 'wine.tar.gz'
            subprocess.run(['curl', '-fL', '--retry', '3', '-o', path,
                            f'https://codeload.github.com/wine-mirror/wine/tar.gz/{commit}'], check=True)
        else:
            path = archive
        with path.open('rb') as f:
            if hashlib.file_digest(f, 'sha256').hexdigest() != digest:
                raise SystemExit(f'Wine source checksum mismatch for {path}')
        if path != archive:
            path.rename(archive)
        with tarfile.open(archive) as tar:
            tar.extractall(tmp, filter='data')
        tree = Path(tmp) / f'wine-{commit}'
        (tree / '.sf-revision').write_text(digest)
        tree.rename(source)
    return source


def prepare(build):
    build.mkdir(exist_ok=True, parents=True)
    source = extract(build)
    out = build / 'out'
    out.mkdir(exist_ok=True)
    # The archive supplies Wine's headers, translations, tools and import libraries.
    # A local change to a program must invalidate the corresponding upstream target.
    for module in modules:
        for src in (wine / module).rglob('*'):
            if src.is_file():
                dst = source / src.relative_to(wine)
                if not dst.exists() or dst.read_bytes() != src.read_bytes():
                    dst.parent.mkdir(parents=True, exist_ok=True)
                    shutil.copyfile(src, dst)
    if not (out / 'Makefile').exists():
        subprocess.run(['../source/configure', '--enable-win64', '--disable-tests', '--without-x',
                        '--without-wayland', '--without-freetype', '--without-fontconfig',
                        '--without-opengl', '--without-vulkan', '--without-alsa', '--without-pulse'],
                       cwd=out, check=True)
    (build / 'programs.mk').write_text('.PHONY: sf-programs\nsf-programs: ' +
                                       ' '.join(map(str, targets())) + '\n')


def install(build):
    dest = build / 'apps'
    dest.mkdir(exist_ok=True)
    for path in targets():
        src = build / 'out' / path
        dst = dest / path.name
        if not dst.exists() or src.stat().st_mtime_ns > dst.stat().st_mtime_ns:
            subprocess.run(['x86_64-w64-mingw32-strip', '--strip-debug', '-o', dst, src], check=True)
    shutil.copyfile(wine / 'COPYING.LIB', dest / 'COPYING.LIB')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('build', type=Path)
    action = parser.add_mutually_exclusive_group()
    action.add_argument('--install', action='store_true')
    action.add_argument('--list', action='store_true', help='list the selected EXE/CPL output paths')
    args = parser.parse_args()
    if args.list:
        print('\n'.join(str(args.build / 'apps' / path.name) for path in targets()))
    else:
        (install if args.install else prepare)(args.build.resolve())
