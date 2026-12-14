"""Exercise real unprivileged users, paths, host sockets and image writeback."""
import http.server
import os
from pathlib import Path
import shutil
import subprocess
import threading
from distros import native_workspace, source


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.end_headers()
        self.wfile.write(b'native-network\n')


def check(label, condition):
    if not condition:
        raise RuntimeError(label)
    passed.append(label)
    print('[pass]',label)


def run(backend, *args, status=0):
    result=subprocess.run(['./sfrun','--backend',backend,*args],capture_output=True,text=True,timeout=20,**kwargs)
    log.write(f'{backend} {args!r}, status={result.returncode}\n'+result.stdout+result.stderr)
    if result.returncode!=status:
        raise RuntimeError((args,result.returncode,result.stdout,result.stderr))
    return result.stderr if status else result.stdout


fixture=source('busybox')
if not fixture:
    print('SKIP native integration (static BusyBox unavailable)')
    raise SystemExit
passed=[]
with native_workspace() as (work,kwargs), Path('build/native.log').open('w') as log, \
        http.server.HTTPServer(('127.0.0.1',0),Handler) as server:
    uid=kwargs.get('user',os.getuid())
    log.write(f'Host UID {uid}\n')
    threading.Thread(target=server.serve_forever,daemon=True).start()
    root=work/'root'
    shutil.copytree(fixture,root,symlinks=True)
    (root/'alias').symlink_to('/etc/os-release')
    script=root/'bin/show'
    script.write_text('#!/bin/sh -e\npwd\ncat ../alias\nreadlink /proc/self/exe\nid -u\necho "$1" > /shared/out\n')
    script.chmod(0o755)
    subprocess.run(['mke2fs','-q','-F','-t','ext4','-d',root,work/'disk','32M'],check=True)
    (work/'shared').mkdir()
    for file in [work/'disk',work/'shared']:
        if not os.getuid(): os.chown(file,uid,uid)
    bad=root/'bin/foreign'
    header=bytearray((root/'bin/busybox').read_bytes()[:64]); header[18:20]=(183).to_bytes(2,'little')
    bad.write_bytes(header); bad.chmod(0o755)
    for backend in ('ptrace','trap'):
        out=run(backend,'-r','root','--','/bin/id','-u')
        check(f'{backend} real uid {uid}',uid!=0 and out.strip()==str(uid))
        out=run(backend,'-0','-r','root','-b','shared:/shared','-w','/root','--','/bin/sh','-c',f'/bin/show {backend} | cat')
        check(f'{backend} child exec, shebang, cwd, symlinks, proc, fake root',
              out=='/root\nNAME=BusyBox\nID=busybox\n/bin/busybox\n0\n')
        file=work/'shared/out'
        check(f'{backend} bind write as host uid',file.read_text().strip()==backend and file.stat().st_uid==uid)
        out=run(backend,'-r','root','--','/bin/wget','-qO-',f'http://127.0.0.1:{server.server_port}/sf')
        check(f'{backend} native HTTP',out=='native-network\n')
        err=run(backend,'-r','root','--','/bin/foreign',status=126)
        check(f'{backend} foreign ELF diagnostic','machine 183' in err and 'x86-64' in err)
    server.shutdown()
    run('ptrace','--image','disk','--','/bin/sh','-ec',
        'mkdir -m 750 /data; echo persistent > /data/name; busybox ln /data/name /data/other; '
        'echo discard > /data/old; busybox ln -s /data/name /data/target')
    out=run('trap','--image','disk','--','/bin/sh','-ec',
        'cat /data/target; echo changed >> /data/other; busybox mv /data/other /data/new; '
        'busybox rm /data/old; busybox chmod 640 /data/new')
    check('ptrace image write and trap reopen',out=='persistent\n')
    out=run('ptrace','-r','disk','--','/bin/cat','/data/name')
    check('trap image write and ptrace reopen',out=='persistent\nchanged\n')
    out=run('trap','--image','disk','--','/bin/sh','-ec',
        'test ! -e /data/old; test ! -e /data/other; busybox stat -c "%i %h %a" /data/name /data/new /data')
    a,b,d=out.splitlines()
    check('image hard link after rename and deletion',a==b and a.split()[1]=='2')
    check('image file and directory modes',a.endswith(' 640') and d.endswith(' 750'))
    log.flush()
    fsck=subprocess.run(['e2fsck','-fn',work/'disk'],stdout=log,stderr=log)
    check('native ext4 e2fsck',fsck.returncode==0)
    check('temporary trees cleaned up',not list(work.glob('sfrun-*')))
    print(f'Native integration verified {len(passed)} checkpoints')
