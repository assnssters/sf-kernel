"""Stage a private x86-64 WineHQ 11 runtime for native sfrun sessions."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from wine_apps import targets, wine


def copy(src, dst):
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def libraries(dest):
    # Include dlopen dependencies as well as the ELF linker's dependency closure.
    host = Path('/usr/lib/x86_64-linux-gnu')
    libs = dest / 'lib/native'
    copy('/lib64/ld-linux-x86-64.so.2', libs / 'ld-linux-x86-64.so.2')
    required = '''libXcursor.so.1 libXrender.so.1 libXrandr.so.2 libXi.so.6 libXfixes.so.3
        libXcomposite.so.1 libXinerama.so.1 libXxf86vm.so.1 libfontconfig.so.1 libfreetype.so.6
        libgnutls.so.30 libgcc_s.so.1 libGL.so.1 libGLX_mesa.so.0 libEGL.so.1 libEGL_mesa.so.0
        libvulkan.so.1 libvulkan_lvp.so dri/swrast_dri.so'''.split()
    for name in required:
        copy(host / name, libs / name)
    copy('/usr/share/glvnd/egl_vendor.d/50_mesa.json', libs / 'egl.json')
    copy('/usr/share/vulkan/icd.d/lvp_icd.json', libs / 'lvp.json')
    unix = dest / 'lib/wine/x86_64-unix'
    for path in [*(host / x for x in required), *unix.glob('*.so'), unix / 'wine', dest / 'bin/wineserver']:
        output = subprocess.check_output(['ldd', path], text=True,
                                         env=dict(os.environ, LC_ALL='C', LD_LIBRARY_PATH=str(unix)))
        if 'not found' in output:
            raise SystemExit(output)
        for name, src in re.findall(r'(\S+) => (/\S+)', output):
            if not (unix / name).exists() and not (libs / name).exists():
                copy(src, libs / name)
    for path in (unix / 'wine', dest / 'bin/wineserver'):
        subprocess.run(['patchelf', '--set-interpreter', '/run/sf-wine/lib/native/ld-linux-x86-64.so.2',
                        path], check=True)


def stage(home, build, dest):
    version = subprocess.check_output([home / 'bin/wine', '--version'], text=True).strip()
    if version != 'wine-11.0':
        raise SystemExit(f'Expected WineHQ wine-11.0, found {version}')
    copy(wine / 'COPYING.LIB', dest / 'COPYING.LIB')
    copy(home / 'bin/wineserver', dest / 'bin/wineserver')
    shutil.copytree(home / 'share/wine', dest / 'share/wine')
    unix = Path('lib/wine/x86_64-unix')
    copy(home / unix / 'wine', dest / unix / 'wine')
    for src in (home / unix).glob('*.so'):
        copy(src, dest / unix / src.name)
    libraries(dest)
    programs = {p.name for p in targets()}
    for arch in ('x86_64', 'i386'):
        folder = Path(f'lib/wine/{arch}-windows')
        for src in (home / folder).iterdir():
            if src.suffix == '.a' or (arch == 'x86_64' and src.name in programs):
                continue
            dst = dest / folder / src.name
            dst.parent.mkdir(parents=True, exist_ok=True)
            with src.open('rb') as f:
                pe = f.read(2) == b'MZ'
            if pe:
                tool = 'i686' if arch == 'i386' else arch
                subprocess.run([f'{tool}-w64-mingw32-strip', '--strip-debug', '-o', dst, src], check=True)
            else:
                copy(src, dst)
    copy(Path(__file__).with_name('sfwine'), dest / 'bin/sfwine')
    (dest / 'bin/sfwine').chmod(0o755)
    for name in programs:
        copy(build / 'apps' / name, dest / 'lib/wine/x86_64-windows' / name)
        if name.endswith('.exe'):
            (dest / 'bin' / name).symlink_to('sfwine')
    # Trigger Wine's normal builtin refresh when the program set changes.
    (dest / 'share/wine/wine.inf').touch()
    (dest / '.sf-wine').write_text(version + '\n')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('home', type=Path)
    parser.add_argument('build', type=Path)
    args = parser.parse_args()
    bundle = args.build / 'bundle'
    if bundle.exists() and not (bundle / '.sf-wine').is_file():
        parser.error(f'Unrecognized runtime at {bundle}')
    with tempfile.TemporaryDirectory(dir=args.build) as tmp:
        dest = Path(tmp) / 'bundle'
        stage(args.home.resolve(), args.build.resolve(), dest)
        if bundle.exists():
            bundle.rename(Path(tmp) / 'old')
        dest.rename(bundle)
    print(f'sfrun --wine {bundle}')
