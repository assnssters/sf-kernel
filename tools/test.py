"""Run the real guest, require its serial diagnostics and debug-exit status."""
from pathlib import Path
import re
import subprocess
import sys

try:
    guest = subprocess.run(sys.argv[1:], timeout=20, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    log = guest.stdout.decode(errors='replace').replace('\r', '')
except subprocess.TimeoutExpired as exc:
    log = (exc.stdout or b'').decode(errors='replace').replace('\r', '')
    Path('build/serial.log').write_text(log)
    print(log, end='')
    sys.exit('Guest timed out')
print(log, end='')
Path('build/serial.log').write_text(log)
required = [r'PMM heap page isolation', r'ELF64 /init pid=1 ring=3', r'PID 1 musl user space',
            r'VFS ext2 dev proc sys tmp FD', r'vector=14 .* error=0x7', r'fork wait mmap',
            r'FAT32 fragmented cluster chain', r'PTY isolation, canonical and raw I/O, resize, interrupt and hangup',
            r'Win32 CONIN\$ CONOUT\$ PTY Unicode, redirection, inherited rights, resize, short writes and Ctrl\+C',
            r'Win32 AttachConsole, FreeConsole, process list, pipe preservation and shared Ctrl\+C',
            r'munmap reclaims data and empty page tables before exit',
            r'failed ELF and PE execve preserve process', r'32 fork exit wait cycles reclaim all pages',
            r'signals rt_sigreturn clone futex', r'timer concurrent processes', r'Linux ELF execve',
            r'Linux SA_SIGINFO ucontext signal mask', r'SIGCHLD before and during sigsuspend',
            r'PT_INTERP /lib/ld-musl-x86_64.so.1', r'dynamic PIE musl pid=',
            r'musl pthread mutex TLS join',
            r'PT_INTERP /lib64/ld-linux-x86-64.so.2', r'Hello from a Linux main\(\) on SF',
            r'PE32\+ /bin/hello.exe', r'Hello from a MinGW main\(\) on SF',
            r'PE32\+ /bin/window.exe', r"MinGW WinMain received 'exec' and displayed MessageBoxA",
            r'DLL ordinal import DllMain TLS main=3101 worker=2102', r'DLL process detach',
            r'DLLs=3 IAT=[1-9]\d+ DIR64=[1-9]', r'PE32\+ /bin/native.exe', r'NT handles device paths',
            r'Windows PE32\+ ring=3 ntdll kernel32',
            r'NT virtual memory TEB thread wait', r'NT Registry create set open query',
            r'NT mutex timeout handoff VirtualProtect VirtualQuery',
            r'user32 HWND WM_CREATE WM_PAINT DrawTextA WM_DESTROY',
            r'user32 MessageBoxA framebuffer', r'Windows to Linux shared VFS', r'ALL TESTS PASSED',
            r'\[init\] status=0 ticks=\d+ timer switches=[1-9]']
missing = [pattern for pattern in required if not re.search(pattern,log)]
if guest.returncode != 1 or missing or 'PANIC' in log or 'FAIL' in log:
    sys.exit(f'Guest failed, exit={guest.returncode}, missing={missing}')
print(f'QEMU verified {len(required)} checkpoints')
