"""Exercise the desktop through QEMU's actual VGA, keyboard and PS/2 mouse."""
from pathlib import Path
import re
import subprocess
import sys
import time

from PIL import Image, ImageChops
from qmp import receive, command, press, type_line

prefix='screen-sfos' if any('virtio-blk' in arg for arg in sys.argv) else 'screen'
log=Path(f'build/{prefix}.log')
ppm=Path(f'build/{prefix}.ppm').resolve()
log.unlink(missing_ok=True)


def serial():
    return log.read_text(errors='replace').replace('\r','') if log.exists() else ''


def wait(check,message,seconds=12):
    end=time.monotonic()+seconds
    while time.monotonic()<end:
        result=check()
        if result:
            return result
        if proc.poll() is not None or re.search(r'PANIC|\[fault\]|\[pe\] unresolved',serial()):
            break
        time.sleep(.06)
    raise RuntimeError(message+'\n'+serial())


def snap():
    command(proc,'screendump',filename=str(ppm))
    with Image.open(ppm) as img:
        return img.convert('RGB')


def desktop():
    image=snap()
    return image.size==(1024,768) and all(image.getpixel(pos)==color for pos,color in [
        ((186,158),(22,56,88)), ((566,380),(248,252,251)), ((164,556),(255,255,255))])


def focused_client(remaining):
    image=snap()
    for name,x,color in [('Clock',389,(23,101,158)),('Memory',511,(0,119,111))]:
        if name in remaining and image.getpixel((x,748))==color:
            return name


def move(dx,dy):
    while dx or dy:
        x,y=(min(90,max(-90,d)) for d in (dx,dy))
        command(proc,'input-send-event',events=[{'type':'rel','data':{'axis':axis,'value':delta}}
                                                 for axis,delta in [('x',x),('y',y)]])
        dx-=x
        dy-=y
        time.sleep(.055)


def button(down):
    command(proc,'input-send-event',events=[{'type':'btn','data':{'button':'left','down':down}}])
    time.sleep(.13)


def leave():
    before=serial().count('[sfscreen] session ended')
    press(proc,'esc')
    wait(lambda: serial().count('[sfscreen] session ended')>before and
         re.search(r'(?:sf|sfos)# $',serial()) and snap().size==(640,480),'Bash was not restored')


cmd=[*sys.argv[1:],'-serial','file:'+str(log),'-qmp','stdio','-display','none']
with subprocess.Popen(cmd,text=True,stdin=subprocess.PIPE,stdout=subprocess.PIPE) as proc:
    try:
        receive(proc)
        command(proc,'qmp_capabilities')
        wait(lambda: re.search(r'(?:sf|sfos)# ',serial()),'No Bash prompt',40)
        type_line(proc,'xstart')
        wait(lambda: all(s in serial() for s in ('[sfscreen] DISPLAY=:0 WAYLAND_DISPLAY=wayland-0 1024x768',
                                                'X11 mapped Clock','Wayland mapped Memory','Win32 mapped Notes')),
             'One or more desktop clients failed')
        wait(desktop,'Missing client pixels')
        initial=snap()
        initial.save(f'build/{prefix}.png')
        print(f'X11, Wayland shm and Win32 rendered in build/{prefix}.png',flush=True)
        digits=(286,182,421,212)
        wait(lambda: ImageChops.difference(initial.crop(digits),snap().crop(digits)).getbbox(),'Clock stopped')
        toggle=(348,260,375,281)
        move(-115,-385)
        button(True)
        button(False)
        wait(lambda: ImageChops.difference(initial.crop(toggle),snap().crop(toggle)).getbbox(),'Clock click failed')
        press(proc,'spc')
        wait(lambda: not ImageChops.difference(initial.crop(toggle),snap().crop(toggle)).getbbox(),'Clock key failed')
        press(proc,'ctrl','alt','f2')
        wait(lambda: '[tty] tty2' in serial() and snap().size==(640,480),'tty2 was not restored')
        type_line(proc,'sf-xwininfo -root >/tmp/xinfo')
        type_line(proc,'sf-wayland-info >/tmp/winfo')
        press(proc,'ctrl','alt','f1')
        wait(desktop,'Desktop redraw after VT switch failed')
        move(-157,160)
        button(True)
        move(35,36)
        button(False)
        wait(lambda: snap().getpixel((189,474))==(105,82,191),'PS/2 drag failed')
        area=(183,535,400,575)
        for key in 'hello':
            original=snap().crop(area)
            press(proc,key)
            wait(lambda: ImageChops.difference(snap().crop(area),original).getbbox(),'Missing WM_CHAR for '+key)
        snap().save(f'build/{prefix}-input.png')
        press(proc,'alt','ret')
        wait(lambda: snap().getpixel((27,60))==(105,82,191),'Maximize failed')
        press(proc,'alt','m')
        wait(lambda: snap().getpixel((27,60))!=(105,82,191) and snap().getpixel((189,474))!=(105,82,191),
             'Minimize failed')
        for _ in range(3):
            press(proc,'alt','tab')
            time.sleep(.15)
            if snap().getpixel((27,60))==(105,82,191):
                break
        wait(lambda: snap().getpixel((27,60))==(105,82,191),'Alt+Tab did not restore Notes')
        press(proc,'alt','f4')
        wait(lambda: '[notes] WM_QUIT' in serial() and ' status=0\n' in serial(),'Win32 close failed')
        # waitpid can report a child before the compositor processes its
        # socket disconnect. Wait for the dock to show the next focus too.
        remaining={'Clock','Memory'}
        for i in (2,3):
            client=wait(lambda: focused_client(remaining),'Focus did not move to the next client')
            remaining.remove(client)
            press(proc,'alt','f4')
            wait(lambda: serial().count(' status=0\n')>=i,client+' failed to exit')
        wait(lambda: 'WM_DELETE_WINDOW' in serial() and 'xdg_toplevel.close' in serial(),'Missing close events')
        leave()
        type_line(proc,'cat /tmp/xinfo /tmp/winfo')
        wait(lambda: 'Width: 1024' in serial() and 'xdg_wm_base' in serial() and re.search(r'(?:sf|sfos)# $',serial()),
             'External clients on tty2 failed')
        for tool,expected in [('sf-xwininfo -root','Width: 1024'),('sf-wayland-info','xdg_wm_base')]:
            base=len(serial())
            type_line(proc,'xstart '+tool)
            wait(lambda: expected in serial()[base:] and ' status=0\n' in serial()[base:],tool+' failed')
            leave()
        base=len(serial())
        type_line(proc,'xstart')
        wait(desktop,'Desktop did not restart')
        leave()
        if serial()[base:].count(' status=0\n')!=3:
            raise RuntimeError('Esc did not close all three clients cleanly\n'+serial()[base:])
        type_line(proc,'exit')
        wait(lambda: '[init] status=0' in serial(),'Guest did not exit cleanly')
        command(proc,'quit')
        proc.wait(timeout=5)
    except Exception:
        if proc.poll() is None:
            snap().save(f'build/{prefix}-error.png')
        raise
    finally:
        if proc.poll() is None:
            proc.kill()
        ppm.unlink(missing_ok=True)
print('QEMU verified VT switching, PS/2 drag, text, window controls, close events, xwininfo, wayland-info and Bash')
