"""Exercise the local Windows service manager without an SFOS download."""
import json
from pathlib import Path
import shlex
import shutil
import subprocess
import tempfile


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
         f'{sc} start Probe reboot && {sc} query && /restricted.exe limited && {sc} stop Probe && {sc} delete Probe',
         {sc: ['wx'], '/restricted.exe': ['service-control']},
         ['START_TYPE: 4', 'ChangeServiceConfig SUCCESS', 'DISPLAY_NAME: New name', 'START_TYPE: 3',
          '[policy] denied network', '[policy] denied wx', '4 RUNNING', '[pass] service-control denies mutation',
          '1 STOPPED', 'DeleteService SUCCESS'])
    text = boot(work, 'removed', volume, f'{probe} removed && echo tasks && /bin/busybox cat /proc/tasks',
                {probe: ['network']}, ['[pass] deletion persisted', '[pass] startup timeout', 'tasks\n', ' /bin/busybox\n'])
    if ' /worker host.exe\n' in text.split('tasks\n')[-1]:
        raise SystemExit('Service process still present after shutdown or timeout')
print('Windows service lifecycle, policy inheritance, persistence, deletion and startup timeout verified')
