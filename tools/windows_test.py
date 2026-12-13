"""Run unmodified Windows AMD64 releases and the SF ABI tests from Linux sh."""
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import socket
import subprocess
import sys
import tempfile
import zipfile

from PIL import Image
from distros import CACHE
from serial import Serial


SOURCES = [
    ('jq-1.8.2.exe', 'https://github.com/jqlang/jq/releases/download/jq-1.8.2/jq-windows-amd64.exe',
     'a6fc67fedaf9128a3309a1e2ebb8b986aeccf70122ee46d2cb4849e423f0c627', []),
    ('lz4-1.11.1.zip', 'https://github.com/lz4/lz4/releases/download/v1.11.1/lz4_win64_v1_11_1.zip',
     '60eb63e00f83fc9613f16cc05cb198f91b41acf903e9092e98b4a7de9ac9783b', ['lz4.exe']),
    ('zstd-1.6.0.zip', 'https://github.com/meta/zstd/releases/download/v1.6.0/zstd-v1.6.0-win64.zip',
     'd1b4337932739f4dca65c9e98517d1dc6724d6f378dfff2ebb0ead81b9e6d4f2', ['zstd-v1.6.0-win64/zstd.exe']),
    ('sqlite-3550000.zip', 'https://www.sqlite.org/2026/sqlite-tools-win-x64-3550000.zip',
     'dc37d68b0009281e489531dbd76b078161e5d002a08056ec4f79e6e31542ebfe',
     ['sqlite3.exe', 'sqldiff.exe', 'sqlite3_rsync.exe']),
]
LOG = Path('build/windows.log')
SYSTEM = Path('build/root/Windows/System32')


def record(text):
    print(text, end='', flush=True)
    with LOG.open('a') as out:
        out.write(text)


def tools(work):
    cache = CACHE/'windows'
    cache.mkdir(parents=True, exist_ok=True)
    for name, url, checksum, members in SOURCES:
        path = cache/name
        with tempfile.TemporaryDirectory(dir=cache) as tmp:
            src = path if path.exists() else Path(tmp)/name
            if src != path:
                subprocess.run(['curl', '-fsSL', '--retry', '2', '--max-time', '180', url, '-o', src], check=True)
            with src.open('rb') as f:
                if hashlib.file_digest(f, 'sha256').hexdigest() != checksum:
                    raise RuntimeError(f'Unexpected SHA256 for {src}')
            if src != path:
                src.replace(path)
        record(f'{checksum}  {name}\n')
        if members:
            with zipfile.ZipFile(path) as archive:
                for member in members:
                    (work/Path(member).name).write_bytes(archive.read(member))
        else:
            shutil.copyfile(path, work/'jq.exe')
    return sorted(work.glob('*.exe'))


def capture(work):
    # Read the live SFOS framebuffer before exiting the second shell.
    with socket.socket(socket.AF_UNIX) as sock:
        sock.settimeout(5)
        sock.connect(str(work/'qmp'))
        with sock.makefile('rb') as replies:
            if 'QMP' not in json.loads(replies.readline()):
                raise RuntimeError('Missing QMP greeting')
            for cmd in [{'execute': 'qmp_capabilities'},
                        {'execute': 'screendump', 'arguments': {'filename': str((work/'screen.ppm').resolve())}}]:
                sock.sendall((json.dumps(cmd)+'\n').encode())
                while 'event' in (reply := json.loads(replies.readline())):
                    pass
                if 'return' not in reply:
                    raise RuntimeError(reply)
    with Image.open(work/'screen.ppm') as img:
        if img.size != (640, 480) or len(img.getcolors() or []) < 2:
            raise RuntimeError('Missing SFOS console')
        img.save('build/windows.png')


def shell(tty, line, *expected):
    tty.send(line+'\n')
    # Discard terminal echo. Check the exit code separately, including commands
    # whose output is empty or consists only of a file on the shared volume.
    text = tty.expect('sfos# ', 50).partition('\n')[2]
    tty.send('echo $?\n')
    status = tty.expect('sfos# ').partition('\n')[2].strip()
    if status != '0' or any(s not in text for s in expected):
        raise RuntimeError(f'{line!r} returned {status!r}, expected {expected!r}, got {text!r}')
    return text


def first_boot(tty):
    args = shlex.join(['Việt Nam 🌏', '', 'a"b\\'])
    shell(tty, f"SF_TEST='hello guest' win10.exe {args}", '[pass] UTF-8 argv', '[pass] Windows 10',
          '[pass] LoadLibrary', '[pass] stable Toolhelp', '[pass] Windows directories', '[pass] UTF-16 file')
    shell(tty, 'win11.exe', '[pass] Windows 11', '[pass] Win32 heap', '[pass] inherited handle number',
          '[pass] shared file mapping', '[pass] ELF and PE image paths', '[pass] PDH interval',
          '[pass] NT sections', '[pass] copy-on-write', '[pass] named mappings across processes', '[pass] independent file sections',
          '[pass] CopyFileEx', '[pass] NT directory', '[pass] NT share modes', '[pass] delete dispositions',
          '[pass] redirected stdin', '[pass] final DOS',
          'exit=0x12340025', 'IOCTL=42, CPL=3, unload')
    shell(tty, 'win10.exe --exit; test "$?" = 37')
    shell(tty, 'cat /root/Win10.txt', 'Việt Nam 🌏')
    shell(tty, "cat '/Windows/Thử 🌏.txt'", 'Việt Nam 🌏')
    shell(tty, 'C:/APPS/HELLO.EXE | cat', 'Hello from a MinGW main() on SF')
    result = shell(tty, 'cp /Windows/Apps/jq.exe ./Json.exe && chmod +x ./Json.exe && ./Json.exe --version', 'jq-1.8.2')
    if 'nr=326 ENOSYS' in result:
        raise RuntimeError('cp fell back from copy_file_range')
    shell(tty, 'sha256sum Json.exe', SOURCES[0][2]+'  Json.exe')
    shell(tty, "echo '[5,1,3,2,4]' | jq.exe -c 'sort | map(. * .)'", '[1,4,9,16,25]')
    shell(tty, "Z:/ROOT/JSON.EXE -nr --arg name 'Việt Nam 🌏' '$name'", 'Việt Nam 🌏')
    shell(tty, 'lz4.exe --version', '1.11.1')
    shell(tty, 'zstd.exe --version', '1.6.0')
    shell(tty, 'lz4.exe -q /usr/bin/dash dash.lz4 && lz4.exe -qd dash.lz4 dash.lz4.out')
    shell(tty, 'zstd.exe -q -T2 /usr/bin/dash -o dash.zst && zstd.exe -qd dash.zst -o dash.zst.out')
    shell(tty, 'cat /usr/bin/dash | lz4.exe -qc | lz4.exe -qdc >dash.pipe')
    hashes(tty)
    shell(tty, 'sqlite3.exe --version', '3.55.0')
    shell(tty, "sqlite3.exe -list Z:/root/test.db 'create table a(v); insert into a values(20),(22); "
          "select sum(v) from a; pragma integrity_check;'", '42\nok\n')
    info = shell(tty, 'ls -ln --time-style=+%s test.db && date +%s')
    modified = re.search(r' (\d+) test.db$', info, re.M)
    now = re.search(r'^(\d{10})$', info, re.M)
    if not modified or not now or abs(int(now[1])-int(modified[1])) > 60:
        raise RuntimeError(f'Bad ext4 timestamp: {info}')
    shell(tty, 'sqlite3_rsync.exe test.db copy.db -v', 'total size')
    shell(tty, 'sqldiff.exe test.db copy.db >diff && test ! -s diff')
    shell(tty, "sqlite3.exe copy.db 'insert into a values(7)' && sqldiff.exe test.db copy.db", 'INSERT INTO a')


def hashes(tty):
    result = shell(tty, 'sha256sum /usr/bin/dash dash.lz4.out dash.zst.out dash.pipe')
    values = re.findall(r'^([a-f0-9]{64})  ', result, re.M)
    if len(values) != 4 or len(set(values)) != 1:
        raise RuntimeError(f'Round-trip SHA256 mismatch: {result}')


def reboot(tty, work):
    hashes(tty)
    shell(tty, 'cat /root/Win10.txt', 'Việt Nam 🌏')
    shell(tty, 'uname -sm', 'Linux x86_64')
    shell(tty, 'C:/Apps/hello.exe | cat', 'Hello from a MinGW main() on SF')
    shell(tty, "echo '[20,22]' | Z:/ROOT/JSON.EXE add", '42\n')
    shell(tty, "sqlite3.exe -list Z:/ROOT/TEST.DB 'select sum(v) from a; pragma integrity_check;'", '42\nok\n')
    shell(tty, "sqlite3.exe -list copy.db 'select sum(v) from a; pragma integrity_check;'", '49\nok\n')
    # Check the previous guest's writes before the test recreates the file.
    shell(tty, 'head -c 10 /Windows/Shared.bin && echo && tail -c 7 /Windows/Shared.bin && echo',
          'from-child\npersist\n')
    shell(tty, 'dd if=/Windows/Shared.bin bs=1 skip=32 count=5 2>/dev/null && '
          'dd if=/Windows/Shared.bin bs=1 skip=4096 count=1 2>/dev/null && echo', 'ACEFGD\n')
    shell(tty, 'cat /Windows/Exit.bin && echo', 'exit-save\n')
    shell(tty, 'win11.exe', '[pass] Windows 11', '[pass] shared file mapping', 'IOCTL=42, CPL=3, unload')
    capture(work)


def boot(work, source, apps, second):
    cmd = ['timeout', '-k', '5', '240', 'make', '-s', '--no-print-directory', 'sfos',
           f'SFOS_DIR={work}', f'SFOS_FS={source}', 'WIN_APPS='+shlex.join(list(map(str, apps))),
           'CMD=/sbin/sfos-init', 'OPTIONS=sf.quiet=1' if second else 'OPTIONS=sf.strace=1',
           f'NIC=-nic none -qmp unix:{work}/qmp,server=on,wait=off']
    tty = Serial(cmd, work/'serial.log')
    try:
        if 'external root mounted on /' not in tty.expect('sfos# ', 45):
            raise RuntimeError('Missing external volume')
        shell(tty, 'cd /root')
        if second:
            reboot(tty, work)
        else:
            first_boot(tty)
        tty.send('exit\n')
        tty.expect(r'\[init\] status=0 .*\n')
        if tty.guest.wait(timeout=5) or re.search(rb'PANIC|\[exception\]|FAIL win|\[pe\] (failed|unresolved)|\[section\] writeback failed', tty.log):
            raise RuntimeError('Guest failed')
    finally:
        if tty.guest.poll() is None:
            tty.guest.terminate()
            tty.guest.wait(timeout=8)
        tty.close()
        with LOG.open('ab') as out:
            out.write(tty.log)
    record(subprocess.check_output(['e2fsck', '-fn', work/'rootfs.ext4'], stderr=subprocess.STDOUT,
                                   timeout=60, text=True))


def host_cli(work):
    def run(app, *args, data=b'', code=0, error=b''):
        result = subprocess.run(['./run.sh', 'exe', app, *args], input=data, capture_output=True,
                                env=dict(os.environ, SFOS_DIR=str(work), WIN_APPS=''), timeout=60)
        if result.returncode != code or result.stderr != error:
            raise RuntimeError(f'{app}: exit {result.returncode}, stderr {result.stderr[:1024]!r}')
        record(f'run.sh exe {Path(app).name}: stdin={len(data)}, stdout={len(result.stdout)}, '
               f'stderr={len(error)}, exit={code}\n')
        return result.stdout

    args = ['-nr', '--arg', 's', 'a "quoted" 🌏\\', '$s']
    if run(work/'jq.exe', *args) != (args[3]+'\n').encode() or run(work/'jq.exe', 'add', data=b'[20,22]') != b'42\n':
        raise RuntimeError('Bad argument or pipe in EXE launcher')
    if run('build/win/win10.exe', '--stdio', code=37, error=b'error\n') != b'out\0\r\n':
        raise RuntimeError('Bad stdout in EXE launcher')
    payload = bytes(range(256))*320
    compressed = run(work/'lz4.exe', '-qc', data=payload)
    if run(work/'lz4.exe', '-qdc', data=compressed) != payload:
        raise RuntimeError('Binary pipe round trip failed')
    # A hole spanning an entire indirect table in the ext2 boot image must
    # read back as zeroes, with the trailing bytes still at the right offset.
    sparse = b'begin' + bytes(10*1024*1024) + b'end'
    compressed = run(work/'zstd.exe', '-qc', data=sparse)
    if subprocess.check_output(['zstd', '-qdc'], input=compressed, timeout=30) != sparse:
        raise RuntimeError('Sparse stdin round trip failed')
    record('zstd.exe to host zstd: 10 MiB sparse stdin with nonzero prefix and suffix verified\n')
    record(subprocess.check_output(['e2fsck', '-fn', work/'rootfs.ext4'], stderr=subprocess.STDOUT,
                                   timeout=60, text=True))


def standalone_cli(work):
    # Resolve the launcher beside an absent ../sfos tree to exercise its
    # first-run ext4 fallback without disturbing an installed SFOS volume.
    kernel = work/'standalone/kernel'
    build = kernel/'build'
    build.mkdir(parents=True)
    (kernel/'run.sh').symlink_to(Path('run.sh').resolve())
    (kernel/'tools').symlink_to(Path('tools').resolve(), target_is_directory=True)
    (kernel/'tests').symlink_to(Path('tests').resolve(), target_is_directory=True)
    for name in ('boot.bin', 'kernel.bin'):
        (build/name).symlink_to((Path('build')/name).resolve())
    (build/'root').symlink_to(Path('build/root').resolve(), target_is_directory=True)
    (build/'sfos').mkdir()

    state = work/'standalone-state'
    env = os.environ.copy()
    env.pop('SFOS_FS', None)
    env.pop('WIN_APPS', None)
    env['SFOS_DIR'] = str(state)
    app = Path('build/root/bin/hello.exe').resolve()
    result = subprocess.run([str(kernel/'run.sh'), 'exe', str(app)], cwd=kernel, input=b'',
                            capture_output=True, env=env, timeout=90)
    expected = b'Hello from a MinGW main() on SF\n'
    if result.returncode or result.stdout != expected or result.stderr or not (state/'exe.ext4').is_file():
        raise RuntimeError(f'standalone EXE: exit={result.returncode}, stdout={result.stdout!r}, '
                           f'stderr={result.stderr[:1024]!r}')
    record(f'run.sh exe without SFOS: stdout={len(result.stdout)}, exit=0, persistent volume=exe.ext4\n')
    env['WIN_APPS'] = shlex.join(str(Path('build/win', name).resolve()) for name in ('win10.exe', 'sfdevice.sys'))
    app = Path('build/win/win11.exe').resolve()
    result = subprocess.run([str(kernel/'run.sh'), 'exe', str(app)], cwd=kernel, input=b'',
                            capture_output=True, env=env, timeout=90)
    if (result.returncode or result.stderr or b'[pass] delete dispositions' not in result.stdout or
            b'[pass] redirected stdin' not in result.stdout or b'IOCTL=42' not in result.stdout):
        raise RuntimeError(f'standalone win11.exe: exit={result.returncode}, stdout={result.stdout!r}, '
                           f'stderr={result.stderr[:1024]!r}')
    record('Standalone win11.exe verified file operations, child redirection and software driver\n')
    record(subprocess.check_output(['e2fsck', '-fn', state/'exe.ext4'], stderr=subprocess.STDOUT,
                                   timeout=60, text=True))


if __name__ == '__main__':
    seed = Path(sys.argv[1]).resolve(strict=True)
    LOG.write_text('')
    with tempfile.TemporaryDirectory(dir='build') as tmp:
        directory = Path(tmp)
        apps = [Path('build/root/bin/hello.exe'), *map(Path, sys.argv[2:]), *tools(directory)]
        check = subprocess.run([sys.executable, 'tools/winapi.py', '--check', *apps, *sorted(SYSTEM.glob('*.dll')),
                                SYSTEM/'ntoskrnl.exe', SYSTEM/'sc.exe'], stdout=subprocess.PIPE, text=True)
        record(check.stdout)
        check.check_returncode()
        boot(directory, seed, apps, False)
        boot(directory, seed, apps, True)
        host_cli(directory)
        standalone_cli(directory)
    record('Windows ABI, software driver, six upstream executables, SFOS reboot and host CLI verified\n')
