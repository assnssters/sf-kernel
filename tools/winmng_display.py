"""Check the supplied WinMNG's JPEGs against QEMU's independent VGA output."""
from io import BytesIO
import json
import time
from urllib.error import HTTPError

from PIL import Image, ImageChops, ImageStat
from desktop_pixels import desktop_visible
from qmp import connect, framebuffer, press


def compare(reference, jpeg):
    # WinMNG defaults to 70%. COLORONCOLOR samples the upper left of each cell.
    w, h = reference.size
    expected = (round(w*.7), round(h*.7))
    if jpeg.size != expected:
        raise RuntimeError(f'Unexpected WinMNG image size {jpeg.size}, expected {expected}')
    sx, sy = w/expected[0], h/expected[1]
    scaled = reference.transform(expected, Image.Transform.AFFINE, (sx, 0, -sx/2+.0001, 0, sy, -sy/2+.0001))
    diff = ImageChops.difference(scaled, jpeg)
    error = max(ImageStat.Stat(diff).mean)
    # Text is sparse on the console. Check bright pixels as well as the background.
    bright = scaled.convert('L').point(lambda p: 255 if p > 210 else 0)
    if bright.histogram()[255] < 200 or error > 12 or max(ImageStat.Stat(diff, bright).mean) > 42:
        raise RuntimeError(f'WinMNG image does not match VGA, channel error {error:.2f}')
    print(f'VGA {w}x{h} matched JPEG {jpeg.width}x{jpeg.height}, max channel mean error {error:.2f}', flush=True)


def monitor(tty, browser, base, work, service):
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
        press(qemu, 'ctrl', 'alt', 'f2')
        tty.expect(r'\[tty\] tty2\n')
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
