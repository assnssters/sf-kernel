"""Serve local DNS and HTTP via QEMU SLIRP to Alpine wget or a WinSock client."""
from http.server import BaseHTTPRequestHandler, HTTPServer
import hashlib
import os
from pathlib import Path
import re
import secrets
import shutil
from socketserver import BaseRequestHandler, UDPServer
import struct
import subprocess
import sys
import tempfile
import threading
from distros import source
from rootfs import extract

nic=os.environ.get('SF_NIC','virtio')
drivers={'virtio':('virtio-net','VirtIO Ethernet'), 'e1000':('e1000','Intel 82540EM'), 'rtl8139':('rtl8139','Realtek RTL8139')}
if nic not in drivers: raise SystemExit('Expected SF_NIC=virtio, e1000 or rtl8139')
driver,description=drivers[nic]
suffix='' if nic=='virtio' else '-'+nic
body='SF over HTTP '+secrets.token_hex(12)
# Cross the receive ring boundary several times. Vary each 256-byte block
# so that a reused DMA buffer with stale bytes fails the integrity check.
payload=(body+'\n').encode()+bytes((i^(i>>8)^(i>>16))&255 for i in range(256*1024))
class DNS(BaseRequestHandler):
    def handle(self):
        query,sock=self.request
        question=b'\x05probe\x02sf\x04test\0\0\x01\0\x01'
        missing=b'\x07missing'+question[6:]
        if query[12:12+len(missing)]==missing:
            sock.sendto(query[:2]+struct.pack('!HHHHH',0x8183,1,0,0,0)+missing,self.client_address)
            self.server.negative=True
            return
        if query[12:12+len(question)]!=question: return
        header=query[:2]+struct.pack('!HHHHH',0x8180,1,1,0,0)
        record=struct.pack('!HHHIH4B',0xc00c,1,1,60,4,10,0,2,2)
        sock.sendto(header+question+record,self.client_address)
        self.server.answered=True

class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path!='/probe':
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Length',str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

def windows(server,dns):
    with tempfile.TemporaryDirectory(dir='build') as tmp:
        root=Path(tmp)/'root'
        root.mkdir()
        result=subprocess.run(['timeout','30','make','-s','--no-print-directory','boot',f'BOOT_DIR={tmp}/boot',f'SF_NIC={nic}',
                               f'ROOTFS={root}', 'WIN_APPS=build/win/winsock.exe',f'SF_DNS=10.0.2.2:{dns.server_address[1]}',
                               f'CMD=/Windows/Apps/winsock.exe {server.server_port}'],
                              stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    Path(f'build/winsock{suffix}.log').write_text(result.stdout)
    print(result.stdout,end='')
    checks=[f'[net] sf0 {driver}',f'[pass] sf0 {description}',body,'[pass] 256 KiB','[init] status=0 ']
    if result.returncode or not dns.answered or not dns.negative or any(s not in result.stdout for s in checks):
        raise SystemExit('WinSock guest or local DNS/HTTP check failed')
    print(f'WinSock on {driver} verified DNS A, NXDOMAIN, raw IPv4 loopback, polling, TCP restart and HTTP')


winsock=sys.argv[1:]==['--winsock']
if not winsock:
    archive=source('alpine')
    if not archive:
        raise SystemExit('Alpine rootfs unavailable')
    target=Path('build/network')
    if target.exists(): shutil.rmtree(target)
    root=extract(archive,target)
    shutil.copy2('build/nettest',root/'nettest')
with HTTPServer(('127.0.0.1',0),Handler) as server,UDPServer(('127.0.0.1',0),DNS) as dns:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    dns.answered=dns.negative=False
    threading.Thread(target=dns.serve_forever,daemon=True).start()
    url=f'http://10.0.2.2:{server.server_port}/probe'
    lookup=f'nslookup -type=A probe.sf.test 10.0.2.2:{dns.server_address[1]}'
    commands=(f'cat /etc/resolv.conf && /nettest && busybox route -n && {lookup} && ping -c 1 -W 3 10.0.2.2 && '
              f'wget -q -T 10 -O /tmp/response {url} && sha256sum /tmp/response && busybox ifconfig -a')
    try:
        if winsock:
            windows(server,dns)
            raise SystemExit(0)
        result=subprocess.run(['timeout','30','make','-s','--no-print-directory','boot','BOOT_DIR=build/net-boot',f'ROOTFS={root}',f'SF_NIC={nic}',
                               f"CMD=/bin/sh -c '{commands}'",'OPTIONS=sf.strace=1'],
                              stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True)
    finally:
        server.shutdown()
        dns.shutdown()
out=result.stdout
Path(f'build/network{suffix}.log').write_text(out)
print(out,end='')
checks=['[net] DHCP 10.0.2.', 'nameserver 10.0.2.3', '[pass] AF_UNIX', '[pass] Unix listener', '[pass] UDP', '[pass] TCP',
        '[pass] Linux lo and sf0','[pass] Unix datagrams','inet addr:10.0.2.15','inet addr:127.0.0.1','HWaddr 52:54:00:12:34:56',
        'Address: 10.0.2.2', '1 packets received',f'[net] sf0 {driver}',hashlib.sha256(payload).hexdigest()+'  /tmp/response']
missing=[text for text in checks if text not in out]
routes=[line.split() for line in out.splitlines() if line.endswith(' sf0')]
for route in (['0.0.0.0','10.0.2.2','0.0.0.0','UG'],['10.0.2.0','0.0.0.0','255.255.255.0','U']):
    if not any(row[:4]==route for row in routes): missing.append('route '+' '.join(route))
stats=re.search(r'^sf0\s+Link encap:Ethernet.*?RX bytes:(\d+).*?TX bytes:(\d+)',out,re.M|re.S)
if not stats or int(stats[1])<len(payload) or not int(stats[2]): missing.append('sf0 byte counters')
if result.returncode or missing or not dns.answered or '[init] status=0 ' not in out:
    raise SystemExit(f'Network test failed ({result.returncode}), missing {missing}')
print(f'Linux on {driver} verified ifconfig, routes and SHA-256 of the 256 KiB transfer')
