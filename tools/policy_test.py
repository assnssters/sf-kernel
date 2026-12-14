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
    shutil.copy2('build/win/policy.exe',root/'producer.exe')
    def boot(name,command,mode,rules,checks):
        policy=work/'policy.json'
        policy.write_text(json.dumps({'mode':mode,'deny':rules}))
        result=subprocess.run(['timeout','30','make','-s','--no-print-directory','boot',f'BOOT_DIR={work}/boot',
                               f'ROOTFS={root}','WIN_APPS=build/win/policy.exe',f'SF_POLICY={policy}',f'CMD={command}'],
                              stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
        text=result.stdout
        Path(f'build/policy-{name}.log').write_text(text)
        print(text,end='')
        event='audit' if mode=='audit' else 'denied'
        checks+=['[init] status=0 ',*(f'[policy] {event} {op} pid=' for ops in rules.values() for op in ops)]
        if result.returncode or any(check not in text for check in checks) or '[exception]' in text or 'PANIC' in text:
            raise SystemExit(f'Policy test failed during {name}')

    for mode in ('audit','enforce','offline'):
        rules={'/policy':['disk-write','raw','wx','mount','service-control','screen-capture'],
               '/Windows/Apps/policy.exe':['registry-write']}
        if mode=='offline':
            rules['/policy'].remove('raw')
            rules['*']=['network']
        boot(mode,f'/policy {mode}','audit' if mode=='audit' else 'enforce',rules,
             ['[pass] ELF disk','[pass] PE inherited disk','[pass] ELF screen capture','[pass] PE inherited screen capture'])
    for mode,expected in [('audit',b'A'),('enforce',b'P')]:
        boot(f'mapping-{mode}',f'/producer.exe produce-{mode}',mode,{'/Windows/Apps/policy.exe':['disk-write']},
             ['[pass] disk policy on inherited and named sections', '[pass] inherited DELETE handle'])
        if subprocess.check_output(['debugfs','-R','cat /mapped.bin',work/'boot/rootfs.ext4'])!=expected:
            raise SystemExit(f'Unexpected mapped file contents in {mode} mode')
        listing=subprocess.check_output(['debugfs','-R','ls -p /',work/'boot/rootfs.ext4'])
        if (b'/delete.bin/' in listing)!=(mode=='enforce'):
            raise SystemExit(f'Unexpected delete disposition in {mode} mode')
        if mode=='enforce' and subprocess.check_output(['debugfs','-R','cat /delete.bin',work/'boot/rootfs.ext4'])!=b'keep':
            raise SystemExit('Inherited DELETE changed the file contents in enforce mode')
print('Both ABIs verified in audit and enforce modes')
