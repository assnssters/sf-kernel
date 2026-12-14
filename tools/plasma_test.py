"""Drive Plasma and KWin in a disposable SFOS guest through VGA and PS/2."""
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from PIL import ImageChops
from desktop_pixels import has_color, terminal_prompt
from qmp import command, framebuffer, press, receive, type_line


log = Path('build/plasma.log')
panel_color = (239, 240, 241)


def serial():
    return log.read_text(errors='replace').replace('\r', '') if log.exists() else ''


def wait(check, message, seconds=45):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        if re.search(r'PANIC|\[fault\]|\[exception\]|xstart: .*failed|error while loading shared libraries|Error loading QML file', serial()):
            break
        if check():
            return
        if proc.poll() is not None:
            break
        time.sleep(.25)
    raise RuntimeError(message + '\n' + serial()[-3000:])


def snap():
    return framebuffer(proc, work)


def click(x, y):
    global pointer
    dx, dy = x - pointer[0], y - pointer[1]
    while dx or dy:
        a, b = (max(-85, min(85, n)) for n in (dx, dy))
        command(proc, 'input-send-event', events=[{'type': 'rel', 'data': {'axis': axis, 'value': n}}
                                                 for axis, n in [('x', a), ('y', b)]])
        dx -= a
        dy -= b
        time.sleep(.06)
    pointer = (x, y)
    for down in (True, False):
        command(proc, 'input-send-event', events=[{'type': 'btn', 'data': {'button': 'left', 'down': down}}])
        time.sleep(.15)


def panel():
    image = snap()
    # KWin first maps the dock flush with the bottom. Wait for Plasma's
    # floating layout to settle before sending the first button press.
    return (image.size == (1280, 800) and has_color(image, (380, 748, 900, 790), panel_color, 20500)
            and image.getpixel((640, 799)) != panel_color
            and blue_pixels(image, (70, 756, 100, 790)) > 300
            and dark_pixels(image, (1150, 755, 1230, 794)) > 100)


def blue_pixels(image, box):
    # Breeze varies the active highlight when hovering over a task.
    area = image.crop(box)
    return sum(n for n, (r, g, b) in area.getcolors(area.width * area.height) if b - r > 20 and b > 205)


def dark_pixels(image, box):
    area = image.crop(box)
    return sum(n for n, rgb in area.getcolors(area.width * area.height) if max(rgb) < 130)


def start():
    global pointer
    pointer = (640, 400)
    base = len(serial())
    type_line(proc, 'xstart')
    wait(lambda: '[sf-display] X11 1280x800' in serial()[base:] and panel(), 'Missing Plasma panel', 420)
    print('Plasma panel, pinned icons and digital clock visible on VGA', flush=True)


def leave():
    base = len(serial())
    press(proc, 'alt', 'esc')
    wait(lambda: '[plasma] session ended' in serial()[base:] and serial().endswith('sfos# ')
         and snap().size == (640, 480), 'Alt+Esc did not restore the console')


def kickoff():
    click(32, 770)
    wait(lambda: has_color(snap(), (245, 305, 655, 644), panel_color, 85000), 'Kickoff did not open', 120)
    wait(lambda: dark_pixels(snap(), (280, 385, 321, 445)) > 180, 'Missing Calculator favorite')
    snap().save('build/plasma-kickoff.png')
    for key in 'calc':
        press(proc, key)
    wait(lambda: has_color(snap(), (20, 155, 655, 365), (186, 220, 238), 16000), 'No Kickoff search result')
    press(proc, 'ret')


def calculator():
    screen = (483, 217, 797, 281)
    result = (738, 226, 789, 276)
    tens = (751, 231, 766, 265)
    white = (253, 253, 255)
    wait(lambda: '[sf-display] Win32 Calculator' in serial() and has_color(snap(), screen, (23, 37, 62), 16500),
         'Calculator did not paint its client area')
    type_line(proc, '42')
    wait(lambda: has_color(snap(), tens, white, 20), 'Missing two digits')
    answer = snap().crop(result)
    press(proc, 'c')
    wait(lambda: not has_color(snap(), tens, white, 1), 'Calculator did not clear')
    type_line(proc, '6*7')
    wait(lambda: not ImageChops.difference(snap().crop(result), answer).getbbox(), '6*7 differs from 42')
    snap().save('build/plasma-calculator.png')
    press(proc, 'alt', 'f4')
    wait(lambda: not has_color(snap(), screen, (23, 37, 62), 15000), 'KWin did not close Calculator')
    print('Kickoff search, Win32 arithmetic and Alt+F4 passed', flush=True)


def applications():
    click(139, 770)
    wait(lambda: terminal_prompt(snap(), (280, 204), 0), 'Missing terminal prompt')
    type_line(proc, 'uname -a')
    wait(lambda: terminal_prompt(snap(), (280, 204), 2), 'Bash did not run uname')
    click(978, 178)
    wait(lambda: terminal_prompt(snap(), (16, 40), 2), 'KWin did not maximize Terminal')
    type_line(proc, 'stty size >/tmp/plasma-size')
    wait(lambda: terminal_prompt(snap(), (16, 40), 3), 'Missing prompt after resize')
    click(193, 776)
    button = (750, 220, 850, 280)
    def notes_active():
        image = snap()
        return has_color(image, button, (255, 196, 79), 1600) and blue_pixels(image, (167, 755, 219, 790)) > 750

    def terminal_active():
        image = snap()
        return has_color(image, button, (25, 26, 42), 5000) and blue_pixels(image, (113, 755, 165, 790)) > 750

    # KWin can map the window before Plasma associates it with the pinned
    # launcher. Wait for the task's active highlight before toggling it.
    wait(lambda: '[sf-display] Win32 Notes' in serial() and notes_active(), 'Notes did not activate its pinned task')
    click(193, 776)
    wait(terminal_active, 'Pinned Notes did not minimize')
    click(193, 776)
    wait(notes_active, 'Pinned Notes did not restore')
    type_line(proc, 'SFOS in KDE Plasma')
    press(proc, 'ctrl', 's')
    wait(lambda: '[notes] saved' in serial(), 'Ctrl+S did not save the note')
    press(proc, 'alt', 'tab')
    wait(terminal_active, 'Terminal did not regain focus')
    leave()
    if '[notes] WM_QUIT' not in serial():
        raise RuntimeError('Notes did not receive WM_CLOSE')
    base = len(serial())
    type_line(proc, 'cat /tmp/plasma-size /root/Documents/Notes.txt')
    wait(lambda: '35 138\nSFOS in KDE Plasma\n' in serial()[base:] and serial().endswith('sfos# '),
         'Unexpected PTY size or saved note')
    print('Bash, resize, Ctrl+S, focus, session cleanup and saved contents passed', flush=True)


log.unlink(missing_ok=True)
cmd = [*sys.argv[1:], '-snapshot', '-serial', 'file:' + str(log), '-qmp', 'stdio', '-display', 'none']
with tempfile.TemporaryDirectory(dir='build') as tmp, subprocess.Popen(
        cmd, text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE) as proc:
    work = Path(tmp)
    try:
        receive(proc)
        command(proc, 'qmp_capabilities')
        wait(lambda: serial().endswith('sfos# '), 'No SFOS prompt')
        start()
        kickoff()
        calculator()
        applications()
        start()
        snap().save('build/plasma-desktop.png')
        leave()
        type_line(proc, 'exit')
        wait(lambda: '[init] status=0' in serial(), 'SFOS did not shut down')
        print('Second Plasma session and clean shutdown passed')
    except Exception:
        if proc.poll() is None:
            snap().save('build/plasma-error.png')
        raise
    finally:
        if proc.poll() is None:
            proc.kill()
