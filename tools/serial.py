"""Drive sfsh through COM1. Match results separately from line discipline echo."""
import os
from pathlib import Path
import pty
import re
import select
import subprocess
import sys
import time


class Serial:
    def __init__(self, command, logfile, terminal=False):
        # Exercise QEMU's terminal mode, including forwarding Ctrl-C to the guest.
        if terminal:
            master,slave=pty.openpty()
            self.input=os.fdopen(master,'wb',buffering=0)
            try:
                self.guest=subprocess.Popen(command,stdin=slave,stdout=subprocess.PIPE)
            finally:
                os.close(slave)
        else:
            self.guest=subprocess.Popen(command,stdin=subprocess.PIPE,stdout=subprocess.PIPE)
            self.input=self.guest.stdin
        self.log = bytearray()
        self.path = Path(logfile)
        self.cursor = 0

    def send(self, text):
        self.input.write(text.encode())
        self.input.flush()

    def expect(self, pattern, timeout=15):
        end = time.monotonic()+timeout
        while True:
            match = re.search(pattern.encode(), self.log[self.cursor:])
            if match:
                result = self.log[self.cursor:self.cursor+match.start()].decode(errors='replace')
                self.cursor += match.end()
                return result
            if not select.select([self.guest.stdout], [], [], max(0,end-time.monotonic()))[0]:
                raise RuntimeError(f'timeout waiting for {pattern}')
            data = os.read(self.guest.stdout.fileno(),4096)
            if not data:
                raise RuntimeError(f'EOF waiting for {pattern}')
            self.log.extend(data.replace(b'\r',b''))

    def close(self):
        self.guest.kill()
        self.guest.wait()
        self.input.close()
        self.path.write_bytes(self.log)
        print(self.log.decode(errors='replace'),end='')


if __name__ == '__main__':
    tty=Serial(sys.argv[1:],'build/shell.log',terminal=True)
    prompt=r'sfsh\$ '
    try:
        tty.expect('sfsh pid=1\n'+prompt)
        checks=[('cd /tmp; pwd','/tmp'),('export CARD=green; echo "$CARD test"','green test'),
                ('echo first >file; echo second >>file; cat <file | cat','first\nsecond'),
                ('false && echo bad || echo $?; true && echo done','1\ndone'),
                ('ls /bin','hello.exe'),('env','CARD=green'),('ps','1 /init'),
                ('mount -t tmpfs none /mnt; echo yes >/mnt/a; cat /mnt/a; umount /mnt','yes'),
                ('glibc','Hello from a Linux main() on SF'),('hello.exe','Hello from a MinGW main() on SF'),
                ('true &','['),('uname -a','Linux sf'),('echo ABC\x7fD','ABD')]
        for line,expected in checks:
            tty.send(line+'\n')
            result=tty.expect(prompt).partition('\n')[2]
            assert expected in result and '\nbad\n' not in '\n'+result, (line,result)
        tty.send('cat\n')
        tty.expect('cat\n')
        time.sleep(.1)
        tty.send('\x03')
        tty.expect(prompt)
        tty.send('echo $?\n')
        tty.expect('\n130\n'+prompt)
        tty.send('\x04')
        tty.expect(r'\[init\] status=0 .*\n')
        assert tty.guest.wait(timeout=3)==1
    finally:
        tty.close()
    print(f'Shell verified {len(checks)+3} checkpoints')
