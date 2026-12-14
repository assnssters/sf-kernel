"""Exercise both PE ABIs and the Windows tools through a real Bash prompt."""
import re
import sys
from serial import Serial

tty=Serial(sys.argv[1:],'build/wincli.log')


def check(command,*patterns,status=0):
    tty.send(command+'\n')
    output=tty.expect('sf# ',30).partition('\n')[2]
    tty.send('echo $?\n')
    code=re.sub(r'\x1b\[[?0-9;]*[a-zA-Z]','',tty.expect('sf# ').partition('\n')[2]).strip()
    if str(status)!=code or any(s not in output for s in patterns):
        raise RuntimeError((command,patterns,output,code))


try:
    tty.expect('sf# ',40)
    check('winrun CmD /c ver','10.0.22621')
    check('winrun cmd /c exit 37',status=37)
    check('winrun /bin/bash','invalid Windows executable',status=193)
    check('cp /bin/bash /tmp/fake.exe && cmd.exe /c Z:/tmp/fake.exe','invalid Windows executable',status=193)
    check('winrun C:/Windows/System32/kernel32.dll','invalid Windows executable',status=193)
    check("cmd.exe /c 'set Greeting=hello world && echo %greeting%'",'hello world\n')
    check("cmd.exe /c 'set PATH=Z:\\bin && HELLO'",'Hello from a MinGW')
    check("echo 'exit 12' | cmd.exe /q /k echo interactive",'interactive\n',status=12)
    # Keep the serial Readline input ASCII even when the guest locale is C.
    check(r'''winrun wow $'Vi\xe1\xbb\x87t Nam \xf0\x9f\x8c\x8f' '' 'a"b\' ''','[pass] PE32 HIGHLOW','UTF-16 I/O','TLS, thread and x64 child')
    check('cat /tmp/Th*.txt','Việt Nam 🌏')
    check('where.exe cmd',r'C:\Windows\System32\cmd.exe')
    check('where.exe C:/Windows/SysWOW64/kernel32.dll',r'SysWOW64\kernel32.dll')
    check('explorer.exe Z:/bin','hello.exe','busybox')
    check('winrun taskmgr','Threads  Image Name','bash','taskmgr.exe')
    check('tasklist.exe | findstr.exe /i TASKLIST','tasklist.exe')
    check('systeminfo.exe','Physical memory:','AMD64')
    check("cmd.exe /c 'hostname && whoami && timeout /t 0'",'SF\n','root\n')
    check('cmd.exe /c ipconfig','sf0','IPv4 Address','Default Gateway')
    check('winrun getmac','sf0')
    check("echo 'file tools' >/tmp/first.txt && winrun xcopy Z:/tmp/first.txt Z:/tmp/second.txt")
    check('winrun fc Z:/tmp/first.txt Z:/tmp/second.txt','No differences encountered')
    check('echo changed >/tmp/second.txt && winrun fc Z:/tmp/first.txt Z:/tmp/second.txt','Files differ',status=1)
    check('attrib.exe Z:/tmp/first.txt','Z:/tmp/first.txt')
    check('tree.exe Z:/tmp','first.txt','second.txt')
    check('winrun notepad Z:/tmp/first.txt','file tools')
    check('more.exe Z:/tmp/first.txt | find.exe tools','file tools')
    check("cmd.exe /c 'cd Z:/tmp && type first.txt && del second.txt && dir /b first.txt'",'file tools','first.txt')
    check("cmd.exe /c 'type Z:/tmp/second.txt || echo recovered'",'recovered')
    key=r"'HKCU\Software\SF'"
    check('regedit.exe add '+key+r" /v Test /d $'Vi\xe1\xbb\x87t Nam'")
    check('reg.exe query '+key,'Test','REG_SZ','Việt Nam')
    check('reg.exe delete '+key+' /v Test /f')
    check('reg.exe query '+key+' /v Test',status=1)
    check('calc.exe 6*7','42\n')
    tty.send('exit 0\n')
    tty.expect(r'\[init\] status=0 .*\n')
    if tty.guest.wait(timeout=5)!=1 or re.search(rb'PANIC|\[exception\]|\[pe\] unresolved',tty.log):
        raise RuntimeError('Windows CLI guest failed')
finally:
    tty.close()
