"""QMP stdio helpers shared by the console and desktop checks."""
import json
import time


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
    keys={' ':'spc','\n':'ret','-':'minus','/':'slash','>':'dot','_':'minus'}
    for char in line+'\n':
        press(qemu,*(['shift'] if char in '>_' else []),keys.get(char,char))
