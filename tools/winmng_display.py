"""Check WinMNG screenshots and live updates against QEMU's independent VGA output."""
from io import BytesIO
import json
import struct
import time
from urllib.error import HTTPError
from urllib.request import Request

from PIL import Image, ImageChops, ImageStat
from websockets.sync.client import connect as websocket
from desktop_pixels import desktop_visible, has_color, launcher_visible, terminal_prompt
from qmp import connect, framebuffer, press, type_line


def scaled_vga(reference):
    # WinMNG defaults to 70%. COLORONCOLOR samples the upper left of each cell.
    w, h = reference.size
    expected = (round(w*.7), round(h*.7))
    sx, sy = w/expected[0], h/expected[1]
    return reference.transform(expected, Image.Transform.AFFINE, (sx, 0, -sx/2+.0001, 0, sy, -sy/2+.0001))


def compare(reference, jpeg):
    scaled = scaled_vga(reference)
    if jpeg.size != scaled.size:
        raise RuntimeError(f'Unexpected WinMNG image size {jpeg.size}, expected {scaled.size}')
    diff = ImageChops.difference(scaled, jpeg)
    error = max(ImageStat.Stat(diff).mean)
    # Text is sparse on the console. Check bright pixels as well as the background.
    bright = scaled.convert('L').point(lambda p: 255 if p > 210 else 0)
    if bright.histogram()[255] < 200 or error > 12 or max(ImageStat.Stat(diff, bright).mean) > 42:
        raise RuntimeError(f'WinMNG image does not match VGA, channel error {error:.2f}')
    print(f'VGA {reference.width}x{reference.height} matched JPEG {jpeg.width}x{jpeg.height}, '
          f'max channel mean error {error:.2f}', flush=True)


def receive_frame(ws, canvas, deadline):
    def receive():
        return ws.recv(timeout=max(0, deadline-time.monotonic()))

    meta = json.loads(receive())
    if canvas is None:
        if meta.get('type') != 'capabilities' or meta.get('frame_ack') is not True:
            raise RuntimeError(f'WinMNG did not negotiate frame acknowledgements: {meta}')
        size = json.loads(receive())
        if size.get('type') != 'desktop_size' or (size['width'], size['height']) != (717, 538):
            raise RuntimeError(f'Unexpected WinMNG stream size: {size}')
        meta = json.loads(receive())
    if meta.get('type') != 'desktop_format' or meta.get('codec') != 'jpeg':
        raise RuntimeError(f'Unexpected WinMNG frame metadata: {meta}')
    packet = receive()
    if not isinstance(packet, bytes) or len(packet) <= 16:
        raise RuntimeError('Missing WinMNG frame data')
    x, y, w, h = struct.unpack_from('<4i', packet)
    if canvas is None:
        if (x, y, w, h) != (0, 0, 717, 538):
            raise RuntimeError('First frame did not cover the desktop')
        canvas = Image.new('RGB', (w, h))
    if not (0 <= x < x+w <= canvas.width and 0 <= y < y+h <= canvas.height):
        raise RuntimeError(f'Invalid WinMNG update rectangle: {x}, {y}, {w}, {h}')
    with Image.open(BytesIO(packet[16:])) as image:
        if image.format != 'JPEG' or image.size != (w, h):
            raise RuntimeError('Invalid WinMNG JPEG rectangle')
        canvas.paste(image, (x, y))
    print(f'WebSocket JPEG {w}x{h} at ({x},{y}), {len(packet)} bytes', flush=True)
    return canvas


def live_desktop(tty, qemu, cookies, base, work):
    request = Request(base+'/ws/rdp')
    cookies.add_cookie_header(request)
    with websocket('ws://'+request.host+'/ws/rdp', origin=base, proxy=None, compression=None,
                   additional_headers=request.header_items(), open_timeout=15, close_timeout=3) as ws:
        ws.send(json.dumps({'codec': 'jpeg', 'fps': 4, 'monitor': 1, 'scale': .7, 'quality': 70,
                            'frame_ack': True, 'allow_input': False}))
        canvas = receive_frame(ws, None, time.monotonic()+25)
        compare(framebuffer(qemu, work), canvas)
        # Delay each acknowledgement until the new state is visible on VGA.
        # Compare the launcher separately so stale frames cannot pass on the wallpaper alone.
        menu = (12, 170, 432, 468)
        ack = json.dumps({'type': 'frame_ack'})
        for opened in (True, False):
            press(qemu, *(['alt', 'spc'] if opened else ['esc']))
            deadline = time.monotonic()+15
            while time.monotonic() < deadline:
                reference = framebuffer(qemu, work)
                if launcher_visible(reference) == opened:
                    break
                time.sleep(.06)
            else:
                raise RuntimeError('Launcher did not change state on VGA')
            target = scaled_vga(reference).crop(menu)
            deadline = time.monotonic()+25
            while True:
                ws.send(ack)
                receive_frame(ws, canvas, deadline)
                diff = ImageChops.difference(canvas.crop(menu), target)
                if max(ImageStat.Stat(diff).mean) < 12:
                    break
            compare(reference, canvas)
            if opened:
                canvas.save('build/winmng-launcher.png')
        # The existing GDI device context must lose access on a terminal switch.
        press(qemu, 'ctrl', 'alt', 'f2')
        tty.expect(r'\[tty\] tty2\n')
        ws.send(ack)
        reply = ws.recv(timeout=15)
        if not isinstance(reply, str) or 'os error 5' not in json.loads(reply).get('error', ''):
            raise RuntimeError('Expected access denied on the active WinMNG stream after switching to tty2')
        print('Verified WinMNG live launcher updates and access denial on tty2', flush=True)


def screenshot(browser, base, qemu, work, size):
    with browser.open(base+'/api/monitor/list', timeout=15) as response:
        monitors = [m for m in json.load(response) if m['type'] == 'local']
    if (len(monitors) != 1 or monitors[0]['monitor'] != 1 or monitors[0]['left'] or monitors[0]['top'] or
            (monitors[0]['width'], monitors[0]['height']) != size):
        raise RuntimeError(f'Unexpected monitors {monitors}')
    reference = framebuffer(qemu, work)
    if reference.size != size:
        raise RuntimeError(f'Unexpected VGA size {reference.size}')
    with browser.open(base+'/api/rdp/screenshot', timeout=25) as response:
        if response.headers.get_content_type() != 'image/jpeg' or response.status != 200:
            raise RuntimeError('Expected a JPEG from WinMNG')
        with Image.open(BytesIO(response.read())) as image:
            if image.format != 'JPEG':
                raise RuntimeError('Invalid WinMNG JPEG')
            jpeg = image.convert('RGB')
    compare(reference, jpeg)
    return reference, jpeg


def terminal(tty, work, check_server):
    """Run the supplied EXE in a Bash PTY using only the graphical keyboard."""
    tty.send('xstart terminal\n')
    tty.expect('X11 mapped Terminal')
    first, second = (60, 88), (262, 288)
    directory = '/Windows/Apps'
    with connect(work/'qmp') as qemu:
        def wait(visible, label):
            deadline = time.monotonic()+20
            while time.monotonic() < deadline:
                image = framebuffer(qemu, work)
                result = visible(image)
                if result:
                    return result
                time.sleep(.08)
            image.save('build/winmng-terminal-failure.png')
            raise RuntimeError('Missing '+label+' in Terminal')

        def prompt(origin, line):
            wait(lambda img: terminal_prompt(img, origin, line, directory), f'Bash prompt {origin} row {line}')

        prompt(first, 0)
        type_line(qemu, 'tty')
        prompt(first, 2)
        type_line(qemu, 'stty size')
        prompt(first, 4)
        type_line(qemu, './winmng.exe')
        cursor = (131, 240, 210)
        wait(lambda img: img.getpixel((60, 88+6*19+4)) == cursor and
             has_color(img, (60, 88+5*19, 480, 88+6*19), (235, 238, 250), 80), 'listener output')
        press(qemu, 'ctrl', 'alt', 't')
        tty.expect('X11 mapped Terminal')
        prompt(second, 0)
        for i, cmd in enumerate(('tty', 'uname -a', 'ls /dev/pts')):
            type_line(qemu, cmd)
            prompt(second, 2*i+2)
        type_line(qemu, 'cat')
        wait(lambda img: img.getpixel((262, 288+7*19+4)) == cursor, 'second foreground job')
        press(qemu, 'ctrl', 'c')
        prompt(second, 8)
        # A successful login and a matching screenshot prove that the other
        # PTY's Ctrl+C left WinMNG running on the desktop's display VT.
        check_server(qemu)
        press(qemu, 'alt', 'tab')
        wait(lambda img: img.getpixel((260, 265)) == (25, 26, 42), 'WinMNG window focus')
        press(qemu, 'ctrl', 'c')
        # A handled Ctrl+C can leave Bash immediately after the two echo cells.
        def resumed(img):
            if terminal_prompt(img, (first[0]+2*9, first[1]), 6, directory):
                return 6
            if terminal_prompt(img, first, 7, directory):
                return 7

        row = wait(resumed, 'Bash after stopping WinMNG')
        type_line(qemu, 'tty')
        prompt(first, row+2)
        image = framebuffer(qemu, work)
        def device(line):
            x, y = first
            y += 19*line
            return image.crop((x, y, x+10*9, y+19))
        if len(device(1).getcolors()) < 4 or ImageChops.difference(device(1), device(row+1)).getbbox():
            raise RuntimeError('The original Bash PTY did not resume after WinMNG')
        press(qemu, 'alt', 'esc')
    session = tty.expect(r'\[sfscreen\] session ended')
    tty.expect('sfos# ')
    if session.count(' status=0\n') != 2 or 'WinMNG listening' in session:
        raise RuntimeError(f'Unexpected Terminal session output: {session}')
    print('Verified ./winmng.exe in graphical Bash, independent Ctrl+C and desktop capture', flush=True)


def monitor(tty, browser, cookies, base, work, service):
    with browser.open(base+'/monitor', timeout=20) as response:
        page = response.read()
        if response.url != base+'/monitor' or b'</html>' not in page or b'/api/monitor/list' not in page:
            raise RuntimeError('Incomplete WinMNG monitor page')
        print(f'Monitor HTTP {response.status}, {len(page)} bytes', flush=True)

    def desktop_ready():
        deadline = time.monotonic()+15
        while time.monotonic() < deadline:
            image = framebuffer(qemu, work)
            if desktop_visible(image):
                return
            time.sleep(.1)
        raise RuntimeError('Missing X11, Wayland or Win32 client content on the desktop')

    with connect(work/'qmp') as qemu:
        screenshot(browser, base, qemu, work, (640, 480))
        if not service:
            return
        tty.send('xstart\n')
        tty.expect(r'\[sfscreen\] DISPLAY=:0 WAYLAND_DISPLAY=wayland-0 1024x768')
        for _ in range(3):
            tty.expect(r'\[sfscreen\] (X11|Wayland|Win32) mapped ')
        desktop_ready()
        _, jpeg = screenshot(browser, base, qemu, work, (1024, 768))
        jpeg.save('build/winmng-desktop.png')
        live_desktop(tty, qemu, cookies, base, work)
        try:
            with browser.open(base+'/api/rdp/screenshot', timeout=15):
                raise RuntimeError('A background tty was able to capture another tty')
        except HTTPError as exc:
            if exc.code != 503 or 'os error 5' not in json.load(exc)['error']:
                raise
        press(qemu, 'ctrl', 'alt', 'f1')
        tty.expect(r'\[tty\] tty1\n')
        desktop_ready()
        screenshot(browser, base, qemu, work, (1024, 768))
        press(qemu, 'esc')
        tty.expect(r'\[sfscreen\] session ended')
        tty.expect('sfos# ')
        screenshot(browser, base, qemu, work, (640, 480))
        # Monitor and GDI should see the physical output even when clients
        # render in the smaller logical workspace.
        tty.send('xstart --resolution 1280x800 --scale 125 notes.exe\n')
        tty.expect('workspace 1024x640')
        tty.expect('Win32 mapped Notes')
        deadline = time.monotonic()+15
        while time.monotonic() < deadline:
            image = framebuffer(qemu, work)
            if image.size == (1280, 800) and has_color(image, (1069, 234, 1160, 278), (255, 196, 79), 2000):
                break
            time.sleep(.1)
        else:
            raise RuntimeError('Missing scaled Notes window on VGA')
        screenshot(browser, base, qemu, work, (1280, 800))
        press(qemu, 'esc')
        tty.expect(r'\[sfscreen\] session ended')
        tty.expect('sfos# ')
        print('WinMNG service verified desktop capture at 100% and 125%, VT isolation and console restoration', flush=True)
