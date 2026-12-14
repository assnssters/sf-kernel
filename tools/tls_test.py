"""Run an unmodified distribution curl against an ephemeral HTTPS origin in QEMU."""
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
import os
import re
import secrets
import shutil
import ssl
import subprocess
import tempfile
import threading


body='SF TLS '+secrets.token_hex(16)


class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header('Content-Length',str(len(body)+1))
        self.end_headers()
        self.wfile.write((body+'\n').encode())


def guest(work,port,ca,host,expected):
    cmd=f'/bin/curl -fsS --max-time 8 --resolve {host}:{port}:10.0.2.2 https://{host}:{port}/'
    result=subprocess.run(['timeout','30','make','-s','--no-print-directory','boot',
                           f'BOOT_DIR={work}/boot',f'ROOTFS={work}/root',f'CMD={cmd}'],
                          stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,
                          env=dict(os.environ,SF_CA_BUNDLE=str(ca)))
    print(result.stdout,end='')
    if f'[init] status={expected<<8} ' not in result.stdout or (body in result.stdout)!=(expected==0):
        raise SystemExit(f'Unexpected curl result for {host}')


with tempfile.TemporaryDirectory(dir='build') as tmp:
    work=Path(tmp).resolve()
    root=work/'root'
    (root/'bin').mkdir(parents=True)
    curl=Path('/usr/bin/curl')
    shutil.copy2(curl,root/'bin/curl')
    for dep in re.findall(r'(/\S+) \(0x',subprocess.check_output(['ldd',curl],text=True)):
        target=root/dep.lstrip('/')
        target.parent.mkdir(parents=True,exist_ok=True)
        shutil.copy2(dep,target)
    for name in ('server','other'):
        subprocess.run(['openssl','req','-x509','-newkey','ec','-pkeyopt','ec_paramgen_curve:prime256v1',
                        '-nodes','-keyout',work/(name+'.key'),'-out',work/(name+'.pem'),'-days','1',
                        '-subj','/CN=guest.sf.test','-addext','subjectAltName=DNS:guest.sf.test'],check=True)
    ctx=ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.load_cert_chain(work/'server.pem',work/'server.key')
    with HTTPServer(('127.0.0.1',0),Handler) as server:
        server.socket=ctx.wrap_socket(server.socket,server_side=True)
        threading.Thread(target=server.serve_forever,daemon=True).start()
        try:
            guest(work,server.server_port,work/'server.pem','guest.sf.test',0)
            guest(work,server.server_port,work/'server.pem','wrong.sf.test',60)
            certs=root/'etc/ssl/certs'
            certs.mkdir(parents=True)
            shutil.copy2(work/'other.pem',certs/'ca-certificates.crt')
            guest(work,server.server_port,work/'server.pem','guest.sf.test',60)
        finally:
            server.shutdown()
print('HTTPS verified with curl, wrong name and untrusted issuer rejected, guest roots take precedence')
