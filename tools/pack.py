"""Build a deterministic SVR4 newc archive from a directory."""
from pathlib import Path
import argparse
import json
from ipaddress import IPv4Address
import os
import shlex
import shutil
import struct
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('root', type=Path)
parser.add_argument('output', type=Path)
parser.add_argument('--app', type=Path, help='replace /init with this Linux ELF or Windows PE')
parser.add_argument('--shell',type=Path,help='use an interactive init')
parser.add_argument('--bash',type=Path,nargs=5,metavar=('BASH','TINFO','TERMINFO','XTERMINFO','BUSYBOX'))
parser.add_argument('--external',action='store_true')
parser.add_argument('--arm64',type=Path,nargs=2,metavar=('APP','LIB'))
parser.add_argument('--arm-root',action='store_true')
parser.add_argument('--win-app', type=Path, action='append', default=[], help='include a PE file in /Windows/Apps')
parser.add_argument('--win-base', type=Path, default=Path('.'), help='base for relative WIN_APPS and EXE paths')
parser.add_argument('--exe', nargs=argparse.REMAINDER, help='start a Windows program with these arguments')
parser.add_argument('--cmd',default='')
parser.add_argument('--options',default='')
parser.add_argument('--dll', type=Path, action='append', default=[], help='add a DLL alongside /init')
args = parser.parse_args()
root = args.root
if args.app and not args.app.is_file():
    parser.error('APP must be a file')
archive = bytearray()


def add(ino, name, mode, data):
    name = name.encode() + b'\0'
    fields = [ino, mode, 0, 0, 1, 0, len(data), 0, 0, 0, 0, len(name), 0]
    archive.extend(b'070701' + b''.join(b'%08x' % x for x in fields))
    archive.extend(name)
    archive.extend(bytes(-len(archive) % 4))
    archive.extend(data)
    archive.extend(bytes(-len(archive) % 4))


def ca_bundle():
    # Use distribution-selected public roots, excluding machine-local additions.
    if 'SF_CA_BUNDLE' in os.environ:
        path=os.environ['SF_CA_BUNDLE']
        if not path:
            return
        data=Path(path).read_bytes()
    else:
        config=Path('/etc/ca-certificates.conf')
        if not config.exists():
            return
        data=b''.join((Path('/usr/share/ca-certificates')/name).read_bytes().rstrip()+b'\n'
                      for name in config.read_text().splitlines() if name.startswith('mozilla/'))
    if not data or b'PRIVATE KEY' in data or b'-----BEGIN CERTIFICATE-----' not in data:
        parser.error('Expected a public PEM CA bundle in SF_CA_BUNDLE')
    add(501,'.sfca',0o100444,data)


def windows_dirs():
    # /Windows is also the backing store for C: on existing SFOS volumes.
    # Keep both Windows runtime directories and the Linux home accessible.
    folders = ['Windows/Windows', 'Windows/Windows/Temp', 'Windows/Windows/Fonts',
               'Windows/System32/drivers', 'Windows/System32/config',
               'Windows/Program Files', 'Windows/Program Files/Common Files',
               'Windows/Program Files (x86)', 'Windows/Program Files (x86)/Common Files',
               'Windows/ProgramData', 'Windows/Users', 'Windows/Users/Public', 'root',
               'root/Desktop', 'root/Documents', 'root/Downloads', 'root/AppData',
               'root/AppData/Roaming', 'root/AppData/Local', 'root/AppData/Local/Temp']
    for i, name in enumerate(folders, 600):
        add(i, name, 0o40700 if name.startswith('root') else 0o40755, b'')
    add(700, 'Windows/Windows/System32', 0o120777, b'/Windows/System32')
    add(701, 'Windows/Users/root', 0o120777, b'/root')


def desktop():
    # Keep the compositor's loader and libraries local, including on musl roots.
    gui=root.parent/'screen'
    add(800,'.sfgui',0o40555,b'')
    clients=('sfscreen','clock','memory','files','terminal')
    files={name:gui/name for name in (*clients,'keymap','sky.rgb')}
    for name in ('xwininfo','wayland-info'):
        path=shutil.which(name)
        if not path:
            parser.error('Missing '+name+' (install x11-utils and wayland-utils)')
        files[name]=Path(path)
    for name in (*clients,'xwininfo','wayland-info'):
        deps=subprocess.check_output(['ldd',files[name]],text=True)
        for line in deps.splitlines():
            parts=line.split()
            if 'not found' in line:
                parser.error('Missing desktop library '+line)
            if len(parts)>=3 and parts[1]=='=>' and parts[2].startswith('/') and '/' not in parts[0]:
                files[parts[0]]=Path(parts[2])
    files['ld-linux-x86-64.so.2']=Path('/lib64/ld-linux-x86-64.so.2')
    notices=[(gui/'notices').read_bytes()]
    for package in ('xkb-data','libwayland-client0','libwayland-server0',
                    'wayland-protocols','wayland-utils','libxcb1','libxcb-shape0','libxau6',
                    'libxdmcp6','libffi8','libdrm2','libc6','x11-utils','libvterm0',
                    'fonts-dejavu-mono','ncurses-base'):
        copyright=Path('/usr/share/doc')/package/'copyright'
        if copyright.exists():
            notices.append(package.encode()+b'\n'+copyright.read_bytes())
    add(899,'.sfgui/NOTICES',0o100444,b'\n\n'.join(notices))
    for i,(name,path) in enumerate(sorted(files.items()),801):
        add(i,'.sfgui/'+name,0o100444 if name in ('sky.rgb','keymap') else 0o100555,path.read_bytes())
    add(900,'.sfgui/xstart',0o120777,b'/.sfgui/sfscreen')
    for i,name in enumerate(('xwininfo','wayland-info'),901):
        add(i,'.sfgui/sf-'+name,0o100555,
            f'#!/bin/sh\nexec /.sfgui/ld-linux-x86-64.so.2 --library-path /.sfgui /.sfgui/{name} "$@"\n'.encode())


def policy():
    path=os.environ.get('SF_POLICY')
    if not path:
        return
    permissions=('disk-write','network','raw','wx','mount','registry-write','service-control','screen-capture')
    try:
        config=json.loads((args.win_base/path).read_text())
        if set(config)!={'mode','deny'} or config['mode'] not in ('enforce','audit'):
            raise ValueError('expected mode enforce or audit and deny rules')
        rules=config['deny']
        if not isinstance(rules,dict) or not 1<=len(rules)<=256:
            raise ValueError('expected 1 to 256 executable labels')
        data=bytearray(b'SF1')
        data.append(config['mode']=='enforce')
        for label,deny in rules.items():
            if label!='*' and (not label.startswith('/') or len(label.encode())>=192 or '\0' in label or
                               any(part in ('','.','..') for part in label[1:].split('/'))):
                raise ValueError(f'expected absolute resolved path or *, got {label!r}')
            if not isinstance(deny,list) or not deny or any(p not in permissions for p in deny):
                raise ValueError(f'expected permission list using {permissions}')
            mask=sum(1<<i for i,p in enumerate(permissions) if p in deny)
            data.extend(struct.pack('<I192s',mask,label.encode()))
        add(503,'.sfpolicy',0o100444,data)
    except (ValueError,TypeError,OSError) as error:
        parser.error(f'SF_POLICY: {error}')


if args.arm64:
    app,lib=args.arm64
    words=shlex.split(args.cmd)
    if len(words)>=64 or any(len(word.encode())>=512 for word in words):
        parser.error('CMD exceeds argv limits')
    add(1,'init',0o100555,app.read_bytes())
    add(2,'lib',0o40555,b'')
    for i,name in enumerate(('ld-linux-aarch64.so.1','libc.so.6','libm.so.6'),3):
        add(i,'lib/'+name,0o100555,(lib/name).read_bytes())
    add(6,'.sfargs',0o100444,b''.join(word.encode()+b'\0' for word in words))
    policy()
    add(0,'TRAILER!!!',0,b'')
    args.output.write_bytes(archive)
    raise SystemExit

def windows(apps):
    mode=os.getenv('WINDOWS', 'wow64')
    if mode not in ('off','win64','wow64'):
        parser.error('Expected WINDOWS=off, win64 or wow64')
    if mode == 'off':
        if apps:
            parser.error('Windows applications require WINDOWS=win64 or wow64')
        return
    add(2,'Windows',0o40755,b'')
    add(3,'Windows/System32',0o40755,b'')
    add(4,'Windows/Apps',0o40755,b'')
    windows_dirs()
    if mode == 'wow64':
        add(710, 'Windows/Windows/SysWOW64', 0o120777, b'/Windows/SysWOW64')
        add(702,'Windows/SysWOW64',0o40755,b'')
        for i,name in enumerate(('ntdll.dll','kernel32.dll','msvcrt.dll'),703):
            path=root/'Windows/SysWOW64'/name
            add(i,'Windows/SysWOW64/'+name,0o100555,path.read_bytes())
    project=Path(__file__).resolve().parent.parent
    modules=project/'runtime/modules.txt'
    add(711,'Windows/COPYING.LIB',0o100444,(project/'third_party/wine/COPYING.LIB').read_bytes())
    files=[root/'Windows/System32'/name for name in modules.read_text().split()]
    if not files:
        parser.error('Missing WinAPI runtime, build it with make winapi')
    if len(apps)>256:
        parser.error('Too many files in /Windows/Apps (maximum 256)')
    seen=set()
    for i,path in enumerate([*files,*apps],5):
        folder='System32' if i<5+len(files) or path.suffix.lower()=='.cpl' else 'Apps'
        name=f'Windows/{folder}/{path.name}'
        if name.lower() in seen or len(name.encode())>=191 or '\\' in name or ':' in name or not path.is_file():
            parser.error(f'Expected a unique Windows executable or DLL, got {path}')
        if len(archive)+path.stat().st_size>64*1024*1024:
            parser.error('Boot archive exceeds 64 MiB')
        seen.add(name.lower())
        add(i,name,0o100555,path.read_bytes())


if args.external:
    try:
        words=shlex.split(args.cmd)
        apps=[*args.win_app,*(args.win_base/path for path in shlex.split(os.environ.get('WIN_APPS','')))]
    except ValueError as error:
        parser.error(str(error))
    stdin=False
    if args.exe is not None:
        if not args.exe or args.cmd:
            parser.error('Expected --exe file.exe [arguments] without --cmd')
        exe=args.win_base/args.exe[0]
        if exe.suffix.lower()!='.exe':
            parser.error('Expected a Windows EXE')
        stdin=not sys.stdin.isatty()
        args.options='sf.exe.stdin' if stdin else 'sf.exe'
        apps.append(exe)
        words=['/Windows/Apps/'+exe.name,*args.exe[1:]]
    if len(words)>64 or any(len(w.encode())>=512 for w in words):
        parser.error('CMD exceeds argv limits')
    data=b''.join(w.encode()+b'\0' for w in [args.options,*words])
    add(1,'.sfroot',0o100444,data)
    policy()
    if os.environ.get('SF_DNS'):
        address,sep,port=os.environ['SF_DNS'].partition(':')
        try:
            address=IPv4Address(address)
            port=int(port) if sep else 53
            if not 1<=port<=65535 or address.is_unspecified:
                raise ValueError
        except ValueError:
            parser.error('Expected SF_DNS=IPv4[:port]')
        add(502,'.sfdns',0o100444,address.packed+struct.pack('<H',port))
    ca_bundle()
    if args.arm_root:
        add(0,'TRAILER!!!',0,b'')
        args.output.write_bytes(archive)
        raise SystemExit
    # Installed distribution commands take priority over the fallback applets.
    if words[:2]==['/.sfinit','sfos']:
        add(910,'.sfbin',0o40555,b'')
        add(911,'.sfbin/busybox',0o100555,(root.parent/'busybox').read_bytes())
        for i,name in enumerate(('ip','ifconfig','route','free','ps','top','df','uptime','nproc'),912):
            add(i,'.sfbin/'+name,0o120777,b'/.sfbin/busybox')
    if not words or words[0]=='/.sfinit':
        add(500,'.sfinit',0o100555,(root.parent/'sfinit').read_bytes())
        if os.getenv('SF_DESKTOP')=='1':
            desktop()
    windows(apps)
    if stdin:
        # Preserve arbitrary bytes and EOF from a finite pipe or redirected file.
        data=sys.stdin.buffer.read(max(0,64*1024*1024-len(archive)+1))
        add(504,'.sfstdin',0o100444,data)
    add(0,'TRAILER!!!',0,b'')
    if len(archive)>64*1024*1024:
        parser.error('Boot archive including stdin exceeds 64 MiB')
    args.output.write_bytes(archive)
    raise SystemExit
if not (args.app or args.shell):
    parser.error('choose --app, --shell, --external or --arm64')
add(1,'init',0o100555,(args.app or args.shell).read_bytes())
policy()
windows([*args.win_app,*(args.win_base/path for path in shlex.split(os.environ.get('WIN_APPS','')))])
ino=1200
for folder in ('bin','lib','lib64','lib/x86_64-linux-gnu'):
    ino+=1
    add(ino,folder,0o40555,b'')
for name in ('lib/ld-musl-x86_64.so.1','lib64/ld-linux-x86-64.so.2','lib/x86_64-linux-gnu/libc.so.6'):
    ino+=1
    add(ino,name,0o100555,(root/name).read_bytes())
if args.app:
    libraries = set()
    for index, dll in enumerate(args.dll, 1):
        if not dll.is_file() or dll.suffix.lower() != '.dll' or dll.name.lower() in libraries:
            parser.error(f'Expected a DLL with a unique name, got {dll}')
        libraries.add(dll.name.lower())
        add(ino+index, dll.name, 0o100555, dll.read_bytes())
elif args.bash:
    ca_bundle()
    if os.getenv('SF_DESKTOP')=='1':
        desktop()
    bash,tinfo,terminfo,xterm,busybox=args.bash
    for folder in ('usr','usr/share','usr/share/terminfo','usr/share/terminfo/l','usr/share/terminfo/x'):
        ino+=1
        add(ino,folder,0o40555,b'')
    for name,path in [('bin/bash',bash),('lib/x86_64-linux-gnu/libtinfo.so.6',tinfo),
                      ('usr/share/terminfo/l/linux',terminfo),('usr/share/terminfo/x/xterm-256color',xterm),
                      ('bin/busybox',busybox)]:
        ino+=1
        add(ino,name,0o100555,path.read_bytes())
    for applet in 'sh cat ls cp mv rm mkdir env uname mount umount ps id date clear echo sleep ping wget head tail grep wc sort touch readlink sync tty stty ip ifconfig route free top df uptime nproc'.split():
        ino+=1
        add(ino,'bin/'+applet,0o120777,b'/bin/busybox')
add(0, 'TRAILER!!!', 0, b'')
args.output.write_bytes(archive)
