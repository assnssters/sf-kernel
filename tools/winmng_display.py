"""Check WinMNG screenshots and live updates against QEMU's independent VGA output."""
from io import BytesIO
import json
import struct
import time
from urllib.error import HTTPError
from urllib.request import Request

from PIL import Image, ImageChops, ImageStat
from websockets.sync.client import connect as websocket
from desktop_pixels import desktop_visible
from qmp import connect, framebuffer, press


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
        menu = (21, 158, 273, 462)
        ack = json.dumps({'type': 'frame_ack'})
        for opened in (True, False):
            press(qemu, *(['alt', 'spc'] if opened else ['esc']))
            deadline = time.monotonic()+15
            while time.monotonic() < deadline:
                reference = framebuffer(qemu, work)
                if (reference.getpixel((51, 356)) == (236, 233, 255)) == opened:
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


def monitor(tty, browser, cookies, base, work, service):
    with browser.open(base+'/monitor', timeout=20) as response:
        page = response.read()
        if response.url != base+'/monitor' or b'</html>' not in page or b'/api/monitor/list' not in page:
            raise RuntimeError('Incomplete WinMNG monitor page')
        print(f'Monitor HTTP {response.status}, {len(page)} bytes', flush=True)

    def screenshot(size, desktop=False):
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
                    raise RuntimeError('Invalid JPEG from WinMNG')
                jpeg = image.convert('RGB')
        compare(reference, jpeg)
        if desktop:
            jpeg.save('build/winmng-desktop.png')

    def desktop_ready():
        deadline = time.monotonic()+15
        while time.monotonic() < deadline:
            image = framebuffer(qemu, work)
            if desktop_visible(image):
                return
            time.sleep(.1)
        raise RuntimeError('Missing X11, Wayland or Win32 client content on the desktop')

    with connect(work/'qmp') as qemu:
        screenshot((640, 480))
        if not service:
            return
        tty.send('xstart\n')
        tty.expect(r'\[sfscreen\] DISPLAY=:0 WAYLAND_DISPLAY=wayland-0 1024x768')
        for _ in range(3):
            tty.expect(r'\[sfscreen\] (X11|Wayland|Win32) mapped ')
        desktop_ready()
        screenshot((1024, 768), desktop=True)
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
        screenshot((1024, 768))
        press(qemu, 'esc')
        tty.expect(r'\[sfscreen\] session ended')
        tty.expect('sfos# ')
        screenshot((640, 480))
        print('WinMNG service verified desktop capture, VT isolation and console restoration', flush=True)
