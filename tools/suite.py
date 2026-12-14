"""Run the stages sequentially, collecting the verified counts from this run only."""
import os
from pathlib import Path
import re
import subprocess


total=skipped=0
with Path('build/suite.log').open('w',buffering=1) as log:
    for stage in ('base','shell','storage','rootfs','distros','net','sfrun','interop'):
        command=['make','-s','--no-print-directory','test-'+stage]
        print(' '.join(command),file=log)
        env={**os.environ,'PYTHONUNBUFFERED':'1'}
        # The Python drivers also spawn make. Don't pass a closed GNU make jobserver.
        env.pop('MAKEFLAGS',None)
        with subprocess.Popen(command,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,
                              env=env,text=True,errors='replace') as process:
            count=0
            start_skipped=skipped
            for line in process.stdout:
                log.write(line)
                print(line,end='',flush=True)
                summary=re.fullmatch(r'[\w ]+ verified (\d+) checkpoints\n',line)
                if summary: count+=int(summary[1])
                if line.startswith('SKIP '): skipped+=1
            if process.wait(): raise SystemExit(f'test-{stage} failed')
            if not count and skipped==start_skipped:
                raise SystemExit(f'Missing checkpoint count for {stage}')
            total+=count
    summary=f'SF suite verified {total} checkpoints, {skipped} skipped cases'
    print(summary,file=log)
    print(summary)
