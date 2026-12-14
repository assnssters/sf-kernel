"""Capture VGA output, optionally typing into Bash via the QEMU keyboard."""
from pathlib import Path
import argparse
import re
import subprocess
import sys
import time

from PIL import Image
from qmp import receive, command, press, type_line


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--app', action='store_true', help='save the standalone application capture separately')
parser.add_argument('--shell',action='store_true')
parser.add_argument('command', nargs=argparse.REMAINDER)
args = parser.parse_args()
prefix = 'shell-' if args.shell else 'app-' if args.app else ''
output = Path('build/bash.png' if args.shell else f'build/{prefix}window.png')
serial = Path(f'build/{prefix}capture.log')
serial.unlink(missing_ok=True)
target = output.with_suffix('.ppm').resolve()


def exercise_shell(proc, deadline):
    # Readline redisplays the prompt when Down clears the history entry.
    # Wait for the command result and the next prompt before changing VTs.
    cursor = 0

    def expect(pattern):
        nonlocal cursor
        while time.monotonic() < deadline:
            log = serial.read_text() if serial.exists() else ''
            match = re.search(pattern, log[cursor:])
            if match:
                cursor += match.end()
                return
            if proc.poll() is not None or 'PANIC ' in log:
                break
            time.sleep(.02)
        raise RuntimeError(f'Missing {pattern!r}\n{serial.read_text()}')

    def switch(n):
        press(proc, 'ctrl', 'alt', f'f{n}')
        expect(rf'\[tty\] tty{n}\n')  # emitted after VGA redraw

    expect('sf# ')
    type_line(proc, 'uname -a')
    expect('Linux sf 6.1.0-sf')
    expect('sf# ')
    type_line(proc, 'echo ac')
    expect('\nac\n')
    expect('sf# ')
    for key in ('up','down','up','left','b','right','d','ret'):
        press(proc,key)
    expect('\nabcd\n')
    expect('sf# ')
    switch(2)
    type_line(proc, 'touch /tmp/tty2')
    expect(r'\[exec\] ELF64 /bin/busybox ')
    for n in (3,4,1):
        switch(n)
    type_line(proc, 'ls /tmp')
    expect('\ntty2\n')
    expect('sf# ')
    type_line(proc, 'cat /tmp/tty2')
    expect('sf# ')
    type_line(proc, 'exit')


cmd = [*args.command, '-serial', 'file:' + str(serial), '-qmp', 'stdio', '-display', 'none']
with subprocess.Popen(cmd, text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
    try:
        receive(proc)
        command(proc, 'qmp_capabilities')
        deadline = time.monotonic() + (50 if args.shell else 20)
        if args.shell:
            exercise_shell(proc, deadline)
        while time.monotonic() < deadline:
            log = serial.read_text() if serial.exists() else ''
            if re.search(r'\[init\] status=0 ticks=\d+ timer switches=\d+\n', log):
                break
            if re.search(r'\[init\] (status=[1-9]|cannot execute)|PANIC ', log) or proc.poll() is not None:
                raise RuntimeError(log)
            time.sleep(0.05)
        else:
            raise TimeoutError('Guest did not complete\n'+log)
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
