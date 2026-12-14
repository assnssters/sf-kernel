"""Exercise the local Windows service manager without an SFOS download."""
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile
import time
from serial import Serial


def boot(work, name, root, script, rules, expected):
    policy = work/'policy.json'
    policy.write_text(json.dumps({'mode': 'enforce', 'deny': rules}))
    command = '/bin/busybox sh -ec ' + shlex.quote(script)
    result = subprocess.run(['timeout', '90', 'make', '-s', '--no-print-directory', 'boot',
                             f'BOOT_DIR={work}', f'ROOTFS={root}', 'WIN_APPS=build/win/services.exe',
                             f'SF_POLICY={policy}', f'CMD={command}', 'OPTIONS=sf.quiet=1', 'NIC=-nic none'],
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    text = result.stdout
    Path(f'build/services-{name}.log').write_text(text)
    print(text, end='', flush=True)
    missing = [marker for marker in [*expected, '[init] status=0 '] if marker not in text]
    if result.returncode or missing or '[exception]' in text or 'PANIC' in text:
        raise SystemExit(f'Windows service test failed during {name}, missing {missing}')
    subprocess.run(['e2fsck', '-fn', work/'rootfs.ext4'], check=True)
    return text


def session(work, denied):
    policy = work/'policy.json'
    policy.write_text(json.dumps({'mode': 'enforce', 'deny': {'/.sfinit': ['service-control' if denied else 'wx']}}))
    name = 'blocked' if denied else 'auto'
    tty = Serial(['timeout', '50', 'env', f'SFOS_DIR={work}', f'SF_POLICY={policy}', './run.sh', 'sfos'],
                 f'build/services-{name}.log', terminal=True)
    try:
        tty.expect('sfos# ', 30)
        deadline = time.monotonic()+12
        while True:
            tty.send('sc.exe query\n')
            status = tty.expect('sfos# ')
            if denied:
                if status.count('1 STOPPED\n') != 16 or status.count('WIN32_EXIT_CODE: 5\n') != 16:
                    raise RuntimeError(f'Auto-start policy failed: {status}')
                break
            if status.count('4 RUNNING\n') == 14 and status.count('WIN32_EXIT_CODE: 0\n') == 15:
                break
            if time.monotonic() >= deadline or status.count('1 STOPPED\n') > 1:
                raise RuntimeError(f'Auto-start failed: {status}')
            time.sleep(.1)
        tty.send('exit 0\n')
        tty.expect(r'\[init\] status=0 .*\n')
        if tty.guest.wait(timeout=5) or b'PANIC' in tty.log or b'[exception]' in tty.log:
            raise RuntimeError('Service session failed')
        if denied:
            expected = [b'[policy] denied service-control pid=1 /.sfinit', b'auto-start failed Probe error=5']
        else:
            expected = [b'auto-start failed Missing error=2', b'[policy] denied network', b'[policy] denied wx',
                        b'[scm] shutdown Probe exit=0', b'[scm] shutdown timeout Slow']
            expected += [f'[scm] shutdown StopOnly{i} exit=0'.encode() for i in range(13)]
        if any(marker not in tty.log for marker in expected):
            raise RuntimeError(f'Missing service events in {name} session')
    finally:
        tty.close()
    subprocess.run(['e2fsck', '-fn', work/'rootfs.ext4'], check=True)


with tempfile.TemporaryDirectory(dir='build') as tmp:
    work = Path(tmp).resolve()
    root = work/'root'
    (root/'bin').mkdir(parents=True)
    for src, target in [('build/busybox', 'bin/busybox'), ('build/win/services.exe', 'worker host.exe'),
                        ('build/win/services.exe', 'restricted.exe')]:
        shutil.copyfile(src, root/target)
        (root/target).chmod(0o755)
    volume = work/'rootfs.ext4'
    probe = '/Windows/Apps/services.exe'
    sc = '/Windows/System32/sc.exe'
    database = '/Windows/System32/config/SFServices'
    boot(work, 'install', root, f'{probe} install && /restricted.exe limited && '
         f'if /bin/busybox rm {database}; then exit 1; fi',
         {probe: ['network'], '/restricted.exe': ['service-control']},
         ['[pass] manager and service rights', '[pass] exit before dispatcher', '[pass] service arguments',
          '[policy] denied network', '[policy] denied service-control', '[pass] service-control denies mutation'])
    # Only the original installer had a network restriction. Start through
    # sc.exe under a different rule to test both sources of inherited limits.
    boot(work, 'reboot', volume,
         f'{sc} qc probe && {sc} config Probe start= demand DisplayName= "New name" && {sc} qc Probe && '
         f'{sc} start Probe reboot && {sc} query && /restricted.exe limited && {sc} stop Probe && '
         f'{sc} config Probe start= auto && {sc} qc Probe && '
         f"{sc} create Slow start= auto binPath= '\"Z:\\worker host.exe\" --stall'",
         {sc: ['wx'], '/restricted.exe': ['service-control']},
         ['START_TYPE: 4', 'ChangeServiceConfig SUCCESS', 'DISPLAY_NAME: New name', 'START_TYPE: 3',
          '[policy] denied network', '[policy] denied wx', '4 RUNNING', '[pass] service-control denies mutation',
          '1 STOPPED', 'START_TYPE: 2', 'CreateService SUCCESS'])
    session(work, True)
    session(work, False)
    if subprocess.check_output(['debugfs', '-R', 'cat /shutdown.txt', volume]) != b'SHUTDOWN':
        raise SystemExit('Shutdown handler did not finish writing before unmount')
    if subprocess.check_output(['debugfs', '-R', 'cat /timeout.bin', volume]) != b'timeout':
        raise SystemExit('Mapped service data lost on shutdown timeout')
    # Make expands CMD before the guest shell sees its loop variable.
    boot(work, 'delete', volume, f'/bin/busybox rm /timeout.bin && {sc} query Probe && {sc} delete Probe && {sc} delete Missing && {sc} delete Slow && '
         f'for i in 0 1 2 3 4 5 6 7 8 9 10 11 12; do {sc} delete StopOnly$$i; done',
         {probe: ['network']}, ['1 STOPPED', 'WIN32_EXIT_CODE: 1077', 'DeleteService SUCCESS'])
    text = boot(work, 'removed', volume, f'{probe} removed && echo tasks && /bin/busybox cat /proc/tasks',
                {probe: ['network']}, ['[pass] deletion persisted', '[pass] startup timeout', 'tasks\n', ' /bin/busybox\n'])
    if ' /worker host.exe\n' in text.split('tasks\n')[-1]:
        raise SystemExit('Service process still present after shutdown or timeout')
    if subprocess.check_output(['debugfs', '-R', 'cat /timeout.bin', volume]) != b'timeout':
        raise SystemExit('Mapped service data lost on startup timeout')
print('Windows service lifecycle, auto-start, shutdown writes, policy, persistence, deletion and timeouts verified')
