"""Stream serial output and disambiguate QEMU errors from debug-exit code 1."""
import subprocess
import sys

with subprocess.Popen(sys.argv[1:], stdout=subprocess.PIPE) as guest:
    completed = False
    suffix = b''
    while chunk := guest.stdout.read1(4096):
        sys.stdout.buffer.write(chunk)
        sys.stdout.buffer.flush()
        if b'[init] status=0 ' in suffix+chunk:
            completed = True
        suffix = (suffix+chunk)[-16:]
    if guest.wait() != 1 or not completed:
        sys.exit('Guest did not exit successfully')
