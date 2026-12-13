"""Exercise the same policy across fork and an ELF to PE exec."""
import json
from pathlib import Path
import shutil
import subprocess
import tempfile

with tempfile.TemporaryDirectory(dir='build') as tmp:
    work=Path(tmp).resolve()
    root=work/'root'
    root.mkdir()
    shutil.copy2('build/policy',root/'policy')
    for mode in ('audit','enforce','offline'):
        rules={'/policy':['disk-write','raw','wx','mount','service-control'], '/Windows/Apps/policy.exe':['registry-write']}
        if mode=='offline':
            rules['/policy'].remove('raw')
            rules['*']=['network']
        policy=work/'policy.json'
        policy.write_text(json.dumps({'mode':'audit' if mode=='audit' else 'enforce','deny':rules}))
        result=subprocess.run(['timeout','30','make','-s','--no-print-directory','boot',f'BOOT_DIR={work}/boot',
                               f'ROOTFS={root}','WIN_APPS=build/win/policy.exe',f'SF_POLICY={policy}',f'CMD=/policy {mode}'],
                              stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
        text=result.stdout
        Path(f'build/policy-{mode}.log').write_text(text)
        print(text,end='')
        event='audit' if mode=='audit' else 'denied'
        checks=['[pass] ELF','[pass] PE','[init] status=0 ',
                *(f'[policy] {event} {op} pid=' for ops in rules.values() for op in ops)]
        if result.returncode or any(check not in text for check in checks):
            raise SystemExit(f'Policy test failed in {mode} mode')
print('Both ABIs verified in audit and enforce modes')
