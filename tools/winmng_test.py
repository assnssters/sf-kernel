"""Run a supplied WinMNG release on a disposable SFOS volume."""
import hashlib
from http.client import HTTPConnection
import os
from pathlib import Path
import re
import secrets
import shlex
import shutil
import socket
import subprocess
import sys
import tempfile
import time

from serial import Serial


def fetch(port, path):
    connection = HTTPConnection('127.0.0.1', port, timeout=10)
    try:
        connection.request('GET', path, headers={'Connection': 'close'})
        response = connection.getresponse()
        data = response.read()
        print(f'GET {path} HTTP {response.status}, {len(data)} bytes')
        if path == '/':
            if response.status != 303 or response.getheader('Location') != '/login':
                raise RuntimeError('Missing redirect to /login')
        elif response.status != 200 or b'WinMNG' not in data or b'</html>' not in data:
            raise RuntimeError('Incomplete WinMNG login page')
    finally:
        connection.close()


def run(work, seed, program):
    app = work/'winmng.exe'
    shutil.copyfile(program, app)
    print(hashlib.sha256(app.read_bytes()).hexdigest(), app.name, flush=True)
    subprocess.run([sys.executable, 'tools/winapi.py', '--check', app], check=True)
    os.environ.update(SFOS_DIR=str(work), SFOS_FS=str(seed), WIN_APPS='', SF_FORWARD='')
    result = subprocess.run(['./run.sh', 'exe', app, '--help'], input=b'', capture_output=True, timeout=60)
    if result.returncode or result.stderr or b'WinMNG' not in result.stdout or b'--host' not in result.stdout:
        raise RuntimeError((result.returncode, result.stdout[:256], result.stderr[:1024]))
    print('winmng.exe --help exited 0')
    first = boot(app, False)
    second = boot(app, True)
    if first != second:
        raise RuntimeError('WinMNG configuration changed after reboot')


def command(tty, line, *expected):
    tty.send(line+' && echo done\n')
    text = re.sub(r'\x1b\[[?0-9;]*[a-zA-Z]', '', tty.expect('sfos# ', 40)).partition('\n')[2]
    if 'done\n' not in text or any(marker not in text for marker in expected):
        tty.send('tail /root/.winmng/winmng.log\n')
        tty.expect('sfos# ')
        raise RuntimeError(f'{line}: {text!r}')
    return text


def automatic(tty, port):
    command(tty, 'sc.exe qc WinMNG', 'START_TYPE: 2')
    deadline = time.monotonic()+30
    while True:
        status = command(tty, 'sc.exe query WinMNG')
        if '4 RUNNING' in status and re.search(r'PID: [1-9][0-9]*\n', status):
            break
        if '2 START_PENDING' not in status or time.monotonic() >= deadline:
            raise RuntimeError(f'WinMNG did not start automatically: {status}')
        time.sleep(.1)
    fetch(port, '/')
    fetch(port, '/login')
    command(tty, 'sc.exe stop WinMNG', '1 STOPPED', 'PID: 0', 'WIN32_EXIT_CODE: 0')


def service(tty, port, reboot):
    binary = r'C:\Apps\winmng.exe --windows-service --root C:\Users\root\.winmng'
    if not reboot:
        command(tty, 'sc.exe create WinMNG binPath= '+shlex.quote(binary), 'CreateService SUCCESS')
    command(tty, 'sc.exe qc winmng', binary)
    command(tty, 'sc.exe query WinMNG', '1 STOPPED', 'PID: 0')
    previous = None
    for attempt in range(2):
        text = command(tty, 'sc.exe start WinMNG', '4 RUNNING', 'WIN32_EXIT_CODE: 0')
        pid = re.search(r'PID: ([1-9][0-9]*)\n', text)
        if not pid or pid[1] == previous:
            raise RuntimeError('Expected a new WinMNG service PID')
        previous = pid[1]
        command(tty, 'sc.exe interrogate WinMNG', '4 RUNNING', pid[0])
        fetch(port, '/')
        fetch(port, '/login')
        if not reboot and attempt==1:
            command(tty, 'sc.exe config WinMNG start= auto', 'ChangeServiceConfig SUCCESS')
            return  # Leave WinMNG running to exercise the system shutdown control.
        command(tty, 'sc.exe stop WinMNG', '1 STOPPED', 'PID: 0', 'WIN32_EXIT_CODE: 0', 'SERVICE_EXIT_CODE: 0')
    command(tty, 'sc.exe delete WinMNG', 'DeleteService SUCCESS')
    command(tty, '! sc.exe query WinMNG', 'OpenService FAILED 1060')


def boot(app, reboot):
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    os.environ.update(WIN_APPS=shlex.quote(str(app)), SF_FORWARD=f'{port}:8765')
    log = 'build/winmng-reboot.log' if reboot else 'build/winmng.log'
    tty = Serial(['timeout', '-k', '4', '160', './run.sh', 'sfos'], log, terminal=True)
    password = secrets.token_hex(12)
    try:
        tty.expect('sfos# ', 40)
        if reboot:
            automatic(tty, port)
        tty.send('cd /Windows/Apps\n')
        tty.expect('sfos# ')
        tty.send('./winmng.exe\n')
        prompt = r'Create WinMNG password .*: |WinMNG listening on http://0\.0\.0\.0:8765'
        tty.expect(prompt)
        if b'Create WinMNG password' in tty.log:
            if reboot:
                raise RuntimeError('WinMNG repeated first-run setup on reboot')
            tty.send(password+'\n')
            tty.expect('Confirm password: ')
            tty.send(password+'\n')
            tty.expect(r'WinMNG listening on http://0\.0\.0\.0:8765', 45)
        fetch(port, '/')
        for _ in range(3):
            fetch(port, '/login')
        tty.send('\x03')
        tty.expect('sfos# ')
        service(tty, port, reboot)
        tty.send('sha256sum /root/.winmng/config.json\n')
        text = re.sub(r'\x1b\[[?0-9;]*[a-zA-Z]', '', tty.expect('sfos# '))
        checksum = re.search(r'^([0-9a-f]{64})  /root/\.winmng/config.json$', text, re.M)
        if not checksum:
            raise RuntimeError('Missing WinMNG configuration in the shared profile')
        tty.send('exit 0\n')
        if not reboot:
            tty.expect(r'\[scm\] shutdown WinMNG exit=0\n')
        tty.expect(r'\[init\] status=0 .*\n')
        if tty.guest.wait(timeout=8) or re.search(rb'PANIC|\[exception\]|panicked at|\[pe\] unresolved', tty.log):
            raise RuntimeError('WinMNG guest failed')
    finally:
        if tty.guest.poll() is None:
            tty.guest.terminate()
            tty.guest.wait(timeout=8)
        tty.log = tty.log.replace(password.encode(), b'[test input]')
        tty.close()
    subprocess.run(['e2fsck', '-fn', app.parent/'rootfs.ext4'], check=True)
    return checksum[1]


if __name__ == '__main__':
    with tempfile.TemporaryDirectory(dir='build') as temp:
        run(Path(temp).resolve(), Path(sys.argv[1]).resolve(strict=True), Path(sys.argv[2]).resolve(strict=True))
    print('WinMNG console, SCM restart, auto-start, redirect, login HTML, controls, shutdown, persistence and deletion verified')
