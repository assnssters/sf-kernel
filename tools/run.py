"""Stream COM1. Only kernel diagnostics determine the guest's wait status."""
import re
import subprocess
import sys

def console(serial, exe):
    # The serial device can split a frame at any byte, including its header.
    pending = b''
    while chunk := serial.read1(16384):
        if not exe:
            sys.stdout.buffer.write(chunk)
            sys.stdout.buffer.flush()
            yield chunk
            continue
        pending += chunk
        pos = 0
        while pos < len(pending):
            if pending[pos]:
                end = pending.find(b'\0', pos)
                if end == -1:
                    end = len(pending)
                yield pending[pos:end]
                pos = end
                continue
            if len(pending)-pos < 4:
                break
            stream = pending[pos+1]
            size = int.from_bytes(pending[pos+2:pos+4], 'little')
            if stream not in (1, 2) or not size:
                sys.exit('Invalid SF console frame')
            if len(pending)-pos < 4+size:
                break
            target = sys.stdout.buffer if stream == 1 else sys.stderr.buffer
            target.write(pending[pos+4:pos+4+size])
            pos += 4+size
        pending = pending[pos:]
        sys.stdout.buffer.flush()
        sys.stderr.buffer.flush()
    if pending:
        sys.exit('Truncated SF console frame')


exe = sys.argv[1] == '--exit-status'
psci = sys.argv[1] == '--psci'
with subprocess.Popen(sys.argv[2 if exe or psci else 1:], stdout=subprocess.PIPE) as guest:
    diagnostics = b''
    for chunk in console(guest.stdout, exe):
        diagnostics = (diagnostics + chunk)[-4096:]
    result = re.search(rb'\[init\] status=(\d+) ticks=\d+ timer switches=\d+\r?\n\Z', diagnostics)
    status = int(result[1]) if result else None
    if status is None or guest.wait() != (0 if psci else 3 if status else 1):
        if exe:
            sys.stderr.buffer.write(diagnostics)
        sys.exit('Guest did not exit successfully')
    if exe:
        if status & 127:
            sys.stderr.buffer.write(diagnostics)
        sys.exit(128+(status & 127) if status & 127 else (status >> 8) & 255)
    if status:
        sys.exit('Guest did not exit successfully')
