"""Capture VGA output, optionally typing into sfsh via the QEMU keyboard."""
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


def type_line(qemu,line):
    keys={' ':'spc','\n':'ret','-':'minus','/':'slash'}
    for char in line+'\n':
        code={'type':'qcode','data':keys.get(char,char)}
        events=[{'type':'key','data':{'down':down,'key':code}} for down in [True,False]]
        command(qemu,'input-send-event',events=events)
        time.sleep(.025)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--app', action='store_true', help='save the standalone application capture separately')
parser.add_argument('--shell',action='store_true')
parser.add_argument('command', nargs=argparse.REMAINDER)
args = parser.parse_args()
prefix = 'shell-' if args.shell else 'app-' if args.app else ''
output = Path('build/sfsh.png' if args.shell else f'build/{prefix}window.png')
serial = Path(f'build/{prefix}capture.log')
serial.unlink(missing_ok=True)
target = output.with_suffix('.ppm').resolve()
cmd = [*args.command, '-serial', 'file:' + str(serial), '-qmp', 'stdio', '-display', 'none']
with subprocess.Popen(cmd, text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
    try:
        receive(proc)
        command(proc, 'qmp_capabilities')
        deadline = time.monotonic() + 20
        pending=['uname -a','help','ps','ls /','exit'] if args.shell else []
        prompts=0
        while time.monotonic() < deadline:
            log = serial.read_text() if serial.exists() else ''
            if pending and log.count('sfsh$ ')>prompts:
                type_line(proc,pending.pop(0))
                prompts+=1
            if re.search(r'\[init\] status=0 ticks=\d+ timer switches=\d+\n', log):
                break
            if re.search(r'\[init\] (status=[1-9]|cannot execute)|PANIC ', log) or proc.poll() is not None:
                raise RuntimeError(log)
            time.sleep(0.05)
        else:
            raise TimeoutError('Guest did not complete\n'+log)
        if args.shell and (pending or 'Linux sf 6.1.0-sf' not in log or '1 /init' not in log or '\nproc\n' not in log):
            raise RuntimeError(log)
        command(proc, 'screendump', filename=str(target))
        command(proc, 'quit')
        proc.wait(timeout=3)
    finally:
        if proc.poll() is None:
            proc.kill()

try:
    with Image.open(target) as image:
        image.save(output)
        if args.shell:
            if sum(n for n,c in image.getcolors() if c==(241,245,249))<1000:
                sys.exit('Missing VGA console text')
            print('PS/2 keyboard and VGA verified 2 checkpoints')
        elif not args.app:
            colors = {color for _, color in image.getcolors(maxcolors=image.width*image.height)}
            if not {(36, 100, 82), (241, 245, 249), (24, 46, 64)} <= colors:
                sys.exit('Missing window, caption or text pixels')
        print(f'QEMU VGA {image.width}x{image.height} captured to {output}')
finally:
    target.unlink(missing_ok=True)
