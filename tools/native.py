"""Exercise both native backends as a normal user, including image writeback."""
from http.server import BaseHTTPRequestHandler, HTTPServer
import os
from pathlib import Path
import secrets
import subprocess
import threading
from distros import source, image, guest_copy, native_workspace


class Probe(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path!='/probe':
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Length',str(len(token)))
        self.end_headers()
        self.wfile.write(token.encode())


def run(*args,code=0):
    proc=subprocess.run(['./sfrun','--backend',backend,*args],timeout=30,
                        stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,**host)
    if proc.returncode!=code:
        raise RuntimeError(f'{backend}: {args} returned {proc.returncode}, expected {code}\n{proc.stdout}')
    return proc.stdout.strip()


def passed(text):
    results.append(f'[pass] {backend} {text}')
    print(results[-1],flush=True)


results=[]
token=secrets.token_hex(12)
with native_workspace() as (work,uid,host),HTTPServer(('127.0.0.1',0),Probe) as server:
    root=guest_copy(source('busybox'),work,uid)
    archive=guest_copy(source('alpine'),work,uid)
    disk=guest_copy(image('alpine'),work,uid)
    shared=work/'shared'; shared.mkdir()
    (root/'latest').symlink_to('/etc/os-release')
    (root/'root/test').write_text('#!/bin/sh\n/bin/cat ../latest | /bin/cat\necho "$PWD $1" > /share/result\n')
    (root/'root/test').chmod(0o755)
    foreign=root/'foreign'
    elf=bytearray((root/'bin/busybox').read_bytes()[:256]); elf[18:20]=(183).to_bytes(2,'little')
    foreign.write_bytes(elf); foreign.chmod(0o755)
    if not os.getuid(): os.chown(shared,uid,uid)
    threading.Thread(target=server.serve_forever,daemon=True).start()
    try:
        for backend in ['ptrace','sigsys']:
            assert run('-r',root,'--','/bin/id','-u')==str(uid)
            assert run('-0','-r',root,'--','/bin/sh','-c','id -u && id -g')=='0\n0'
            passed(f'host UID {uid}, guest -0 UID/GID 0')
            out=run('-r',root,'-b',f'{shared}:/share','-w','/root','--','/bin/sh','-c',
                    f'./test {backend} && cd /share && /bin/readlink /proc/self/cwd && exit 19',code=19)
            result=shared/'result'
            assert result.read_text()==f'/root {backend}\n' and result.stat().st_uid==uid
            assert out.endswith('ID=busybox\n/share'),out
            passed('bind cwd symlink shebang pipe descendants exit status')
            out=run('-r',root,'--','/bin/sh','-c',
                    'test -c /dev/null && test -d /sys/kernel && test -d /tmp && test -s /etc/resolv.conf && readlink /proc/self/exe')
            assert out=='/bin/busybox',out
            passed('default binds and guest /proc/self/exe')
            assert 'incompatible with x86_64' in run('-r',root,'--','/foreign',code=126)
            passed('foreign ELF rejected')
            url=f'http://127.0.0.1:{server.server_port}/probe'
            assert run('-r',archive,'--','/bin/sh','-c',f'wget -q -T 5 -O - {url}')==token
            passed('unprivileged tar root and BusyBox wget via host TCP')
            assert run('--image',disk,'-w','/root','--','/bin/sh','-c',
                       f'mkdir {backend} && echo {token} >{backend}/record && ln -s /root/{backend}/record last && cat last')==token
            assert run('-r',disk,'--','/bin/sh','-c','cat /root/last && rm /root/last')==token
            passed('lwext4 save, reopen, read and unlink')
            args=['--image',disk,'-w',f'/root/{backend}','--','/bin/sh','-c']
            run(*args,'ln -s record current')
            run(*args,'ln record alias && echo replaced >new && rm current && ln -s new current')
            assert run(*args,'test record -ef alias && cat current && cat alias')==f'replaced\n{token}'
            passed('hard link to existing inode and retargeted symlink survive reopen')
            check=subprocess.run(['e2fsck','-fn',disk],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
            if check.returncode: raise RuntimeError(check.stdout)
            passed('e2fsck -fn clean')
    finally:
        server.shutdown()
summary=f'Native verified {len(results)} checkpoints'
Path('build/native.log').write_text('\n'.join([*results,summary,'']))
print(summary)
