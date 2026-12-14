"""Capture a QEMU framebuffer and exercise the PS/2 keyboard in sfsh."""
from pathlib import Path
import argparse
import json
import re
import subprocess
import sys
import time

from PIL import Image


def receive(qemu):
    while True:
        obj = json.loads(qemu.stdout.readline())
        if 'event' not in obj:
            return obj


def command(qemu, name, **args):
    qemu.stdin.write(json.dumps({'execute': name, 'arguments': args}) + '\n')
    qemu.stdin.flush()
    reply = receive(qemu)
    if 'error' in reply:
        raise RuntimeError(reply['error'])


parser = argparse.ArgumentParser(description=__doc__)
mode=parser.add_mutually_exclusive_group()
mode.add_argument('--app', action='store_true', help='save the standalone application capture separately')
mode.add_argument('--shell', action='store_true', help='type commands into sfsh using QMP send-key')
mode.add_argument('--rootfs', action='store_true', help='capture output from a rootfs command')
parser.add_argument('command', nargs=argparse.REMAINDER)
args = parser.parse_args()
prefix = 'app-' if args.app else 'shell-' if args.shell else 'rootfs-' if args.rootfs else ''
output = Path(f'build/{prefix}window.png')
serial = Path(f'build/{prefix}capture.log')
serial.unlink(missing_ok=True)
target = output.with_suffix('.ppm').resolve()
cmd = [*args.command, '-serial', 'file:' + str(serial), '-qmp', 'stdio', '-display', 'none']
with subprocess.Popen(cmd, text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
    try:
        receive(proc)
        command(proc, 'qmp_capabilities')
        deadline = time.monotonic() + 20
        lines=['help','uname -a','ls /bin','echo hello > /tmp/demo','cat /tmp/demo | cat','ps','exit'] if args.shell else []
        sent=0
        while time.monotonic() < deadline:
            log = serial.read_text() if serial.exists() else ''
            if sent<len(lines) and log.count('sfsh$ ' )>sent:
                for c in lines[sent]+'\n':
                    key={' ':'spc','/':'slash','-':'minus','\n':'ret','>':'dot','|':'backslash'}.get(c,c)
                    keys=['shift',key] if c in '>|' else [key]
                    command(proc,'send-key',keys=[{'type':'qcode','data':k} for k in keys],**{'hold-time':12})
                    time.sleep(.035)
                sent+=1
            if re.search(r'\[init\] status=0 ticks=\d+ timer switches=\d+\n', log):
                if args.shell and ('\nhello\n' not in log or 'Linux sf ' not in log or '1 /init' not in log):
                    raise RuntimeError(log)
                break
            if re.search(r'\[init\] (status=[1-9]|cannot execute)|PANIC ', log) or proc.poll() is not None:
                raise RuntimeError(log)
            time.sleep(0.05)
        else:
            raise TimeoutError('Guest did not complete')
        command(proc, 'screendump', filename=str(target))
        command(proc, 'quit')
        proc.wait(timeout=3)
    finally:
        if proc.poll() is None:
            proc.kill()

try:
    with Image.open(target) as image:
        image.save(output)
        if args.shell or args.rootfs:
            if image.getcolors(maxcolors=2) is None or len(image.getcolors())!=2:
                sys.exit('Missing console text or unexpected framebuffer colors')
        elif not args.app:
            colors = {color for _, color in image.getcolors(maxcolors=image.width*image.height)}
            if not {(36, 100, 82), (241, 245, 249), (24, 46, 64)} <= colors:
                sys.exit('Missing window, caption or text pixels')
        print(f'QEMU VGA {image.width}x{image.height} captured to {output}')
finally:
    target.unlink(missing_ok=True)
