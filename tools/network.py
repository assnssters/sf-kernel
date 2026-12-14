"""BusyBox ping and HTTP over the guest's virtio-net card and QEMU user networking."""
from pathlib import Path
import http.server
import socketserver
import struct
import subprocess
import threading
from distros import image

class Resolver(socketserver.BaseRequestHandler):
    def handle(self):
        query,udp=self.request
        name=b'\x02sf\x04test\x00'
        if query[12:12+len(name)]!=name: return
        end=12+len(name)+4
        question=query[12:end]
        answer=b''
        if question[-4:]==b'\x00\x01\x00\x01':
            answer=b'\xc0\x0c'+struct.pack('!HHIH4B',1,1,60,4,10,0,2,2)
        header=query[:2]+struct.pack('!5H',0x8180,1,int(bool(answer)),0,0)
        udp.sendto(header+question+answer,self.client_address)


class Handler(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path!='/sf': return self.send_error(404)
        payload=b'SF-HTTP-BEGIN\n'+b'0123456789abcdef'*512+b'\nSF-HTTP-END\n'
        self.send_response(200)
        self.send_header('Content-Length',str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)


socket_log=Path('build/sockets.log').read_text()
for test in ['socketpair poll','AF_UNIX pathname','AF_UNIX abstract','AF_INET UDP','TCP bind']:
    assert '[pass] '+test in socket_log, socket_log
print('Socket API verified 5 checkpoints')
root=image('alpine')
if not root:
    print('SKIP Alpine network (download unavailable)')
    raise SystemExit
with http.server.HTTPServer(('127.0.0.1',0),Handler) as server, \
        socketserver.UDPServer(('127.0.0.1',0),Resolver) as dns:
    threading.Thread(target=dns.serve_forever,daemon=True).start()
    threading.Thread(target=server.serve_forever,daemon=True).start()
    cmd=(f'cat /etc/resolv.conf && ping -c 1 -W 3 10.0.2.2 && '
         f'nslookup -type=A sf.test 10.0.2.2:{dns.server_address[1]} && wget -qO- http://10.0.2.2:{server.server_port}/sf')
    p=subprocess.run(['make','-s','--no-print-directory','boot',f'ROOTFS={root}','ROOT_DISK=build/matrix.ext4',
                      f"CMD=/bin/sh -c '{cmd}'",'OPTIONS=sf.strace=1'],
                     stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,timeout=25)
    server.shutdown()
    dns.shutdown()
    Path('build/network.log').write_text(p.stdout)
    print(p.stdout.replace('0123456789abcdef'*512,'[8192 bytes]'))
    assert p.returncode==0 and '[init] status=0 ' in p.stdout
    assert '[strace] ENOSYS nr=38 ' not in p.stdout
    assert 'DHCP 10.0.2.15' in p.stdout and 'nameserver 10.0.2.3' in p.stdout
    assert '1 packets received, 0% packet loss' in p.stdout
    assert 'SF-HTTP-BEGIN\n'+'0123456789abcdef'*512+'\nSF-HTTP-END' in p.stdout
    assert 'sf.test' in p.stdout and 'Address: 10.0.2.2\n' in p.stdout
    print('Network verified 4 checkpoints')
