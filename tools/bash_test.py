"""Exercise Readline over serial, including edits to a previous command."""
import re
import sys
from serial import Serial

tty=Serial(sys.argv[1:],'build/bash.log',terminal=True)
try:
    tty.expect('sf# ',40)
    tty.send('echo ac\n')
    tty.expect('\n.*ac\n.*sf# ')
    tty.send('\033[A')
    tty.expect('echo ac')
    tty.send('\033[D'+'b\033[Cd\n')
    tty.expect('\n.*abcd\n.*sf# ')
    for command,expected in [('echo "$SHELL $BASH_VERSION"',r'/bin/bash [45]\.'),
                             ('\033[A\033[B'+'echo next','next\n'),
                             ('ls /bin | grep bash','bash\n'),
                             ('hello.exe','Hello from a MinGW main')]:
        tty.send(command+'\n')
        result=tty.expect('\n[^\n]*sf# ').partition('\n')[2]+'\n'
        if not re.search(expected,result):
            raise RuntimeError((expected,result))
    tty.send('exit\n')
    tty.expect(r'\[init\] status=0 .*\n')
    if tty.guest.wait(timeout=3)!=1:
        raise RuntimeError('QEMU exit failed')
finally:
    tty.close()
print('Bash, history, all four arrows, pipe and PE launch verified')
