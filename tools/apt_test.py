"""Run Ubuntu apt/dpkg in SFOS on a disposable persistent volume."""
from pathlib import Path
import shlex
import subprocess
import sys
import tempfile
from serial import Serial


source = Path(sys.argv[1]).resolve(strict=True)
log = Path('build/apt.log')


def run(argv, timeout):
    with log.open('ab') as out:
        result = subprocess.run(['timeout', '-k', '5', str(timeout), *argv], stdout=out, stderr=subprocess.STDOUT)
    if result.returncode:
        raise SystemExit(f'Failed: {argv[0]}\n{log.read_text(errors="replace")[-2400:]}')


def verify(text, expected):
    for marker in expected:
        if marker not in text:
            raise SystemExit(f'Missing {marker!r}, see {log}')
    for error in ('[exception]', 'Cannot mmap file', 'E: ', 'W: ', 'Err:', 'setpriv:', 'mandb:', 'fatal error'):
        if error in text:
            raise SystemExit(f'{error!r} in guest output, see {log}')


log.write_text('')
with tempfile.TemporaryDirectory(dir='build') as tmp:
    work = Path(tmp)
    make = ['make', '-s', '--no-print-directory', 'sfos', f'SFOS_DIR={work}', f'SFOS_FS={source}']
    fsck = ['e2fsck', '-fn', work/'rootfs.ext4']
    script = ('cat /etc/os-release; date -u; test ! -e /usr/bin/hello; '
              'lsblk -f; /.sfbin/ip a; /.sfbin/ip route; '
              'apt update; apt install -y hello bc file x11-apps iproute2 pciutils net-tools; '
              'dpkg --audit >/tmp/audit; test ! -s /tmp/audit; test -s /var/cache/man/index.db; '
              'stat -c "owner=%u/%g" /var/cache/man/index.db; '
              'test -x /usr/bin/xclock; hello; file /usr/bin/hello; echo 6*7 | bc')
    command = shlex.join(['/bin/sh', '-ec', script])
    # x11-apps and the hardware tools add more than sixty packages on TCG.
    run([*make, f'CMD={command}', 'OPTIONS='], 1500)
    verify(log.read_text(errors='replace'),
           ['ID=sfos', 'noble InRelease', 'noble-updates InRelease', 'noble-security InRelease',
            '/usr/bin/gpgv ', 'Setting up hello ', 'Setting up bc ', 'Setting up file ',
            'Setting up x11-apps ', 'Setting up man-db ', 'Hello, world!', '/usr/bin/hello: ELF 64-bit', '\n42\n',
            'sfos-root', 'ext4', 'vfat', '10.0.2.15/24', 'default via 10.0.2.2', 'owner=6/12'])
    run(fsck, 60)
    print('Ubuntu indexes verified, packages installed, first e2fsck clean', flush=True)
    # Rebuild the boot disk with the normal init and use its interactive shell.
    tty = Serial(['timeout', '-k', '5', '480', *make], work/'reboot.log')
    try:
        verify(tty.expect('sfos# ', 30), ['SFOS 1', 'external root mounted on /'])
        for line, expected in [
            ('dpkg -s hello bc file x11-apps man-db | grep ^Status', ['Status: install ok installed\n'*5]),
            ('ip -br a && ip route && hostname -I', ['sf0', '127.0.0.1/8', '10.0.2.15/24', 'default via 10.0.2.2']),
            ('ifconfig sf0 && lspci -n && lscpu -ye', ['inet 10.0.2.15', '1af4:', 'CPU', 'ONLINE']),
            ('lsblk -f && df -h / && free -h && nproc', ['sfos-root', 'ext4', '/dev/vda', 'Mem:', '\n1\n']),
            ('ps aux && ls -l /proc/self/fd && ls /proc/1/task', ['PID', '/dev/', '\n1\n']),
            ('setpriv --reuid man --regid man --init-groups -- id', ['uid=6(man) gid=12(man)']),
            ('hello && file /usr/bin/hello && echo 7*8 | bc', ['Hello, world!', '/usr/bin/hello: ELF 64-bit', '\n56\n']),
            ('apt update', ['noble InRelease', 'noble-updates InRelease', 'noble-security InRelease']),
            ('apt install -y hello', ['hello is already the newest version']),
            ('apt install -y --reinstall hello && hello', ['Setting up hello ', 'Hello, world!']),
            ('dpkg --audit > /tmp/audit && test ! -s /tmp/audit', [])
        ]:
            tty.send(line+' && echo ok\n')
            verify(tty.expect('sfos# ', 220).partition('\n')[2], [*expected, 'ok\n'])
        tty.send('exit\n')
        tty.expect(r'\[init\] status=0 .*\n')
        if tty.guest.wait(timeout=5): raise SystemExit('Reboot failed')
    finally:
        tty.close()
        with log.open('ab') as out: out.write(tty.log)
    run(fsck, 60)
    print(f'Packages verified after reboot, second e2fsck clean. See {log}')
