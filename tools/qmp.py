"""QMP helpers shared by the console and desktop checks."""
from contextlib import contextmanager
import json
import socket
import time
from types import SimpleNamespace


@contextmanager
def connect(path):
    with socket.socket(socket.AF_UNIX) as sock:
        sock.settimeout(10)
        sock.connect(str(path))
        with sock.makefile('rw',encoding='utf-8') as stream:
            qemu=SimpleNamespace(stdin=stream,stdout=stream)
            if 'QMP' not in receive(qemu):
                raise RuntimeError('Missing QMP greeting')
            command(qemu,'qmp_capabilities')
            yield qemu


def framebuffer(qemu,work):
    from PIL import Image
    path=(work/'screen.ppm').resolve()
    try:
        command(qemu,'screendump',filename=str(path))
        with Image.open(path) as image:
            return image.convert('RGB')
    finally:
        path.unlink(missing_ok=True)


def receive(qemu):
    while True:
        line=qemu.stdout.readline()
        if not line:
            raise RuntimeError('QMP closed')
        obj=json.loads(line)
        if 'event' not in obj:
            return obj


def command(qemu,name,**args):
    qemu.stdin.write(json.dumps({'execute':name,'arguments':args})+'\n')
    qemu.stdin.flush()
    reply=receive(qemu)
    if 'error' in reply:
        raise RuntimeError(reply['error'])


def press(qemu,*keys):
    events=[{'type':'key','data':{'down':down,'key':{'type':'qcode','data':key}}}
            for down in (True,False) for key in (keys if down else reversed(keys))]
    command(qemu,'input-send-event',events=events)
    # Allow time for the polling i8042 driver to drain a chord during VT redraw.
    time.sleep(.18 if len(keys)>2 else .055)


def type_line(qemu,line):
    keys={' ':'spc','\n':'ret','-':'minus','/':'slash','>':'dot','_':'minus','.':'dot',
          '=':'equal','$':'4','|':'backslash',';':'semicolon','?':'slash',"'":'apostrophe',
          '"':'apostrophe','\\':'backslash','!':'1',':':'semicolon','&':'7','*':'8'}
    for char in line+'\n':
        press(qemu,*(['shift'] if char in '>_$|?"!:&*' or char.isupper() else []),keys.get(char,char.lower()))
