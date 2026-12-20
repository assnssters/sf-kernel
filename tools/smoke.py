#!/usr/bin/env python3
"""Exercise a disposable SFOS volume through COM1 and QMP."""
import argparse
import json
import os
from pathlib import Path
import re
import select
import socket
import subprocess
import time

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--boot', type=Path, default=Path('build/sfos/boot.img'))
parser.add_argument('--root', type=Path, required=True)
parser.add_argument('--screenshot-delay', type=float, default=12.0,
                    help='seconds to wait after desktop-ready probes before capture')
parser.add_argument('--out', type=Path, required=True)
parser.add_argument('--command', default='lscpu; ifconfig; ip a; lsusb; echo SF_SMOKE_DONE')
parser.add_argument('--desktop', action='store_true', help='launch the XFCE desktop')
parser.add_argument('--plasma', action='store_true', help='launch Plasma and exercise the Win32 display bridge')
parser.add_argument('--apps', action='store_true', help='launch Windows GUI applications in the Plasma desktop')
args = parser.parse_args()
if args.apps and not args.plasma:
    parser.error('--apps requires --plasma')
if args.desktop and args.plasma:
    parser.error('choose either --desktop or --plasma')
args.out.mkdir(parents=True, exist_ok=True)
qmp_path = args.out.resolve() / 'qmp.sock'
qmp_path.unlink(missing_ok=True)
command = ['qemu-system-x86_64', '-accel', 'tcg', '-cpu', 'max', '-m', '2304M', '-smp', '1',
           '-drive', f'format=raw,file={args.boot},if=ide,snapshot=on',
           '-drive', f'format=raw,file={args.root},if=none,id=root,snapshot=on',
           '-device', 'virtio-blk-pci,drive=root,disable-modern=on',
           '-netdev', 'user,id=net0', '-device', 'virtio-net-pci,disable-modern=on,netdev=net0',
           '-display', 'none', '-serial', 'stdio', '-monitor', 'none', '-no-reboot',
           '-qmp', f'unix:{qmp_path},server=on,wait=off',
           '-device', 'isa-debug-exit,iobase=0xf4,iosize=4']
log = bytearray()
with (args.out / 'serial.log').open('wb') as output, subprocess.Popen(
        command, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as guest:
    def expect(text, timeout=120, from_start=False, after=None):
        # A single serial read may collect several adjacent markers; allow a
        # caller to check output that arrived with the preceding marker.
        start = after if after is not None else (0 if from_start else len(log))
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            match = log.find(text.encode(), start)
            if match >= 0:
                return match + len(text.encode())
            if select.select([guest.stdout], [], [], min(1, max(0, deadline-time.monotonic())))[0]:
                chunk = os.read(guest.stdout.fileno(), 16384)
                if not chunk:
                    break
                log.extend(chunk); output.write(chunk); output.flush()
        raise RuntimeError(f'guest did not reach {text!r}; see {output.name}')

    def send(text):
        guest.stdin.write((text + '\n').encode()); guest.stdin.flush()

    try:
        # The generic SFOS image boots to its shell prompt. Start a desktop
        # explicitly below; waiting for its display bridge here deadlocks.
        expect('sfos# ', 180)
        with socket.socket(socket.AF_UNIX) as qmp:
            qmp.connect(str(qmp_path))
            stream = qmp.makefile('rwb', buffering=0)
            stream.readline()
            def execute(name, arguments=None):
                stream.write(json.dumps({'execute': name, 'arguments': arguments or {}}).encode() + b'\n')
                while True:
                    reply = json.loads(stream.readline())
                    if 'return' in reply: return reply['return']
                    if 'error' in reply: raise RuntimeError(reply)
            execute('qmp_capabilities')
            if args.plasma:
                send('export SF_SMOKE_APPS=1; xstart' if args.apps else 'unset SF_SMOKE_APPS; xstart')
                expect('[plasma] Starting KDE Plasma', 90)
                expect('[sf-display] X11', 240)
                if args.apps:
                    for app in ('taskmgr', 'regedit', 'explorer'):
                        expect(f'SF_APP_LAUNCH_{app}', 180, from_start=True)
                        if app == 'explorer':
                            expect('SF_EXPLORER_LAUNCH winefile', 30, from_start=True)
                            expect('[sf-display] Win32 Wine File Manager', 60, from_start=True)
                        else:
                            expect(f'[sf-display] Win32 {app}', 120, from_start=True)
                        execute('human-monitor-command', {'command-line': 'sendkey alt-esc'})
                        time.sleep(1)
                        execute('screendump', {'filename': str(args.out.resolve() / f'{app}.ppm')})
                else:
                    execute('screendump', {'filename': str(args.out.resolve() / 'plasma.ppm')})
                execute('human-monitor-command', {'command-line': 'sendkey alt-esc'})
                expect('[plasma] session ended', 60)
                expect('sfos# ', 30)
            if args.desktop:
                send('export SF_XFCE_SMOKE=1; xstart')
                expect('[xfce] Starting XFCE4', 90)
                expect('[sf-display] X11', 120)
                expect('SF_XFCE_READY_FOR_CAPTURE', 60, from_start=True)
                time.sleep(max(0, args.screenshot_delay))
                execute('screendump', {'filename': str(args.out.resolve() / 'xfce.ppm')})
                execute('human-monitor-command', {'command-line': 'sendkey alt-esc'})
                ended_at = expect('[xfce] session ended', 60)
                expect('sfos# ', 30, after=ended_at)
            send(args.command)
            expect('\nSF_SMOKE_DONE', 120)
            send('exit')
            expect('[init] status=', 45)
        print(log.decode(errors='replace'))
    finally:
        if guest.poll() is None:
            guest.terminate()
            try: guest.wait(timeout=5)
            except subprocess.TimeoutExpired: guest.kill()
        qmp_path.unlink(missing_ok=True)
