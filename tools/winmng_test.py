"""Run a supplied WinMNG release on a disposable SFOS volume."""
import hashlib
from http.client import HTTPConnection
from http.cookiejar import CookieJar
import json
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
from urllib.parse import urlencode
from urllib.request import build_opener, HTTPCookieProcessor, ProxyHandler

from serial import Serial
from winmng_files import files
from winmng_display import monitor, screenshot, terminal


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


def login(port, password):
    # Use the first-run password for this disposable volume. Each check gets
    # its own browser session, including after the automatic service start.
    base = f'http://127.0.0.1:{port}'
    cookies = CookieJar()
    browser = build_opener(ProxyHandler({}), HTTPCookieProcessor(cookies))
    with browser.open(base+'/login', urlencode({'password': password}).encode(), timeout=45) as response:
        html = response.read()
        if response.url != base+'/' or b'WinMNG' not in html or b'</html>' not in html:
            raise RuntimeError('Missing WinMNG dashboard after login')
        print(f'Dashboard HTTP {response.status}, {len(html)} bytes', flush=True)
    return browser, cookies, base


def logout(browser, base):
    with browser.open(base+'/logout', timeout=10) as response:
        if response.url != base+'/login':
            raise RuntimeError('WinMNG logout did not return to the login page')
    with browser.open(base+'/', timeout=10) as response:
        if response.url != base+'/login':
            raise RuntimeError('Dashboard still accessible after logout')


def dashboard(tty, port, password, service_pid=None):
    browser, cookies, base = login(port, password)

    def resources():
        with browser.open(base+'/api/resource_manager', timeout=15) as response:
            metrics = json.load(response)
        if not all(metrics['availability'].get(key) for key in ('cpu', 'memory', 'disk', 'disk_io', 'network')):
            raise RuntimeError(f"Missing dashboard resources: {metrics['availability']}")
        cpu, ram, disk = metrics['cpu'], metrics['ram'], metrics['disk']
        if (len(cpu['per_core']) != cpu['cores_logical'] or not cpu['per_core'] or not cpu['freq_current'] or
                not all(0 <= usage <= 100 for usage in [cpu['percent'], *cpu['per_core']])):
            raise RuntimeError(f'Unexpected CPU sample: {cpu}')
        if not 0 < ram['used_gb'] <= ram['total_gb']:
            raise RuntimeError(f'Unexpected RAM sample: {ram}')
        if (disk['mount'] != 'C:\\' or disk['fstype'] != 'ext4' or not 0 < disk['used_gb'] <= disk['total_gb']
                or 'sf0' not in metrics['networks']['items']):
            raise RuntimeError(f'Unexpected disk or adapter: {metrics}')
        return metrics

    first = resources()
    with browser.open(base+'/api/processes', timeout=15) as response:
        processes = json.load(response)
    rows = processes['processes']
    apps = [p for p in rows if p['name'].lower() == 'winmng.exe']
    if (processes['status'] != 'ok' or len(apps) != 1 or not any(p['name'] == 'bash' for p in rows)
            or len({p['pid'] for p in rows}) != len(rows) or processes['total'] < len(rows)):
        raise RuntimeError(f'Unexpected process list: {processes}')
    app = apps[0]
    if (app['pid'] <= 0 or (service_pid is not None and service_pid != app['pid']) or
            not 0 < app['mem'] <= 100 or app['user'] != r'SF\root'):
        raise RuntimeError(f'Unexpected WinMNG process: {app}')
    # The first sample has no previous interval. Drive real HTTP traffic until
    # the guest's metrics cache expires, independently of the host's TCG speed.
    deadline = time.monotonic()+15
    while True:
        time.sleep(.25)
        metrics = resources()
        if metrics['sampled_at'] > first['sampled_at']:
            break
        if time.monotonic() >= deadline:
            raise RuntimeError('WinMNG did not refresh its resource counters')
    nic = metrics['networks']['items']['sf0']
    if nic['recv_kbps'] <= 0 or nic['sent_kbps'] <= 0 or not 0 <= metrics['disk']['active_percent'] <= 100:
        raise RuntimeError(f'Missing interval counters: {metrics}')
    print(f"{len(rows)} processes, winmng.exe PID {app['pid']} ({app['mem']}% RAM), "
          f"CPU {metrics['cpu']['percent']}% at {metrics['cpu']['freq_current']} MHz, "
          f"C:\\ ext4 {metrics['disk']['total_gb']} GiB, "
          f"sf0 RX {nic['recv_kbps']} TX {nic['sent_kbps']} kbps", flush=True)
    files(browser, base, service_pid is not None)
    monitor(tty, browser, cookies, base, Path(os.environ['SFOS_DIR']), service_pid is not None)
    logout(browser, base)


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
    password = secrets.token_hex(12)
    first = boot(app, False, password)
    second = boot(app, True, password)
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


def automatic(tty, port, password):
    command(tty, 'sc.exe qc WinMNG', 'START_TYPE: 2')
    deadline = time.monotonic()+30
    while True:
        status = command(tty, 'sc.exe query WinMNG')
        pid = re.search(r'PID: ([1-9][0-9]*)\n', status)
        if '4 RUNNING' in status and pid:
            break
        if '2 START_PENDING' not in status or time.monotonic() >= deadline:
            raise RuntimeError(f'WinMNG did not start automatically: {status}')
        time.sleep(.1)
    fetch(port, '/')
    fetch(port, '/login')
    dashboard(tty, port, password, int(pid[1]))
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


def boot(app, reboot, password):
    with socket.socket() as sock:
        sock.bind(('127.0.0.1', 0))
        port = sock.getsockname()[1]
    os.environ.update(WIN_APPS=shlex.quote(str(app)), SF_FORWARD=f'{port}:8765', SF_QMP=str(app.parent/'qmp'))
    log = 'build/winmng-reboot.log' if reboot else 'build/winmng.log'
    tty = Serial(['timeout', '-k', '4', '210', './run.sh', 'sfos'], log, terminal=True)
    try:
        tty.expect('sfos# ', 40)
        if reboot:
            automatic(tty, port, password)
        tty.send('cd /Windows/Apps\n')
        tty.expect('sfos# ')
        if reboot:
            def check_server(qemu):
                browser, _, base = login(port, password)
                vga, _ = screenshot(browser, base, qemu, app.parent, (1024, 768))
                vga.save('build/winmng-terminal.png')
                logout(browser, base)
            terminal(tty, app.parent, check_server)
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
        if not reboot:
            dashboard(tty, port, password)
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
    print('WinMNG console, SCM restart, auto-start, login, resources, processes, files, display, logout, shutdown, persistence and deletion verified')
