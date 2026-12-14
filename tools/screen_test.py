"""Exercise the desktop through QEMU's actual VGA, keyboard and PS/2 mouse."""
from pathlib import Path
import re
import subprocess
import sys
import time

from PIL import Image, ImageChops
from desktop_pixels import desktop_visible, has_color, launcher_visible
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
    return desktop_visible(snap())


def focused_client(remaining):
    image=snap()
    for name,x in [('Clock',492),('Memory',550),('Notes',434),('Files',376),('Terminal',608)]:
        if name in remaining and image.getpixel((x,741))==(205,192,255):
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


mouse=(516,654)


def point(x,y):
    global mouse
    move(x-mouse[0],y-mouse[1])
    mouse=(x,y)


def click(x,y):
    point(x,y)
    button(True)
    button(False)


def launch(name):
    press(proc,'alt','spc')
    wait(lambda: launcher_visible(snap()),'Launcher did not open')
    if name=='files':
        snap().save(f'build/{prefix}-launcher.png')
    type_line(proc,name)


def note_at(x,y):
    return has_color(snap(),(x,y,x+66,y+30),(255,196,79),1200)


def notes_maximized():
    return note_at(922,64)


def cycle_to(target,clients):
    active=wait(lambda: focused_client(clients),'No active task')
    for _ in clients:
        if active==target:
            return
        press(proc,'alt','tab')
        active=wait(lambda: focused_client(clients-{active}),'Alt+Tab did not change focus')
    raise RuntimeError('Could not focus '+target)


def leave(*keys):
    before=serial().count('[sfscreen] session ended')
    press(proc,*(keys or ('esc',)))
    wait(lambda: serial().count('[sfscreen] session ended')>before and
         re.search(r'(?:sf|sfos)# $',serial()) and snap().size==(640,480),'Bash was not restored')


def terminals():
    global mouse
    mouse=(516,654)
    start=len(serial())
    type_line(proc,'xstart terminal')
    wait(lambda: 'X11 mapped Terminal' in serial()[start:] and focused_client({'Terminal'}),
         'xstart did not launch Terminal')
    first,second,full=(60,88),(262,288),(28,60)
    cursor=(131,240,210)

    def prompt(origin,line,path='/'):
        # Require both the ANSI prompt and a complete caret on this row. A
        # command's own echo can arrive well before its output under TCG.
        x,y=origin
        y+=19*line
        col=x+9*(11+len(path))
        def ready():
            image=snap()
            return (has_color(image,(col,y+1,col+2,y+18),cursor,34) and
                    has_color(image,(x,y,x+64,y+19),cursor,20))
        wait(ready,f'Missing Bash prompt in {origin} on row {line}')

    prompt(first,0)
    point(832,545)
    for i,cmd in enumerate(('tty','uname -a','stty size','hello.exe' if prefix=='screen' else 'id -un')):
        type_line(proc,cmd)
        prompt(first,2*i+2)
    type_line(proc,'cd /tmp')
    prompt(first,9,'/tmp')
    press(proc,'ctrl','alt','t')
    wait(lambda: serial()[start:].count('X11 mapped Terminal')==2,'Ctrl+Alt+T failed')
    prompt(second,0)
    for i,cmd in enumerate(('tty','echo $TERM','pwd','ls /dev/pts','stty size')):
        type_line(proc,cmd)
        prompt(second,2*i+2)
    snap().save(f'build/{prefix}-terminals.png')

    # Edit in the middle of a command, then compare the rendered argument
    # against the text printed by Bash, without a serial console shortcut.
    for key in ('e','c','h','o','spc','a','c','left','b','right','d','ret'):
        press(proc,key)
    prompt(second,12)
    image=snap()
    x,y=second
    y+=10*19
    arg=image.crop((x+17*9,y,x+21*9,y+19))
    result=image.crop((x,y+19,x+4*9,y+38))
    if len(arg.getcolors())<4 or ImageChops.difference(arg,result).getbbox():
        raise RuntimeError('Readline edit or rendered output differed')
    type_line(proc,'tty >/tmp/ptb')
    prompt(second,13)
    press(proc,'alt','ret')
    prompt(full,13)
    type_line(proc,'stty size >>/tmp/ptb')
    prompt(full,14)
    press(proc,'alt','ret')
    prompt(second,14)
    type_line(proc,'stty size >>/tmp/ptb')
    prompt(second,15)
    press(proc,'alt','tab')
    wait(lambda: snap().getpixel((260,265))==(25,26,42),'First terminal did not regain focus')
    type_line(proc,'tty >pta; pwd >>pta')
    prompt(first,10,'/tmp')
    type_line(proc,'cat >>pta')
    wait(lambda: snap().getpixel((60,88+11*19+4))==cursor,'First cat did not start')
    press(proc,'alt','tab')
    prompt(second,15)
    type_line(proc,'cat >>/tmp/ptb')
    wait(lambda: snap().getpixel((262,288+16*19+4))==cursor,'Second cat did not start')
    press(proc,'ctrl','c')
    prompt(second,17)
    type_line(proc,'exit')
    wait(lambda: ' status=0\n' in serial()[start:] and snap().getpixel((260,265))==(25,26,42),
         'Second terminal did not exit cleanly')
    type_line(proc,'still running')
    wait(lambda: snap().getpixel((60,88+12*19+4))==cursor,'Ctrl+C reached the other PTY')
    press(proc,'ctrl','c')
    prompt(first,13,'/tmp')
    press(proc,'alt','f4')
    wait(lambda: serial()[start:].count(' status=0\n')==2 and not focused_client({'Terminal'}),
         'Closing the terminal failed')
    launch('terminal')
    wait(lambda: serial()[start:].count('X11 mapped Terminal')==3,'Launcher did not reopen Terminal')
    prompt(first,0)
    leave('alt','esc')
    if serial()[start:].count(' status=0\n')!=3 or serial()[start:].count('[Terminal] WM_DELETE_WINDOW')!=2:
        raise RuntimeError('Terminal shutdown failed\n'+serial()[start:])
    base=len(serial())
    type_line(proc,'cat /tmp/pta /tmp/ptb')
    wait(lambda: '/dev/pts/0\n/tmp\nstill running\n/dev/pts/1\n30 107\n18 80\n' in serial()[base:] and
         re.search(r'(?:sf|sfos)# $',serial()[base:]),
         'PTY names, shell directories, Ctrl+C isolation or window sizes differed')
    base=len(serial())
    type_line(proc,'echo /dev/pts/*')
    # Bash echoes the command, then prints the unexpanded glob only when
    # no slave is left. Readline can emit a reset sequence between them.
    wait(lambda: serial()[base:].count('/dev/pts/*\n')==2 and re.search(r'(?:sf|sfos)# $',serial()[base:]),
         'Leaked PTY after closing Terminal')
    print('Verified two Bash PTYs, ANSI, Readline, resize, isolated Ctrl+C, reopen and shutdown',flush=True)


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
        digits=(284,150,460,193)
        wait(lambda: ImageChops.difference(initial.crop(digits),snap().crop(digits)).getbbox(),'Clock stopped')
        toggle=(367,236,426,257)
        click(314,245)
        wait(lambda: ImageChops.difference(initial.crop(toggle),snap().crop(toggle)).getbbox(),'Clock click failed')
        press(proc,'spc')
        wait(lambda: not ImageChops.difference(initial.crop(toggle),snap().crop(toggle)).getbbox(),'Clock key failed')
        press(proc,'alt','ret')
        wait(lambda: has_color(snap(),(200,210,420,410),(86,64,199),30000),'Clock did not resize')
        press(proc,'alt','ret')
        wait(desktop,'Clock did not restore')
        press(proc,'ctrl','alt','f2')
        wait(lambda: '[tty] tty2' in serial() and snap().size==(640,480),'tty2 was not restored')
        type_line(proc,'sf-xwininfo -root >/tmp/xinfo')
        type_line(proc,'sf-wayland-info >/tmp/winfo')
        press(proc,'ctrl','alt','f1')
        wait(desktop,'Desktop redraw after VT switch failed')
        point(684,156)
        wait(lambda: has_color(snap(),(684,156,700,175),(25,33,59),6),'Pointer missed Notes title bar')
        button(True)
        wait(lambda: focused_client({'Notes'}),'Pressing the title bar did not focus Notes')
        point(663,190)
        wait(lambda: note_at(837,223) and not note_at(858,189),'PS/2 drag failed')
        button(False)
        area=(516,280,765,305)
        for key in 'hello from sf':
            original=snap().crop(area)
            press(proc,'spc' if key==' ' else key)
            wait(lambda: ImageChops.difference(snap().crop(area),original).getbbox(),'Missing WM_CHAR for '+key)
        click(871,238)
        wait(lambda: '[notes] saved' in serial(),'Notes could not save the document')
        press(proc,'left')
        press(proc,'s')
        press(proc,'backspace')
        press(proc,'right')
        press(proc,'ctrl','s')
        wait(lambda: serial().count('[notes] saved')==2,'Notes could not replace the document')
        point(589,606)
        snap().save(f'build/{prefix}-input.png')
        text=snap().crop(area)
        press(proc,'alt','shift','2')
        wait(lambda: note_at(837,223) and snap().getpixel((119,410))!=(253,253,255),'Move to desktop 2 failed')
        press(proc,'alt','1')
        wait(lambda: not note_at(837,223) and focused_client({'Clock'}),'Workspace isolation failed')
        press(proc,'alt','2')
        press(proc,'alt','shift','1')
        wait(lambda: note_at(837,223) and focused_client({'Notes'}),'Move back to desktop 1 failed')
        press(proc,'alt','ret')
        wait(notes_maximized,'Maximize failed')
        enlarged=snap()
        enlarged.save(f'build/{prefix}-maximized.png')
        if ImageChops.difference(text,enlarged.crop((33,120,282,145))).getbbox():
            raise RuntimeError('Notes text was stretched instead of redrawn')
        press(proc,'alt','ret')
        wait(lambda: note_at(837,223),'Notes did not repaint at restored size')
        press(proc,'alt','ret')
        wait(notes_maximized,'Second maximize failed')
        press(proc,'alt','m')
        wait(lambda: not notes_maximized() and focused_client({'Clock'}),'Minimize failed')
        press(proc,'alt','d')
        wait(lambda: not focused_client({'Clock','Memory'}),'Show desktop failed')
        press(proc,'alt','d')
        wait(lambda: focused_client({'Clock'}) and not notes_maximized(),'Show desktop restored a previously minimized window')
        cycle_to('Notes',{'Clock','Memory','Notes'})
        wait(notes_maximized,'Alt+Tab did not restore Notes')
        press(proc,'alt','f4')
        wait(lambda: '[notes] WM_QUIT' in serial() and ' status=0\n' in serial(),'Win32 close failed')
        launch('files')
        wait(lambda: 'X11 mapped Files' in serial() and focused_client({'Files'}),'Search did not launch Files')
        place_y=234+(1 if prefix=='screen-sfos' else 4)*42
        point(286,place_y)
        # Start an X11 repaint and click while the client is sending the image.
        # The last press must be delivered even if the socket then goes idle.
        base=len(serial())
        press(proc,'f5')
        button(True)
        button(False)
        path='/root/Documents' if prefix=='screen-sfos' else '/tmp'
        wait(lambda: '[files] /root (' in serial()[base:] and '[files] '+path+' (' in serial()[base:],
             'Files did not reload and browse '+path)
        wait(lambda: snap().getpixel((234,place_y))==(231,227,255),
             'Missing Files selection')
        snap().save(f'build/{prefix}-files.png')
        press(proc,'alt','ret')
        wait(lambda: has_color(snap(),(924,56,1000,88),(239,236,255),1700) and
             has_color(snap(),(162,635,1000,636),(233,233,243),800),'Files did not resize')
        press(proc,'alt','f4')
        wait(lambda: serial().count(' status=0\n')>=2,'Files failed to exit')
        launch('wallpaper')
        wait(lambda: snap().getpixel((284,531))!=initial.getpixel((284,531)) and
             snap().getpixel((283,529))==(102,73,223),'Missing appearance menu')
        click(496,554)
        wait(lambda: snap().getpixel((32,32))!=initial.getpixel((32,32)),'Wallpaper unchanged')
        snap().save(f'build/{prefix}-wallpaper.png')
        press(proc,'esc')
        click(775,718)
        online=prefix=='screen-sfos'
        expected=(229,248,243) if online else (238,238,250)
        wait(lambda: snap().getpixel((932,572))==expected,'Incorrect sf0 state')
        press(proc,'esc')
        click(867,716)
        wait(lambda: has_color(snap(),(680,400,987,610),(102,73,223),330),'Calendar has no selected day')
        press(proc,'esc')
        print('Checked launcher, Files, workspace isolation, Show Desktop, wallpapers, sf0 and calendar',flush=True)
        cycle_to('Memory',{'Clock','Memory'})
        press(proc,'alt','ret')
        wait(lambda: has_color(snap(),(39,63,155,185),(10,148,132),90) and
             snap().getpixel((963,188))==(233,233,243),'Wayland did not resize')
        snap().save(f'build/{prefix}-memory.png')
        press(proc,'alt','ret')
        wait(lambda: has_color(snap(),(96,375,218,497),(10,148,132),90),'Wayland did not restore')
        print('Verified native redraw after resize on X11, Wayland and Win32',flush=True)
        # waitpid can report a child before the compositor processes its
        # socket disconnect. Wait for the dock to show the next focus too.
        remaining={'Clock','Memory'}
        for i in (3,4):
            client=wait(lambda: focused_client(remaining),'Focus did not move to the next client')
            remaining.remove(client)
            press(proc,'alt','f4')
            wait(lambda: serial().count(' status=0\n')>=i,client+' failed to exit')
        wait(lambda: 'WM_DELETE_WINDOW' in serial() and 'xdg_toplevel.close' in serial(),'Missing close events')
        leave()
        type_line(proc,'cat '+path+'/Notes.txt')
        wait(lambda: 'hello from sf' in serial(),'Saved Notes contents differed')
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
        wait(lambda: '[notes] loaded' in serial()[base:],'Notes did not reopen the saved text')
        leave()
        if serial()[base:].count(' status=0\n')!=3:
            raise RuntimeError('Esc did not close all three clients cleanly\n'+serial()[base:])
        base=len(serial())
        type_line(proc,'xstart --empty')
        wait(lambda: '[sfscreen] DISPLAY=' in serial()[base:] and
             has_color(snap(),(201,704,239,735),(189,170,255),800),
             'Panel-only session did not start')
        mouse=(516,654)  # Each new compositor starts its own relative pointer here.
        click(376,717)
        wait(lambda: focused_client({'Files'}) and 'X11 mapped Files' in serial()[base:],
             'Task button did not launch Files')
        leave()
        session=serial()[base:]
        if session.count(' mapped ')!=1 or session.count(' status=0\n')!=1 or '[Files] WM_DELETE_WINDOW' not in session:
            raise RuntimeError('Unexpected clients in panel-only session\n'+serial()[base:])
        print('Verified xstart --empty, launching Files from the panel and graceful close',flush=True)
        terminals()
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
