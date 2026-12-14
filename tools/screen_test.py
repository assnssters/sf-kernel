"""Exercise the desktop through QEMU's actual VGA, keyboard and PS/2 mouse."""
from pathlib import Path
import re
import subprocess
import sys
import time

from PIL import Image, ImageChops
from desktop_pixels import desktop_visible, has_color, launcher_visible, terminal_prompt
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


def windows_tools():
    global mouse
    mouse=(516,654)
    start=len(serial())
    type_line(proc,'xstart --empty')
    wait(lambda: '[sfscreen] DISPLAY=' in serial()[start:] and snap().size==(1024,768),'Missing desktop')
    for name,title in [('taskmgr','Task Manager'),('explorer','Explorer'),('regedit','Registry Editor'),('calc','Calculator')]:
        base=len(serial())
        launch(name)
        wait(lambda: 'Win32 mapped '+title in serial()[base:],title+' failed to open')
        if name=='calc':
            wait(lambda: has_color(snap(),(355,181,669,245),(23,37,62),16000),'Missing calculator display')
            result=(570,195,655,238)
            # Record the reference first. Wait for the second digit on VGA,
            # since a command can still be on screen when Enter is released.
            type_line(proc,'42')
            wait(lambda: has_color(snap(),(624,195,639,238),(253,253,255),20),'Missing second digit')
            answer=snap().crop(result)
            press(proc,'c')
            wait(lambda: not has_color(snap(),(624,195,639,238),(253,253,255),1),'Calculator did not clear')
            type_line(proc,'6*7')
            wait(lambda: not ImageChops.difference(answer,snap().crop(result)).getbbox(),'Calculator result differs from 42')
        else:
            wait(lambda: has_color(snap(),(734,177,808,209),(40,108,199),1500),'Missing '+title+' toolbar')
            if name=='regedit':
                type_line(proc,'desktop=verified')
            wait(lambda: has_color(snap(),(210,226,814,254),(220,236,255),12000),'Missing '+title+' entries')
            if name=='explorer':
                path=(270,178,520,205)
                before=snap().crop(path)
                click(693,192)
                wait(lambda: ImageChops.difference(before,snap().crop(path)).getbbox(),'Explorer did not switch drives')
        snap().save(f'build/{prefix}-{name}.png')
        if name=='taskmgr':
            # The running tool adds a task button after Settings. It must
            # remain available while its only window is minimized.
            def task_visible():
                return has_color(snap(),(734,177,808,209),(40,108,199),1500)
            click(695,717)
            wait(lambda: not task_visible(),'Task Manager did not minimize from the panel')
            click(695,717)
            wait(task_visible,'Task Manager did not restore from the panel')
            if serial()[base:].count('Win32 mapped '+title)!=1:
                raise RuntimeError('Restoring Task Manager launched another window')
            point(516,654)
        press(proc,'alt','f4')
        wait(lambda: ' status=0\n' in serial()[base:],title+' failed to close')
    base=len(serial())
    click(35,219)
    wait(lambda: 'X11 mapped Command Prompt' in serial()[base:],'Command Prompt shortcut failed')
    type_line(proc,'ver')
    type_line(proc,'reg add HKCU /v shell /d command')
    type_line(proc,'exit')
    wait(lambda: ' status=0\n' in serial()[base:],'Command Prompt did not exit')
    leave('alt','esc')
    base=len(serial())
    type_line(proc,'reg.exe query HKCU')
    wait(lambda: 'REG_SZ    verified' in serial()[base:] and 'REG_SZ    command' in serial()[base:],
         'Registry changes from the Win32 editor and cmd did not reach Bash')
    print('Verified Windows utilities, cmd PTY, registry edits and calculator pixels',flush=True)


def display_settings():
    global mouse
    mouse=(516,654)
    start=len(serial())
    path='/root/Documents/scaled.txt' if prefix=='screen-sfos' else '/tmp/scaled.txt'
    type_line(proc,'xstart notepad.exe Z:'+path)
    wait(lambda: 'Win32 mapped Notes' in serial()[start:] and note_at(858,189),'No Win32 client before resize')
    press(proc,'alt','ret')
    wait(notes_maximized,'Missing maximized client before resize')
    launch('display')
    wait(lambda: snap().getpixel((283,529))==(102,73,223),'Missing display controls')
    click(712,340)
    click(712,340)
    click(712,385)
    click(330,433)
    click(678,430)
    wait(lambda: 'mode 1280x800 at 125%, workspace 1024x640' in serial()[start:] and snap().size==(1280,800),
         'Live resolution/scale change failed')
    press(proc,'esc')

    def scaled():
        image=snap()
        return image.size==(1280,800) and has_color(image,(1148,77,1237,121),(255,196,79),2100)

    wait(scaled,'Win32 client did not repaint at 125%')
    # The compositor keeps the pointer in the same relative position on resize.
    mouse=(678*125//100,(430*640//768)*125//100)
    before=serial().count('[notes] saved')
    for key in 'scale':
        press(proc,key)
    click(1190,95)
    wait(lambda: serial().count('[notes] saved')>before,'Scaled pointer missed the save button')
    press(proc,'ctrl','alt','f2')
    wait(lambda: snap().size==(640,480),'No text console after mode switch')
    press(proc,'ctrl','alt','f1')
    wait(scaled,'Mode or client lost on VT restore')
    snap().save(f'build/{prefix}-scaled.png')
    leave()
    base=len(serial())
    type_line(proc,'cat '+path+'; echo')
    wait(lambda: 'scale\n' in serial()[base:] and re.search(r'(?:sf|sfos)# $',serial()[base:]),
         'Notepad did not save the specified path')
    for cmd,output,size in [('sf-xwininfo -root','Height: 640',(1280,800)),
                            ('sf-wayland-info','1024x640',(1280,800)),
                            ('--resolution 1920x1080 --scale 100 --no-effects sf-xwininfo -root','Width: 1920',(1920,1080))]:
        base=len(serial())
        type_line(proc,'xstart '+cmd)
        wait(lambda: output in serial()[base:] and ' status=0\n' in serial()[base:] and snap().size==size,
             'Display mode, persistence or logical geometry failed for '+cmd)
        leave()
    print('Verified live mode change, persistence, scaled mouse input, VT restore and 1080p',flush=True)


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
        wait(lambda: terminal_prompt(snap(),origin,line,path),f'Missing Bash prompt in {origin} on row {line}')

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
    # The multiplexer remains present. No numbered slave may outlive its PTY.
    wait(lambda: '/dev/pts/ptmx\n' in serial()[base:] and not re.search(r'/dev/pts/\d',serial()[base:])
         and re.search(r'(?:sf|sfos)# $',serial()[base:]),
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
             snap().getpixel((283,529))==(102,73,223),'Missing display settings')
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
             has_color(snap(),(194,704,232,735),(189,170,255),800),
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
        windows_tools()
        display_settings()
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
